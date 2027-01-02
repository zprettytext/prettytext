#pragma once;
#include "stdafx.h"
#include "TextBlock.h"

namespace editor_model
{
  bool TextBlock::CheckLineItem()
  {
    bool bRet = false;
   /* int logic_line_number = 0;

    if (_logicLine == GetLogicLines(0, _lines - 1)) {
      bRet = true;
    }
    else {
      printf("error CheckLineItem\n");
    }*/

    return bRet;
  }

bool TextBlock::InsertLines(int offset, int count) 
{
  ZWASSERT(count >= 0 && offset >= 0 && offset < _itemcount);
  if (TEXT_BLOCK_ITEM_COUNT - _itemcount >= count) {
    int moveLines = _itemcount - offset - 1;
    memmove(&_data[offset + count + 1], &_data[offset + 1],sizeof(NormalLine) * moveLines);
    for (int i = 0; i < count; i++) {
      _data[offset + 1 + i].InitLine();
    }
    // BufferLine keeps a self pointer (_head) back into this array; restore it
    // after the shift or later frees read a stale NormalLine.
    for (int i = 0; i < moveLines; i++) {
      _data[offset + count + 1 + i].AdjustBuflintHeaderOnMoveCopy();
    }
    _itemcount += count;
    return true;
  }

  return false;
}

void TextBlock::InitLines(int offset, int count)
{
  ZWASSERT(count >= 0 && offset >= 0 && offset + count <= _itemcount);

  for (int i = offset; i < offset + count; i++) {
    _data[i].InitLine();
  }
}

  /*int TextBlock::GetLogicLines(int from, int to)
  {
    int ret = 0;
    if (from > to) return 0;
    if (from < 0)  from = 0;


    ZwTextLineA it;
    it._curBlock = this;

    for (it._index = from; it._index <= to; it._index++) {
      ret += it.LogicLines();
    }
    return ret;
  }

  bool TextBlock::SkipLogicLinesNext(int from, int logicLines, LineSkipInfo& skipResult)
  {
    ZwTextLineA it;
    it._curBlock = this;

    int tmpLogicLines = 0;
    for (it._index = from; it._index < _lines; it._index++) {
      tmpLogicLines = it.LogicLines();

      if (skipResult.logicLines + tmpLogicLines > logicLines) {
        return true;
      }

      skipResult.lines++;
      skipResult.logicLines += tmpLogicLines;
    }
    return false;
  }

  bool TextBlock::SkipLogicLinesPrev(int from, int logicLines, LineSkipInfo& skipResult)
  {
    ZwTextLineA it;
    it._curBlock = this;

    int tmpLogicLines = 0;
    for (it._index = from - 1; it._index >= 0; it._index--) {
      tmpLogicLines = it.LogicLines();

      if (skipResult.logicLines + tmpLogicLines >= logicLines) {
        skipResult.lines++;
        skipResult.logicLines += tmpLogicLines;
        return true;
      }

      skipResult.lines++;
      skipResult.logicLines += tmpLogicLines;
    }
    return false;
  }

  bool CheckGetNewLineNext(int start_pos, int line_number)
  {
    bool bRet = false;

    if (_lines - start_pos > line_number) {
      int null_line_count = 0;
      for (int i = 0; i < line_number; i++) {
        if (_data[i + start_pos]._p_buffer_line != NULL) {
          break;
        }
        null_line_count++;
      }

      if (line_number == null_line_count) {
        bRet = true;
      }
    }

    return bRet;
  }*/
}