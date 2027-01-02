#pragma once
#include <string.h>
#include <stdio.h>
#include "editor\EditorModel/line/BufferLine.h"

namespace editor_model
{
#define TEXT_BLOCK_ITEM_COUNT 64
class EDITOR_MODEL_EXPORT TextBlockDelta
{
public:
  int _lines      = 0;
  int _logicLines = 0;
  int _byteOffset = 0;

public:
  void Reset()
  {
    _lines = 0;
    _logicLines = 0;
    _byteOffset = 0;
  }
  int GetLines() { return _lines; }
  int GetLogicLines() { return _logicLines; }
  int GetByteOffset() { return _byteOffset; }
  TextBlockDelta() {}
  TextBlockDelta(int lines, int logicLines, int byteOffset = 0)
    : _lines(lines), _logicLines(logicLines), _byteOffset(byteOffset) {}

  TextBlockDelta(const TextBlockDelta &delta)
  {
    _lines      = delta._lines;
    _logicLines = delta._logicLines;
    _byteOffset = delta._byteOffset;
  }

  const TextBlockDelta operator+(const TextBlockDelta &delta) const
  {
    return TextBlockDelta(_lines + delta._lines, _logicLines + delta._logicLines,
      _byteOffset + delta._byteOffset);
  }

  const TextBlockDelta operator-(const TextBlockDelta &delta) const
  {
    return TextBlockDelta(_lines - delta._lines, _logicLines - delta._logicLines,
      _byteOffset - delta._byteOffset);
  }

  TextBlockDelta &operator=(const TextBlockDelta &delta)
  {
    _lines = delta._lines;
    _logicLines = delta._logicLines;
    _byteOffset = delta._byteOffset;
    return *this;
  }

  TextBlockDelta &operator+=(const TextBlockDelta &delta)
  {
    _lines += delta._lines;
    _logicLines += delta._logicLines;
    _byteOffset += delta._byteOffset;
    return *this;
  }

  TextBlockDelta &operator-=(const TextBlockDelta &delta)
  {
    _lines -= delta._lines;
    _logicLines -= delta._logicLines;
    _byteOffset -= delta._byteOffset;
    return *this;
  }

  bool IsZero() { return (_lines == 0) && (_logicLines == 0) && (_byteOffset == 0); }

  bool operator==(const TextBlockDelta &point) const
  {
    return (_lines == point._lines) && (_logicLines == point._logicLines)
      && (_byteOffset == point._byteOffset);
  }

  bool operator!=(const TextBlockDelta &point) const
  {
    return (_lines != point._lines) || (_logicLines != point._logicLines)
      || (_byteOffset != point._byteOffset);
  }
  const TextBlockDelta operator-() const { return TextBlockDelta(-_lines, -_logicLines, -_byteOffset); }
};

struct EDITOR_MODEL_EXPORT TextBlock {
  int index = 0;
  int _itemcount = TEXT_BLOCK_ITEM_COUNT;
  NormalLine _data[TEXT_BLOCK_ITEM_COUNT];
  bool CheckLineItem();
  bool InsertLines(int offset, int count);
  void InitLines(int offset, int count);
};
} // namespace editor_model
