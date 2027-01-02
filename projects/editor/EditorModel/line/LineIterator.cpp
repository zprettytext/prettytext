#include "stdafx.h"
#include "LineIterator.h"
#include "LogicLine.h"

namespace editor_model
{

LineIterator::LineIterator(TextLine *text_line) 
{
  attach(text_line);
}

LineIterator::LineIterator(LogicLine* text_line)
{
  attach(text_line);
}

void LineIterator::attach(TextLine *text_line)
{
  _pTextTait = text_line->GetTextLineTait();
  _segStart = _cur_data = _start = text_line->Buffer();
  _segEnd = _end = _start + text_line->GetLength();
  _chPos         = 0;
  _value         = 0;
  _ch_len        = 0;
  _textline = text_line;
  _wrapperInfo   = text_line->GetWrapperInfo();
  _gcAttri       = text_line->GetGcAttri();
  if (SegLen() > 0) {
    _value  = uft8_to_unicode(_cur_data, _ch_len);
  }
}
void LineIterator::attach(LogicLine *text_line)
  {
    ZWASSERT(text_line);
    _pTextTait = text_line->GetTextLineTait();
    _start = text_line->Buffer();
    _end = _start + text_line->GetLength();
    _segStart = _cur_data = text_line->_p_data;
    _segEnd = _cur_data + text_line->_str_len;
    _chPos  = _segsChStart = text_line->_ch_offset;
    _value  = 0;
    _ch_len = 0;
    _textline = text_line;
    _wrapperInfo = text_line->_wrapperInfo;
    _gcAttri     = text_line->GetGcAttri();

    if (SegLen() > 0) {
      _value = uft8_to_unicode(_cur_data, _ch_len);
    }
  }

  BOOL LineIterator::GotoChPos(int chPos)
  {
    if (chPos < 0)
      return FALSE;

    p_cache_charpos_info* pChPosCache = nullptr;
    if (_textline && _textline->GetLength() > CACHE_POSTION_LINE_LENGTH)
    {
      pChPosCache = _textline->CheckGetCharCachePosItem();
      if (pChPosCache)
      {
        if (abs(chPos - pChPosCache->start_char_pos) < chPos)
        {
          set_pos(pChPosCache->start_str_pos, pChPosCache->start_char_pos);
        }
      }
    }

    if (_wrapperInfo) {
      ZWASSERT(_wrapperInfo->line_count > 0);
      int i = 0;
      for (; i < _wrapperInfo->line_count; i++) {
        if (_wrapperInfo->wrap_item[i].start_char_pos > chPos) {
          break;
        }
      }

      ZWASSERT(i > 0);
      _chPos = _wrapperInfo->wrap_item[i - 1].start_char_pos;
      _cur_data = _start + _wrapperInfo->wrap_item[i - 1].start_str_pos;

      intptr_t maxLen = RightLen();
      UFT8_TO_UNICODE2(_cur_data, _value, _ch_len, maxLen);
    }
    while (_chPos < chPos && step_next())
      ;
    while (_chPos > chPos)
      prev();

    if (pChPosCache && _chPos == chPos)
    {
      pChPosCache->start_str_pos  = (int)StrPos();
      pChPosCache->start_char_pos = (int)ChPos();
    }
    return _chPos == chPos;
  }
}