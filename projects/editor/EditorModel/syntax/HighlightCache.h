#pragma once

#include "SyntaxTypes.h"
#include "TextSource.h"

#include "tree_sitter/api.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct TSTree;

namespace syntax {

class TreeSitterParser;

// Thread-safe per-document cache: the latest syntax tree, its text and line
// starts, plus a lazily filled per-line color-run cache. Both the visible-range
// color runs and the visible fold regions are computed on demand, so a large
// file is never queried in full.
class HighlightCache {
public:
  HighlightCache() = default;
  ~HighlightCache();
  HighlightCache(const HighlightCache&) = delete;
  HighlightCache& operator=(const HighlightCache&) = delete;

  // Takes ownership of `tree` and the derived injection trees (one per layer,
  // may be nullptr; markdown inline, HTML script/style). `source` is the text
  // the tree was parsed from and is shared with the version snapshot; line
  // starts are read from it on demand. Invalidates the lazily computed runs.
  void Update(TSTree* tree, std::vector<TSTree*> injection_trees,
              std::vector<std::vector<TSRange>> injection_ranges,
              std::shared_ptr<const TextSource> source, const ParseStats& stats);
  void Clear();

  // Drops the lazily computed per-line runs (and their table) without touching
  // the tree; the runs are recomputed on the next visible-range query.
  void ClearLineCache();

  // Computes (and caches) character-column runs for [start_line, end_line]. Only
  // the [start_char, end_char) column window is computed, so a long line is only
  // queried for the visible columns instead of the whole line.
  void ComputeRuns(TreeSitterParser& parser, uint32_t start_line, uint32_t end_line,
                   uint32_t start_char, uint32_t end_char, std::vector<HighlightRun>& out);

  // Fold regions whose start line falls inside [start_line, end_line].
  void ComputeFolds(TreeSitterParser& parser, uint32_t start_line, uint32_t end_line,
                    std::vector<FoldRegion>& out);

  // Bracket pair around (line, char_col) using the cached tree/text. Returns an
  // invalid match when the document is not available or no pair was found.
  BracketMatch ComputeBracketMatch(TreeSitterParser& parser, uint32_t line, uint32_t char_col);

  ParseStats Stats() const;

  // A ts_tree_copy of the current tree (nullptr when empty); the worker edits
  // and consumes it for incremental parsing.
  TSTree* CopyTree() const;
  // The text source the current tree was parsed from (shared with the snapshot).
  std::shared_ptr<const TextSource> GetSource() const;

private:
  // Character -> byte conversion inside one line, scanning forward from the
  // line start. `row` is the line holding the text. Uses the line memory
  // directly (LineData) instead of one virtual ByteAt() per byte.
  static uint32_t ByteAtCharInLine(const TextSource& text, uint32_t row,
                                   uint32_t target_chars);

  // Like ByteAtCharInLine on the cached source, but continues from the last
  // scan position of the same line when the target is ahead of it, so a scroll
  // step that re-queries a long line for a shifted window does not re-walk the
  // prefix. Falls back to a from-scratch scan when the target lies behind the
  // memo (scrolled back up). Valid only while mutex_ is held.
  uint32_t ScanCharsWithMemo(uint32_t row, uint32_t target_chars);

  // Recent (line, char->byte) scan position used by ComputeRuns: a scroll step
  // often re-queries the same long line for a shifted window, so the next
  // ScanCharsWithMemo can continue from this offset instead of re-walking the
  // line prefix. Valid only while mutex_ is held.
  struct CharScanMemo {
    uint32_t row = 0xFFFFFFFFu;
    uint32_t chars = 0;   // characters scanned so far from the line start
    uint32_t byte = 0;    // absolute byte offset that `chars` characters end at
  };
  CharScanMemo char_scan_memo_;

  mutable std::mutex mutex_;
  TSTree* tree_ = nullptr;
  std::vector<TSTree*> injection_trees_;
  std::vector<std::vector<TSRange>> injection_ranges_;
  std::shared_ptr<const TextSource> source_;
  ParseStats stats_;

  // Runs cached per line together with the column window they cover, so a scroll
  // step that only needs a different window recomputes just that line.
  struct LineRuns {
    uint32_t start_char = 0;
    uint32_t end_char = 0;
    std::vector<HighlightRun> runs;
  };
  std::unordered_map<uint32_t, LineRuns> line_cache_;

  // Fold regions cached per start line. A folded range can only start on a line,
  // so the result does not depend on the requested window: once a line has been
  // queried (even when no fold starts there) the answer is reused. Without this,
  // every repaint of a wrapped line re-ran the fold query for the same line.
  std::unordered_map<uint32_t, std::vector<FoldRegion>> fold_cache_;
  std::vector<uint8_t> fold_known_;

  bool IsFoldKnown(uint32_t line) const;
  uint32_t LineByteLength(uint32_t line) const;
  void QueryFoldBlock(TreeSitterParser& parser, uint32_t first_line, uint32_t last_line);
};

}  // namespace syntax
