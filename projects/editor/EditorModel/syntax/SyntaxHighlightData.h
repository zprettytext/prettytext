#pragma once
#include "editor/model/EditorModelDefine.h"
#include "PrettyUtils/ui/theme/ThemeTypes.h"

namespace editor_model {

// One colored run inside a logic line, in character columns (not bytes). The
// colour is the palette token the renderer looks up in Style::colors.
struct SyntaxHighlightRun {
  int startChar = 0;  // inclusive
  int endChar = 0;    // exclusive
  pretty_theme::ColorId semColor = pretty_theme::ColorId::EditorFront;
};

// Per-document, per-line tree-sitter result. Color runs are filled lazily for
// the visible range; a line can be "known" (computed, possibly empty) or not yet
// computed. The renderer distinguishes the two via IsLineKnown(). Written and
// read on the UI thread only, so no locking is required.
class EDITOR_MODEL_EXPORT SyntaxHighlightData {
public:
  void Clear();

  // Validates all cached color runs and fold regions in O(1) and resizes to
  // `lineCount` lines. Cached entries are only re-filled lazily as lines are
  // drawn, so a reparse of an unchanged-length document touches no per-line
  // memory.
  void Reset(int lineCount);

  // Releases every allocation: the per-line run vectors and all six per-row
  // tables. LineCount() becomes 0 until the next Reset(); use this for a long
  // backgrounded document where the memory matters more than the rebuild cost.
  void ReleaseMemory();

  bool IsLineKnown(int line) const;
  // True when the line's runs were computed for a window that covers
  // [startChar, endChar).
  bool IsLineCovered(int line, int startChar, int endChar) const;
  void SetLine(int line, std::vector<SyntaxHighlightRun> runs);
  void SetLine(int line, std::vector<SyntaxHighlightRun> runs, int coveredStart,
               int coveredEnd);

  // Empty when the line has no runs or is not computed / out of range.
  const std::vector<SyntaxHighlightRun>& Line(int line) const;

  // Fold regions: SetFold keeps the widest end line for a given start line.
  void SetFold(int startLine, int endLine);
  bool IsFoldStart(int line) const;
  int GetFoldEnd(int line) const;  // -1 when the line starts no fold

  int LineCount() const { return static_cast<int>(_lines.size()); }
  bool Empty() const { return _lines.empty(); }

private:
  // Bumps the validity epoch so every cached run/fold is ignored at once
  // without touching O(lineCount) memory.
  void BumpGeneration();

  std::vector<std::vector<SyntaxHighlightRun>> _lines;
  // _gen[row] == _currentGen means the row's runs are valid for this epoch;
  // stale entries are ignored and overwritten when the row is drawn again.
  std::vector<uint32_t> _gen;
  std::vector<int> _coveredStart;
  std::vector<int> _coveredEnd;
  std::vector<int> _foldEnd;
  std::vector<uint32_t> _foldGen;
  uint32_t _currentGen = 1;
};

}  // namespace editor_model
