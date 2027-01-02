#include "stdafx.h"
#include "SyntaxHighlightData.h"

#include <algorithm>
#include <climits>

namespace editor_model {

void SyntaxHighlightData::Clear() {
  _lines.clear();
  _gen.clear();
  _coveredStart.clear();
  _coveredEnd.clear();
  _foldEnd.clear();
  _foldGen.clear();
  _currentGen = 1;
}

void SyntaxHighlightData::BumpGeneration() {
  ++_currentGen;
  if (_currentGen == 0) {
    // Wrapped: re-zero the epochs so no stale entry can match again.
    std::fill(_gen.begin(), _gen.end(), 0u);
    std::fill(_foldGen.begin(), _foldGen.end(), 0u);
    _currentGen = 1;
  }
}

void SyntaxHighlightData::Reset(int lineCount) {
  const int count = lineCount > 0 ? lineCount : 0;
  if (count != static_cast<int>(_lines.size())) {
    // Resize rather than assign so unchanged rows keep their storage; the epoch
    // bump below makes every cached run/fold stale anyway, so a mid-document
    // line insert/delete cannot mis-attribute cached colors.
    _lines.resize(count);
    _gen.resize(count, 0u);
    _coveredStart.resize(count, 0);
    _coveredEnd.resize(count, 0);
    _foldEnd.resize(count, -1);
    _foldGen.resize(count, 0u);
  }
  BumpGeneration();
}

void SyntaxHighlightData::ReleaseMemory() {
  // Swap with fresh vectors so the allocations really go away (clear() keeps
  // capacity). The epoch is reset together with the (now empty) tables.
  std::vector<std::vector<SyntaxHighlightRun>>().swap(_lines);
  std::vector<uint32_t>().swap(_gen);
  std::vector<int>().swap(_coveredStart);
  std::vector<int>().swap(_coveredEnd);
  std::vector<int>().swap(_foldEnd);
  std::vector<uint32_t>().swap(_foldGen);
  _currentGen = 1;
}

bool SyntaxHighlightData::IsLineKnown(int line) const {
  return line >= 0 && line < static_cast<int>(_gen.size()) && _gen[line] == _currentGen;
}

bool SyntaxHighlightData::IsLineCovered(int line, int startChar, int endChar) const {
  if (!IsLineKnown(line)) return false;
  return startChar >= _coveredStart[line] && endChar <= _coveredEnd[line];
}

void SyntaxHighlightData::SetLine(int line, std::vector<SyntaxHighlightRun> runs) {
  SetLine(line, std::move(runs), 0, INT_MAX);
}

void SyntaxHighlightData::SetLine(int line, std::vector<SyntaxHighlightRun> runs,
                                  int coveredStart, int coveredEnd) {
  if (line < 0 || line >= static_cast<int>(_lines.size())) return;
  _lines[line] = std::move(runs);
  _gen[line] = _currentGen;
  _coveredStart[line] = coveredStart;
  _coveredEnd[line] = coveredEnd;
}

const std::vector<SyntaxHighlightRun>& SyntaxHighlightData::Line(int line) const {
  static const std::vector<SyntaxHighlightRun> kEmpty;
  if (line < 0 || line >= static_cast<int>(_lines.size())) return kEmpty;
  // Never expose a run computed for an older epoch: the caller may read this
  // right after IsLineCovered() returned false (e.g. the service is not ready
  // yet) and stale colors would otherwise be painted.
  if (_gen[line] != _currentGen) return kEmpty;
  return _lines[line];
}

void SyntaxHighlightData::SetFold(int startLine, int endLine) {
  if (startLine < 0 || startLine >= static_cast<int>(_foldEnd.size())) return;
  if (_foldGen[startLine] != _currentGen) {
    // First fold seen for this row in the current epoch: drop any stale value.
    _foldGen[startLine] = _currentGen;
    _foldEnd[startLine] = -1;
  }
  if (endLine <= startLine + 1) return;
  if (endLine > _foldEnd[startLine]) _foldEnd[startLine] = endLine;
}

bool SyntaxHighlightData::IsFoldStart(int line) const {
  return GetFoldEnd(line) > line + 1;
}

int SyntaxHighlightData::GetFoldEnd(int line) const {
  if (line < 0 || line >= static_cast<int>(_foldEnd.size())) return -1;
  if (_foldGen[line] != _currentGen) return -1;
  return _foldEnd[line];
}

}  // namespace editor_model
