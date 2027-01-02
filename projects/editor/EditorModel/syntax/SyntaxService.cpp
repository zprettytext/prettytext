#include "stdafx.h"
#include "SyntaxService.h"

#include "HighlightCache.h"
#include "QueryRegistry.h"
#include "TextEditDiff.h"
#include "TreeSitterParser.h"
#include "plugin/LanguagePluginManager.h"

#include "tree_sitter/api.h"

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace syntax {
namespace {

// Documents larger than this are left unhighlighted, matching the previous
// 16 MB cap. Parsing them would create very large syntax trees.
constexpr size_t kMaxParseBytes = 16u * 1024u * 1024u;

// A parse that runs longer than ParseBudgetFor(size) is aborted and the document
// is left unhighlighted until it shrinks or is reopened. Some inputs (a single
// multi-megabyte attribute value, for example) make tree-sitter spend minutes in
// tree rebalancing; without this limit such a parse also blocks CloseDocument.
// The budget is one second of fixed overhead plus one second per 2 MB of text:
// the heaviest grammars used here parse at roughly 3 MB/s, so a slower parse is
// either pathological or runs on a very slow machine.
constexpr uint32_t kParseBaseBudgetMs = 1000;
constexpr uint32_t kParseBudgetMaxMs = 30000;

// A document that hit its parse budget is retried only once its text shrank to
// half of the size that failed, so editing such a document does not restart the
// slow parse on every keystroke.
constexpr uint64_t kParseRetryShrinkFactor = 2;

uint32_t ParseBudgetFor(size_t bytes) {
  const uint64_t budget = kParseBaseBudgetMs + static_cast<uint64_t>(bytes) / 2048u;
  return static_cast<uint32_t>(budget > kParseBudgetMaxMs ? kParseBudgetMaxMs : budget);
}

}  // namespace

class SyntaxServiceImpl {
public:
  SyntaxServiceImpl() = default;
  ~SyntaxServiceImpl() { Shutdown(); }
  SyntaxServiceImpl(const SyntaxServiceImpl&) = delete;
  SyntaxServiceImpl& operator=(const SyntaxServiceImpl&) = delete;

  struct DocState {
    std::string language;
    HighlightCache cache;
    // Bumped by ReleaseMemory(): a parse that started before the release must not
    // put the tree back into the cache after its memory was given away.
    uint64_t epoch = 0;
    // Cancels the parse queued or running for this document, so closing it or
    // requesting a newer version never waits for a long parse.
    std::shared_ptr<ParseControl> parse_control;
    // Source size at which a parse exceeded its time budget; a document at least
    // that large is left unhighlighted instead of starting the slow parse again.
    // Zero when parsing is enabled.
    uint64_t parse_disabled_bytes = 0;
  };

  struct Task {
    std::string doc_id;
    std::string language;
    std::shared_ptr<const TextSource> source;
    uint64_t version = 0;
    uint64_t epoch = 0;
    std::shared_ptr<ParseControl> control;
    SyntaxService::UpdateCallback callback;
  };

  bool Initialize() {
    std::lock_guard<std::mutex> lock(init_mutex_);
    if (initialized_) return true;
    if (!registry_.Initialize()) return false;

    stop_ = false;
    worker_ = std::thread(&SyntaxServiceImpl::WorkerLoop, this);
    initialized_ = true;
    return true;
  }

  void Shutdown() {
    std::lock_guard<std::mutex> lock(init_mutex_);
    if (!initialized_) return;
    // Abort any parse still running: joining a worker stuck in a pathological
    // parse would block shutdown for minutes.
    {
      std::lock_guard<std::mutex> docs_lock(docs_mutex_);
      for (auto& entry : docs_) CancelParse(entry.second.get());
    }
    {
      std::lock_guard<std::mutex> lock(queue_mutex_);
      stop_ = true;
      queue_.clear();
    }
    queue_cv_.notify_all();
    if (worker_.joinable()) worker_.join();

    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      docs_.clear();
    }
    registry_.Shutdown();
    initialized_ = false;
  }

  bool IsInitialized() const { return initialized_; }

  bool OpenDocument(const std::string& doc_id, const std::string& language) {
    const std::string normalized = QueryRegistry::NormalizeLanguage(language);
    if (normalized.empty() || doc_id.empty()) return false;

    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) {
      auto state = std::make_unique<DocState>();
      state->language = normalized;
      docs_.emplace(doc_id, std::move(state));
    } else if (it->second->language != normalized) {
      // A grammar switch must drop the previous tree: it was produced by the old
      // language and running the new language's query against it is undefined.
      it->second->language = normalized;
      it->second->cache.Clear();
      it->second->parse_disabled_bytes = 0;
    }
    return true;
  }

  bool SetLanguage(const std::string& doc_id, const std::string& language) {
    return OpenDocument(doc_id, language);
  }

  void CloseDocument(const std::string& doc_id) {
    // Abort a parse already running for this document first: some inputs make
    // tree-sitter run for minutes, and the wait below would otherwise freeze the
    // caller (the UI thread) for that long.
    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(doc_id);
      if (it != docs_.end()) CancelParse(it->second.get());
    }
    // Drop queued tasks for this document and wait for an in-flight one to
    // finish, so no task still holds the document's TextSource after we return.
    // The caller (TextModel) may then free the pool/mapping the source refers to.
    {
      std::unique_lock<std::mutex> lock(queue_mutex_);
      for (auto it = queue_.begin(); it != queue_.end();) {
        if (it->doc_id == doc_id) {
          it = queue_.erase(it);
        } else {
          ++it;
        }
      }
      parse_done_cv_.wait(lock, [this, &doc_id]() { return parsing_doc_ != doc_id; });
    }
    std::lock_guard<std::mutex> lock(docs_mutex_);
    docs_.erase(doc_id);
  }

  bool IsDocumentOpen(const std::string& doc_id) const {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    return docs_.find(doc_id) != docs_.end();
  }

  void ParseAsync(const std::string& doc_id, std::shared_ptr<const TextSource> source,
                  uint64_t version, SyntaxService::UpdateCallback callback) {
    if (source == nullptr) return;
    std::string language;
    uint64_t epoch = 0;
    std::shared_ptr<ParseControl> control;
    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(doc_id);
      if (it == docs_.end()) return;
      language = it->second->language;
      epoch = it->second->epoch;
      // A parse still running for the previous version is obsolete now: cancel it
      // instead of letting it finish and then re-parsing from scratch.
      CancelParse(it->second.get());
      control = NewParseControl(source->Size());
      it->second->parse_control = control;
    }

    Task task;
    task.doc_id = doc_id;
    task.language = std::move(language);
    task.epoch = epoch;
    task.source = std::move(source);
    task.version = version;
    task.control = std::move(control);
    task.callback = std::move(callback);

    {
      std::lock_guard<std::mutex> lock(queue_mutex_);
      // A newer request for the same document supersedes a pending one.
      for (auto it = queue_.begin(); it != queue_.end(); ++it) {
        if (it->doc_id == doc_id) {
          queue_.erase(it);
          break;
        }
      }
      queue_.push_back(std::move(task));
    }
    queue_cv_.notify_one();
  }

  ParseStats ParseSync(const std::string& doc_id, const std::string& text, uint64_t version) {
    std::string language;
    uint64_t epoch = 0;
    std::shared_ptr<ParseControl> control;
    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(doc_id);
      if (it == docs_.end()) return ParseStats{};
      language = it->second->language;
      epoch = it->second->epoch;
      CancelParse(it->second.get());
      control = NewParseControl(text.size());
      it->second->parse_control = control;
    }

    Task task;
    task.doc_id = doc_id;
    task.language = std::move(language);
    task.epoch = epoch;
    task.source = std::make_shared<StringTextSource>(text);
    task.version = version;
    task.control = std::move(control);
    return RunTask(task);
  }

  std::vector<HighlightRun> GetHighlightRuns(const std::string& doc_id, uint32_t start_line,
                                             uint32_t end_line) {
    return GetHighlightRuns(doc_id, start_line, end_line, 0, UINT32_MAX);
  }

  std::vector<HighlightRun> GetHighlightRuns(const std::string& doc_id, uint32_t start_line,
                                             uint32_t end_line, uint32_t start_char,
                                             uint32_t end_char) {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) return {};
    TreeSitterParser* parser = registry_.Find(it->second->language);
    if (parser == nullptr) return {};

    std::vector<HighlightRun> out;
    it->second->cache.ComputeRuns(*parser, start_line, end_line, start_char, end_char, out);
    return out;
  }

  std::vector<FoldRegion> GetFoldRegions(const std::string& doc_id, uint32_t start_line,
                                         uint32_t end_line) {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) return {};
    TreeSitterParser* parser = registry_.Find(it->second->language);
    if (parser == nullptr) return {};

    std::vector<FoldRegion> out;
    it->second->cache.ComputeFolds(*parser, start_line, end_line, out);
    return out;
  }

  BracketMatch GetBracketMatch(const std::string& doc_id, uint32_t line, uint32_t char_col) {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) return {};
    TreeSitterParser* parser = registry_.Find(it->second->language);
    if (parser == nullptr) return {};
    return it->second->cache.ComputeBracketMatch(*parser, line, char_col);
  }

  ParseStats GetStats(const std::string& doc_id) const {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) return ParseStats{};
    return it->second->cache.Stats();
  }

  void ReleaseMemory(const std::string& doc_id) {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(doc_id);
    if (it == docs_.end()) return;
    // Invalidate parses already in flight for this document, stop the one that is
    // running, then drop the tree, injection trees, text source and per-line runs.
    ++it->second->epoch;
    CancelParse(it->second.get());
    it->second->parse_disabled_bytes = 0;
    it->second->cache.Clear();
  }

  SyntaxService::LanguageStatus GetLanguageStatus(const std::string& language) {
    const std::string normalized = QueryRegistry::NormalizeLanguage(language);
    if (normalized.empty()) return SyntaxService::LanguageStatus::Unknown;
    if (registry_.Find(normalized) != nullptr) return SyntaxService::LanguageStatus::Ready;

    switch (LanguagePluginManager::Instance().GetStatus(normalized)) {
      case LanguagePluginManager::Status::Installed:
        return SyntaxService::LanguageStatus::Ready;
      case LanguagePluginManager::Status::NotInstalled:
        return SyntaxService::LanguageStatus::NotInstalled;
      case LanguagePluginManager::Status::Unknown:
      default:
        return SyntaxService::LanguageStatus::Unknown;
    }
  }

  bool EnsureLanguageReady(const std::string& language, std::string* error) {
    const std::string normalized = QueryRegistry::NormalizeLanguage(language);
    if (normalized.empty()) {
      if (error != nullptr) *error = "unsupported language: " + language;
      return false;
    }
    if (registry_.Find(normalized) != nullptr) return true;

    LanguagePluginManager& manager = LanguagePluginManager::Instance();
    manager.Initialize();
    if (!manager.EnsureInstalled(normalized, error)) return false;

    registry_.Invalidate(normalized);
    if (registry_.Find(normalized) == nullptr) {
      if (error != nullptr) *error = "grammar could not be loaded: " + normalized;
      return false;
    }
    return true;
  }

private:
  // Cancels the parse currently queued or running for `state`.
  static void CancelParse(DocState* state) {
    if (state != nullptr && state->parse_control != nullptr) {
      state->parse_control->cancel.store(true);
    }
  }

  static std::shared_ptr<ParseControl> NewParseControl(size_t bytes) {
    auto control = std::make_shared<ParseControl>();
    control->budget_ms = ParseBudgetFor(bytes);
    return control;
  }

  // Records an empty parse result for `task` (unhighlighted document).
  void UpdateWithoutTree(const Task& task, ParseStats& stats) {
    std::lock_guard<std::mutex> lock(docs_mutex_);
    auto it = docs_.find(task.doc_id);
    if (it != docs_.end() && it->second->language == task.language &&
        it->second->epoch == task.epoch) {
      it->second->cache.Update(nullptr, {}, {}, task.source, stats);
    }
  }

  void WorkerLoop() {
    for (;;) {
      Task task;
      {
        std::unique_lock<std::mutex> lock(queue_mutex_);
        queue_cv_.wait(lock, [this]() { return stop_ || !queue_.empty(); });
        if (stop_ && queue_.empty()) return;
        task = std::move(queue_.front());
        queue_.pop_front();
        parsing_doc_ = task.doc_id;  // set before releasing queue_mutex_
      }

      RunTask(task);
      if (task.callback) task.callback(task.doc_id, task.version);
      task.source.reset();  // release the document text source

      {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        parsing_doc_.clear();
      }
      parse_done_cv_.notify_all();
    }
  }

  ParseStats RunTask(Task& task) {
    ParseStats stats;
    stats.version = task.version;

    stats.line_count = static_cast<uint32_t>(task.source->LineCount());

    TreeSitterParser* parser = registry_.Find(task.language);
    bool parse_disabled = false;
    if (parser != nullptr) {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(task.doc_id);
      parse_disabled = it != docs_.end() && it->second->parse_disabled_bytes != 0 &&
                       static_cast<uint64_t>(task.source->Size()) * kParseRetryShrinkFactor >=
                           it->second->parse_disabled_bytes;
    }

    if (parser == nullptr || parse_disabled || task.source->Size() > kMaxParseBytes) {
      UpdateWithoutTree(task, stats);
      return stats;
    }

    const auto start_time = std::chrono::steady_clock::now();

    // Grab a copy of the previous tree/source for incremental parsing (the copy
    // is safe to edit while the UI queries the cached tree).
    TSTree* old_tree = nullptr;
    std::shared_ptr<const TextSource> old_source;
    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(task.doc_id);
      if (it != docs_.end() && it->second->language == task.language) {
        old_tree = it->second->cache.CopyTree();
        old_source = it->second->cache.GetSource();
      }
    }

    TSTree* tree = nullptr;
    std::vector<TSTree*> injection_trees;
    std::vector<std::vector<TSRange>> injection_ranges;
    {
      std::lock_guard<std::mutex> lock(parse_mutex_);
      if (old_tree != nullptr && old_source != nullptr) {
        TextEdit edit;
        ComputeTextEdit(*old_source, *task.source, edit);
        TSInputEdit ts_edit;
        ts_edit.start_byte = edit.start_byte;
        ts_edit.old_end_byte = edit.old_end_byte;
        ts_edit.new_end_byte = edit.new_end_byte;
        ts_edit.start_point = TSPoint{edit.start_point.row, edit.start_point.column};
        ts_edit.old_end_point = TSPoint{edit.old_end_point.row, edit.old_end_point.column};
        ts_edit.new_end_point = TSPoint{edit.new_end_point.row, edit.new_end_point.column};
        tree = parser->ParseIncremental(*task.source, old_tree, ts_edit,
                                        task.control.get());  // consumes old_tree
      } else {
        if (old_tree != nullptr) ts_tree_delete(old_tree);
        tree = parser->Parse(*task.source, task.control.get());
      }

      if (tree != nullptr) {
        stats.has_error = parser->TreeHasError(tree);
        if (parser->HasInjections()) {
          parser->ParseInjections(tree, *task.source, injection_trees, injection_ranges,
                                  task.control.get());
        }
      } else {
        stats.has_error = true;
      }
    }

    stats.parse_micros = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start_time)
            .count());

    // Cancelled: the document is closing, a newer version superseded this parse,
    // or the time budget expired. Nothing is installed in the cache, so the
    // previous tree stays for the next (incremental) parse; on a timeout the
    // document is marked so the slow parse is not started again.
    if (task.control != nullptr && task.control->cancel.load()) {
      if (task.control->timed_out.load()) {
        LOG(WARNING) << "syntax: parse of " << task.doc_id << " (" << task.source->Size()
                     << " bytes, " << stats.parse_micros << " us) exceeded "
                     << task.control->budget_ms
                     << " ms; highlighting disabled for this document";
        std::lock_guard<std::mutex> lock(docs_mutex_);
        auto it = docs_.find(task.doc_id);
        if (it != docs_.end() && it->second->language == task.language &&
            it->second->epoch == task.epoch) {
          it->second->parse_disabled_bytes = task.source->Size();
          it->second->cache.Update(nullptr, {}, {}, task.source, stats);
        }
      }
      if (tree != nullptr) ts_tree_delete(tree);
      for (TSTree* t : injection_trees) {
        if (t != nullptr) ts_tree_delete(t);
      }
      return stats;
    }

    {
      std::lock_guard<std::mutex> lock(docs_mutex_);
      auto it = docs_.find(task.doc_id);
      if (it != docs_.end() && it->second->language == task.language &&
          it->second->epoch == task.epoch) {
        it->second->cache.Update(tree, std::move(injection_trees),
                                 std::move(injection_ranges), task.source, stats);
        tree = nullptr;
        injection_trees.clear();
      }
    }
    if (tree != nullptr) ts_tree_delete(tree);
    for (TSTree* t : injection_trees) {
      if (t != nullptr) ts_tree_delete(t);
    }

    return stats;
  }

  QueryRegistry registry_;
  bool initialized_ = false;
  std::mutex init_mutex_;

  mutable std::mutex docs_mutex_;
  std::map<std::string, std::unique_ptr<DocState>> docs_;
  std::mutex parse_mutex_;  // serializes the non-thread-safe TreeSitterParser

  std::thread worker_;
  std::mutex queue_mutex_;
  std::condition_variable queue_cv_;
  std::deque<Task> queue_;
  bool stop_ = false;

  // Tracks the document a worker task is currently using (guarded by
  // queue_mutex_) so CloseDocument can wait for its TextSource to be released.
  std::string parsing_doc_;
  std::condition_variable parse_done_cv_;
};

SyntaxService& SyntaxService::Instance() {
  static SyntaxService instance;
  return instance;
}

SyntaxService::SyntaxService() : impl_(std::make_unique<SyntaxServiceImpl>()) {}

SyntaxService::~SyntaxService() = default;

bool SyntaxService::Initialize() {
  return impl_->Initialize();
}

void SyntaxService::Shutdown() {
  impl_->Shutdown();
}

bool SyntaxService::IsInitialized() const {
  return impl_->IsInitialized();
}

std::string SyntaxService::NormalizeLanguage(const std::string& language) {
  return QueryRegistry::NormalizeLanguage(language);
}

bool SyntaxService::IsLanguageSupported(const std::string& language) {
  return QueryRegistry::IsSupported(language);
}

SyntaxService::LanguageStatus SyntaxService::GetLanguageStatus(const std::string& language) const {
  return impl_->GetLanguageStatus(language);
}

bool SyntaxService::EnsureLanguageReady(const std::string& language, std::string* error) {
  return impl_->EnsureLanguageReady(language, error);
}

bool SyntaxService::OpenDocument(const std::string& doc_id, const std::string& language) {
  return impl_->OpenDocument(doc_id, language);
}

bool SyntaxService::SetLanguage(const std::string& doc_id, const std::string& language) {
  return impl_->SetLanguage(doc_id, language);
}

void SyntaxService::CloseDocument(const std::string& doc_id) {
  impl_->CloseDocument(doc_id);
}

bool SyntaxService::IsDocumentOpen(const std::string& doc_id) const {
  return impl_->IsDocumentOpen(doc_id);
}

void SyntaxService::ParseAsync(const std::string& doc_id,
                               std::shared_ptr<const TextSource> source, uint64_t version,
                               UpdateCallback on_updated) {
  impl_->ParseAsync(doc_id, std::move(source), version, std::move(on_updated));
}

ParseStats SyntaxService::ParseSync(const std::string& doc_id, const std::string& text_utf8,
                                    uint64_t version) {
  return impl_->ParseSync(doc_id, text_utf8, version);
}

std::vector<HighlightRun> SyntaxService::GetHighlightRuns(const std::string& doc_id,
                                                          uint32_t start_line,
                                                          uint32_t end_line) {
  return impl_->GetHighlightRuns(doc_id, start_line, end_line);
}

std::vector<HighlightRun> SyntaxService::GetHighlightRuns(const std::string& doc_id,
                                                          uint32_t start_line,
                                                          uint32_t end_line,
                                                          uint32_t start_char,
                                                          uint32_t end_char) {
  return impl_->GetHighlightRuns(doc_id, start_line, end_line, start_char, end_char);
}

std::vector<FoldRegion> SyntaxService::GetFoldRegions(const std::string& doc_id,
                                                      uint32_t start_line,
                                                      uint32_t end_line) {
  return impl_->GetFoldRegions(doc_id, start_line, end_line);
}

BracketMatch SyntaxService::GetBracketMatch(const std::string& doc_id, uint32_t line,
                                            uint32_t char_col) {
  return impl_->GetBracketMatch(doc_id, line, char_col);
}

ParseStats SyntaxService::GetStats(const std::string& doc_id) const {
  return impl_->GetStats(doc_id);
}

void SyntaxService::ReleaseMemory(const std::string& doc_id) {
  impl_->ReleaseMemory(doc_id);
}

}  // namespace syntax
