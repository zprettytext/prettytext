#include "stdafx.h"
#include "HighlightCache.h"

#include "TreeSitterParser.h"

#include "tree_sitter/api.h"

namespace syntax {

HighlightCache::~HighlightCache() {
  Clear();
}

void HighlightCache::Update(TSTree* tree, std::vector<TSTree*> injection_trees,
                            std::vector<std::vector<TSRange>> injection_ranges,
                            std::shared_ptr<const TextSource> source,
                            const ParseStats& stats) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (tree_ != nullptr) ts_tree_delete(tree_);
  for (TSTree* t : injection_trees_) {
    if (t != nullptr) ts_tree_delete(t);
  }
  tree_ = tree;
  injection_trees_ = std::move(injection_trees);
  injection_ranges_ = std::move(injection_ranges);
  source_ = std::move(source);
  stats_ = stats;
  line_cache_.clear();
  // Folds are derived from the tree, so a new tree invalidates all of them.
  fold_cache_.clear();
  const int lineCount = source_ != nullptr ? source_->LineCount() : 0;
  fold_known_.assign(lineCount > 0 ? static_cast<size_t>(lineCount) : 0, 0);
}

void HighlightCache::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (tree_ != nullptr) {
    ts_tree_delete(tree_);
    tree_ = nullptr;
  }
  for (TSTree* t : injection_trees_) {
    if (t != nullptr) ts_tree_delete(t);
  }
  injection_trees_.clear();
  injection_ranges_.clear();
  source_.reset();
  stats_ = ParseStats{};
  line_cache_.clear();
  // Also release the bucket array: a backgrounded document should give the
  // memory back instead of keeping a table sized for the last parse.
  line_cache_.rehash(0);
  fold_cache_.clear();
  fold_cache_.rehash(0);
  std::vector<uint8_t>().swap(fold_known_);
  char_scan_memo_ = CharScanMemo{};
}

void HighlightCache::ClearLineCache() {
  std::lock_guard<std::mutex> lock(mutex_);
  line_cache_.clear();
  line_cache_.rehash(0);
  fold_cache_.clear();
  fold_cache_.rehash(0);
  fold_known_.assign(fold_known_.size(), 0);
  char_scan_memo_ = CharScanMemo{};
}

ParseStats HighlightCache::Stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

TSTree* HighlightCache::CopyTree() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tree_ != nullptr ? ts_tree_copy(tree_) : nullptr;
}

std::shared_ptr<const TextSource> HighlightCache::GetSource() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return source_;
}

uint32_t HighlightCache::ByteAtCharInLine(const TextSource& text, uint32_t row,
                                          uint32_t target_chars) {
  int len = 0;
  const unsigned char* data = text.LineData(static_cast<int>(row), &len);
  if (data == nullptr || len <= 0) return 0;

  // UTF-8: count characters by skipping continuation bytes (0b10xxxxxx).
  uint32_t byte = 0;
  uint32_t count = 0;
  while (byte < static_cast<uint32_t>(len) && count < target_chars) {
    ++byte;
    while (byte < static_cast<uint32_t>(len) &&
           (data[byte] & 0xC0) == 0x80) {
      ++byte;
    }
    ++count;
  }
  return byte;
}

// Scans the cached source up to `target_chars` characters (or the line end),
// continuing from the memoized position of the same line when the target is
// ahead of it, so scrolling down a long line does not rescan the prefix for
// every shifted window. When the target lies behind the memo (scrolled back
// up) the scan restarts from the line start. Returns the absolute byte offset
// of `target_chars` (or the line end). The caller holds mutex_, so the memo
// needs no extra lock.
uint32_t HighlightCache::ScanCharsWithMemo(uint32_t row, uint32_t target_chars) {
  int len = 0;
  const unsigned char* data = source_->LineData(static_cast<int>(row), &len);
  if (data == nullptr || len <= 0) return 0;
  const uint32_t line_start = source_->LineStartByte(static_cast<int>(row));

  uint32_t byte = 0;
  uint32_t count = 0;
  if (char_scan_memo_.row == row && char_scan_memo_.chars <= target_chars &&
      char_scan_memo_.byte >= line_start &&
      char_scan_memo_.byte - line_start <= static_cast<uint32_t>(len)) {
    byte = char_scan_memo_.byte - line_start;
    count = char_scan_memo_.chars;
  }

  while (byte < static_cast<uint32_t>(len) && count < target_chars) {
    ++byte;
    while (byte < static_cast<uint32_t>(len) &&
           (data[byte] & 0xC0) == 0x80) {
      ++byte;
    }
    ++count;
  }

  char_scan_memo_.row = row;
  char_scan_memo_.chars = count;
  char_scan_memo_.byte = line_start + byte;
  return char_scan_memo_.byte;
}


namespace {
// Lines longer than this are not tree-sitter highlighted at all: querying a
// minified megabyte line stalls the UI thread. They fall back to the default
// line tokenizer.
constexpr uint32_t kMaxHighlightLineBytes = 64u * 1024u;

// Lines this short are cheap to recompute and are already cached by the editor's
// per-line highlight data, so keeping a second copy in the service cache is
// redundant. Only longer lines (expensive to re-query) are kept here.
constexpr uint32_t kMinCachedLineBytes = 50;
}  // namespace

void HighlightCache::ComputeRuns(TreeSitterParser& parser, uint32_t start_line,
                                 uint32_t end_line, uint32_t start_char, uint32_t end_char,
                                 std::vector<HighlightRun>& out) {
  out.clear();
  std::lock_guard<std::mutex> lock(mutex_);
  if (tree_ == nullptr || source_ == nullptr) return;

  const uint32_t line_count = static_cast<uint32_t>(source_->LineCount());
  if (start_line > end_line || start_line >= line_count) return;
  if (end_line >= line_count) end_line = line_count - 1;
  if (start_char >= end_char) return;

  const uint32_t text_size = source_->Size();

  // Lines that need data are queried in contiguous blocks: one highlight query
  // per block (typically one per scroll window) instead of one per line.
  const auto compute_block = [&](uint32_t block_first, uint32_t block_last) {
    const uint32_t first_line_end = source_->LineStartByte(static_cast<int>(block_first) + 1);
    // Convert the requested column window into byte offsets. For a minified
    // single-line file the same long line is re-queried for every shifted
    // window, so the conversion continues from the memoized scan position
    // instead of walking the line prefix from scratch.
    const uint32_t start_byte = ScanCharsWithMemo(block_first, start_char);
    const uint32_t end_byte = ScanCharsWithMemo(block_last, end_char);

    // A window scrolled past the end of the first line starts on the next line;
    // keep the line number passed to Highlight() in sync with the byte offset.
    uint32_t query_first_line = block_first;
    if (start_byte >= first_line_end && block_first < block_last) {
      query_first_line = block_first + 1;
    }

    std::vector<HighlightSpan> spans;
    if (end_byte > start_byte) {
      parser.Highlight(tree_, injection_trees_, injection_ranges_, *source_, start_byte,
                       end_byte, query_first_line, spans);
    }

    std::size_t next = 0;
    for (uint32_t line = block_first; line <= block_last; ++line) {
      LineRuns entry;
      entry.start_char = start_char;
      entry.end_char = end_char;

      // Spans are emitted in byte order and never cross a line, so each line
      // consumes its own prefix of the remaining spans. Advance through the
      // line's own memory (LineData) instead of a virtual ByteAt() per byte.
      int line_data_len = 0;
      const unsigned char* line_data = source_->LineData(static_cast<int>(line), &line_data_len);
      const uint32_t line_start_byte = source_->LineStartByte(static_cast<int>(line));
      uint32_t cursor_byte = line_start_byte;
      uint32_t cursor_char = 0;
      const auto advance = [&](uint32_t target_byte) {
        if (target_byte > text_size) target_byte = text_size;
        while (cursor_byte < target_byte) {
          const uint32_t in_line = cursor_byte - line_start_byte;
          if (in_line >= static_cast<uint32_t>(line_data_len)) break;   // past the line
          if ((line_data[in_line] & 0xC0) != 0x80) ++cursor_char;
          ++cursor_byte;
        }
      };
      for (; next < spans.size() && spans[next].start_line == line; ++next) {
        const HighlightSpan& span = spans[next];
        if (span.start_byte < cursor_byte) {
          cursor_byte = line_start_byte;
          cursor_char = 0;
        }
        HighlightRun run;
        run.line = line;
        advance(span.start_byte);
        run.start_char = cursor_char;
        advance(span.end_byte);
        run.end_char = cursor_char;
        run.type = span.type;
        entry.runs.push_back(run);
      }

      const uint32_t line_length =
          source_->LineStartByte(static_cast<int>(line) + 1) -
          source_->LineStartByte(static_cast<int>(line));
      if (line_length > kMinCachedLineBytes) {
        LineRuns& stored = line_cache_[line];
        stored = std::move(entry);
        out.insert(out.end(), stored.runs.begin(), stored.runs.end());
      } else {
        // Short line: the editor's per-line data already caches it; don't keep a
        // second copy here.
        out.insert(out.end(), entry.runs.begin(), entry.runs.end());
      }
    }
  };

  uint32_t block_first = 0;
  bool in_block = false;
  for (uint32_t line = start_line; line <= end_line; ++line) {
    const auto cached = line_cache_.find(line);
    if (cached != line_cache_.end() && cached->second.start_char <= start_char &&
        cached->second.end_char >= end_char) {
      if (in_block) {
        compute_block(block_first, line - 1);
        in_block = false;
      }
      out.insert(out.end(), cached->second.runs.begin(), cached->second.runs.end());
      continue;
    }

    const uint32_t line_start = source_->LineStartByte(static_cast<int>(line));
    const uint32_t line_end = source_->LineStartByte(static_cast<int>(line) + 1);
    const uint32_t line_bytes = line_end - line_start;
    if (line_bytes > kMaxHighlightLineBytes) {
      // Too long to query (minified line); leave it unhighlighted instead of
      // pulling the whole block through the query.
      if (in_block) {
        compute_block(block_first, line - 1);
        in_block = false;
      }
      continue;
    }
    if (line_bytes > end_char) {
      // The line extends past the requested column window. Query it alone so a
      // block never pulls whole long lines through the query; the window is
      // applied per line exactly like before batching.
      if (in_block) {
        compute_block(block_first, line - 1);
        in_block = false;
      }
      compute_block(line, line);
      continue;
    }

    if (!in_block) {
      block_first = line;
      in_block = true;
    }
  }
  if (in_block) compute_block(block_first, end_line);
}
bool HighlightCache::IsFoldKnown(uint32_t line) const {
  return line < fold_known_.size() && fold_known_[line] != 0;
}

uint32_t HighlightCache::LineByteLength(uint32_t line) const {
  return source_->LineStartByte(static_cast<int>(line) + 1) -
         source_->LineStartByte(static_cast<int>(line));
}

void HighlightCache::QueryFoldBlock(TreeSitterParser& parser, uint32_t first_line,
                                    uint32_t last_line) {
  const uint32_t start_byte = source_->LineStartByte(static_cast<int>(first_line));
  uint32_t end_byte = source_->LineStartByte(static_cast<int>(last_line) + 1);
  if (end_byte <= start_byte) end_byte = start_byte + 1;

  std::vector<FoldRegion> folds;
  parser.QueryFolds(tree_, start_byte, end_byte, folds);
  for (const FoldRegion& fold : folds) {
    if (fold.start_line >= first_line && fold.start_line <= last_line) {
      fold_cache_[fold.start_line].push_back(fold);
    }
  }
  for (uint32_t line = first_line; line <= last_line; ++line) {
    if (line < fold_known_.size()) fold_known_[line] = 1;
  }
}

void HighlightCache::ComputeFolds(TreeSitterParser& parser, uint32_t start_line,
                                  uint32_t end_line, std::vector<FoldRegion>& out) {
  out.clear();
  std::lock_guard<std::mutex> lock(mutex_);
  if (tree_ == nullptr || source_ == nullptr) return;

  const uint32_t line_count = static_cast<uint32_t>(source_->LineCount());
  if (start_line > end_line || start_line >= line_count) return;
  if (end_line >= line_count) end_line = line_count - 1;

  for (uint32_t line = start_line; line <= end_line; ++line) {
    if (!IsFoldKnown(line)) {
      // A line too long to highlight is not fold-queried either: pulling it
      // through the query is what stalls the UI on minified files. It stays
      // unknown and is re-checked cheaply on the next request.
      if (LineByteLength(line) > kMaxHighlightLineBytes) continue;

      // Query consecutive unknown, short lines as one block, so a scroll step
      // pays one query for the visible block instead of one per line.
      uint32_t block_last = line;
      while (block_last < end_line) {
        const uint32_t next = block_last + 1;
        if (IsFoldKnown(next) || LineByteLength(next) > kMaxHighlightLineBytes) break;
        block_last = next;
      }
      QueryFoldBlock(parser, line, block_last);
    }

    const auto cached = fold_cache_.find(line);
    if (cached != fold_cache_.end()) {
      out.insert(out.end(), cached->second.begin(), cached->second.end());
    }
  }
}

BracketMatch HighlightCache::ComputeBracketMatch(TreeSitterParser& parser, uint32_t line,
                                                 uint32_t char_col) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (source_ == nullptr) return {};
  const uint32_t line_count = static_cast<uint32_t>(source_->LineCount());
  if (line >= line_count) return {};

  const uint32_t line_start = source_->LineStartByte(static_cast<int>(line));
  const uint32_t byte = line_start + ByteAtCharInLine(*source_, line, char_col);
  return parser.FindBracketMatch(tree_, *source_, byte);
}

}  // namespace syntax
