#pragma once

#include "editor/model/EditorModelDefine.h"
#include "SyntaxTypes.h"
#include "TextSource.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace syntax {

class SyntaxServiceImpl;

// Process-wide single-process syntax highlighting service built on tree-sitter.
//
// Lifecycle:
//   SyntaxService::Instance().Initialize();
//   ... OpenDocument / ParseAsync / GetHighlightRuns / CloseDocument ...
//   SyntaxService::Instance().Shutdown();
//
// Parsing runs on one internal worker thread, so ParseAsync never blocks the
// caller. The update callback fires on that worker thread; the editor is
// responsible for marshalling to its UI thread.
class EDITOR_MODEL_EXPORT SyntaxService {
public:
  static SyntaxService& Instance();

  // Loads grammars and embedded queries. Idempotent. Returns false on failure
  // (for example, an incompatible grammar ABI).
  bool Initialize();
  void Shutdown();
  bool IsInitialized() const;

  // Accepts a normalized key ("cpp", "c") or a configured language name
  // ("C/C++"). Returns the normalized key, or an empty string when unsupported.
  static std::string NormalizeLanguage(const std::string& language);
  static bool IsLanguageSupported(const std::string& language);

  // Whether a grammar is usable for `language`.
  //   Ready        - bundled or already installed
  //   NotInstalled - available in the plugin repository, needs a download
  //   Unknown      - unsupported or not available
  enum class LanguageStatus { Ready, NotInstalled, Unknown };
  LanguageStatus GetLanguageStatus(const std::string& language) const;

  // Ensures a grammar is available, downloading and installing the plugin when
  // necessary. This does blocking network and disk work: call it from a worker
  // thread, never from the UI thread. Returns true when the language is usable
  // afterwards.
  bool EnsureLanguageReady(const std::string& language, std::string* error = nullptr);

  bool OpenDocument(const std::string& doc_id, const std::string& language);
  bool SetLanguage(const std::string& doc_id, const std::string& language);
  // Drops the document's queued work and cached tree. A parse already running
  // for it is aborted first, so this returns promptly even for pathological
  // inputs that keep tree-sitter busy for seconds.
  void CloseDocument(const std::string& doc_id);
  bool IsDocumentOpen(const std::string& doc_id) const;

  // Fired on the worker thread once a document's highlight cache has been
  // updated. `version` is the version passed to ParseAsync.
  using UpdateCallback = std::function<void(const std::string& doc_id, uint64_t version)>;

  // Schedules a parse of `source`. A newer request for the same document
  // supersedes any still-pending request and aborts the one already running. The
  // source must stay valid for the parse (the service keeps a shared reference).
  void ParseAsync(const std::string& doc_id, std::shared_ptr<const TextSource> source,
                  uint64_t version, UpdateCallback on_updated = nullptr);

  // Synchronous full parse; intended for tests and diagnostics.
  ParseStats ParseSync(const std::string& doc_id, const std::string& text_utf8,
                       uint64_t version);

  // Lazily computes color runs (character columns) for [start_line, end_line]
  // from the last parsed tree. Intended for small visible ranges; runs are
  // cached per line until the next ParseAsync replaces the tree.
  std::vector<HighlightRun> GetHighlightRuns(const std::string& doc_id, uint32_t start_line,
                                             uint32_t end_line);
  // Same, but only the [start_char, end_char) column window is computed, so a
  // long line is queried only for the visible columns.
  std::vector<HighlightRun> GetHighlightRuns(const std::string& doc_id, uint32_t start_line,
                                             uint32_t end_line, uint32_t start_char,
                                             uint32_t end_char);
  // Fold regions whose start line is inside [start_line, end_line], computed
  // lazily for the visible range.
  std::vector<FoldRegion> GetFoldRegions(const std::string& doc_id, uint32_t start_line,
                                         uint32_t end_line);

  // Bracket pair around the given 0-based line and code-point column, using the
  // last parsed tree. Returns an invalid match when the document is unknown or
  // the position is not a code bracket.
  BracketMatch GetBracketMatch(const std::string& doc_id, uint32_t line, uint32_t char_col);

  ParseStats GetStats(const std::string& doc_id) const;

  // Releases every cached resource for `doc_id`: the parsed tree (plus injection
  // trees), the shared text source and the per-line color runs. The document
  // stays open; the next ParseAsync() does a full parse. Any parse already in
  // flight for the document is discarded, so it cannot restore the memory after
  // this returns. Meant for documents that have been backgrounded for a while.
  void ReleaseMemory(const std::string& doc_id);

private:
  SyntaxService();
  ~SyntaxService();
  SyntaxService(const SyntaxService&) = delete;
  SyntaxService& operator=(const SyntaxService&) = delete;

  std::unique_ptr<SyntaxServiceImpl> impl_;
};

}  // namespace syntax
