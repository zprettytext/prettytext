#pragma once
#include "BufferLine.h"
namespace editor_model
{
class LogicLine;
class TextLine;
class EDITOR_MODEL_EXPORT LineIterator
{
public:
  LineIterator() {}

  LineIterator(const LineIterator &it)
  {
    _ch_len      = it._ch_len;
    _start       = it._start;
    _end         = it._end;
    _segStart    = it._segStart;
    _segEnd      = it._segEnd;
    _segsChStart = it._segsChStart;
    _cur_data    = it._cur_data;
    _pTextTait   = it._pTextTait;
    _chPos       = it._chPos;
    _value       = it._value;
    _wrapperInfo = it._wrapperInfo;
    _textline = it._textline;
    _gcAttri  = it._gcAttri;
  }
  LineIterator(TextLine* text_line);
  LineIterator(LogicLine* text_line);
  intptr_t TotalLen() { return _end - _start; }
  intptr_t SegLen() { return _segEnd - _segStart; }
  intptr_t StrPos() { return _cur_data - _start; }
  intptr_t SegStrPos() { return _cur_data - _segStart; }
  intptr_t ChPos() { return _chPos; }
  intptr_t RightLen() { return _end - _cur_data; }

  void save_pos()
  {
    _savePos   = StrPos();
    _saveChPos = _chPos;
  }

  void set_pos(intptr_t str_pos, int ch_pos)
  {
    _cur_data = _start + str_pos;
    _chPos    = ch_pos;
    _value    = uft8_to_unicode(_cur_data, _ch_len);
  }

  void restore_pos() { set_pos(_savePos, _saveChPos); }

  void go_start()
  {
    _cur_data = _start;
    _chPos = 0;
    if (_cur_data)
    {
      _value = uft8_to_unicode(_cur_data, _ch_len);
    }
  }

 void attach(LogicLine* text_line);
 void attach(TextLine* text_line);
 BOOL prev()
  {
   if (pre_step_enter())
   {
     return TRUE;
   }

    BOOL bRet = FALSE;

    if (_cur_data > _start) {
      int step_len     = 1;
      unsigned char *p = _cur_data - 1;

      while (((*p) & 0xc0) == 0x80) {
        step_len++;
        p--;
      }; // skip 10xxxxxx

      _value  = uft8_to_unicode(p, _ch_len);
      ZWASSERT(_ch_len == step_len);
      _chPos--;
      _cur_data -= step_len;
      bRet = TRUE;
    }

    return bRet;
  }

  BOOL prev_no_com_unicode()
  {
    if (pre_step_enter())
    {
      return TRUE;
    }

    BOOL bRet = FALSE;
    if (_cur_data > _start) {
      int step_len     = 1;
      unsigned char *p = _cur_data - 1;

      while (((*p) & 0xc0) == 0x80) {
        step_len++;
        p--;
      }; // skip 10xxxxxx

      _ch_len = step_len;
      _chPos--;
      _cur_data -= step_len;
      bRet = TRUE;
    }

    return bRet;
  }

  bool pre_step_enter(BOOL bComputePos = TRUE)
  {
    if (_cur_data == _end && TotalLen() > 0)
    {
      unsigned char* p = _cur_data - 1;
      bool findEnter = false;

      while (fast_isenter(*p))
      {
        findEnter = true;
        _value = *p;
        _cur_data = p;

        if (p == _start)
        {
          break;
        }
        p--;
      }

      if (findEnter)
      {
        _ch_len = int(_end - _cur_data);
        ZWASSERT(_ch_len > 0 && _ch_len <= 2);
        if (bComputePos)
        {
          _chPos -= _ch_len;
        }
      }
      
      return findEnter;
    }

    return false;
  }

  void go_end(BOOL bComputePos = TRUE, BOOL bSkipEnter = TRUE)
  {
    if (bComputePos)
    {
      _chPos += utf8_ch_number(_cur_data, (int)(_end - _cur_data));
    }
    else
    {
      _chPos = -1;
    }
    _cur_data         = _end;
    if (bSkipEnter) {
      pre_step_enter(bComputePos);
    }
  }

  BOOL GotoChPos(int chPos);

  BOOL goto_str_pos(int str_pos)
  {
    while (StrPos() < str_pos) {
      if (!step_next())
        break;
    }
    while (StrPos() > str_pos) {
        if (!prev())
            break;
    }
    return StrPos() == str_pos;
  }

  BOOL is_go_end() { return _cur_data >= _end; }
  BOOL is_go_seg_end() { return _cur_data >= _segEnd; }
  BOOL is_go_seg_start() { return _cur_data <= _segStart; }
  BOOL is_last_char() { return _cur_data + _ch_len >= _end; }

  BOOL step_next_no_compu_unicode()
  {
    _cur_data += _ch_len;
    _chPos++;

    if (is_go_end())
      return FALSE;

    _ch_len = utf8_codesize(*_cur_data);

    return TRUE;
  }

  BOOL step_next_no_compu_unicode_checkenter()
  {
    BOOL ret = !IsEnter();
    return step_next_no_compu_unicode() && ret;
  }

  BOOL step_next()
  {
    _cur_data += _ch_len;
    _chPos++;

    if (is_go_end())
      return FALSE;

    intptr_t maxLen = _end - _cur_data;
    UFT8_TO_UNICODE2(_cur_data, _value, _ch_len, maxLen);

    return TRUE;
  }

  BOOL seg_step_next()
  {
    step_next();
    return !is_go_seg_end();
  }

  BOOL seg_step_pre()
  {
    prev();
    return !is_go_seg_start();
  }

  BOOL next_ignore_enter() // enter is special
  {
    BOOL bRet = FALSE;
    if (!is_last_char()) {
      step_next();
      bRet = TRUE;
      if (IsEnter())
        bRet = FALSE;
    }

    return bRet;
  }

  BOOL IsEnter() { return fast_isenter_char(*(_cur_data)); }
  // Each gc entry is 4 bytes: bits [29:0]=index, bits [31:30]=width
  bool IsDoubleWidth() const
  {
    if (!_gcAttri) return false;
    auto* entries = (unsigned*)(_gcAttri->gc);
    for (int i = 0; i < _gcAttri->count; i++) {
      if ((entries[i] & 0x3FFFFFFF) == (unsigned)_chPos && (entries[i] >> 30) == 2)
        return true;
    }
    return false;
  }
  int GetCharCount() const { return IsDoubleWidth() ? 2 : 1; }
  unsigned char* GetCurrentPosData() { return _cur_data; }
public:
  int _ch_len                    = 0;
  intptr_t _savePos              = 0;
  int _saveChPos                 = 0;
  int _segsChStart               = 0;
  int _chPos                     = 0;
  int _value                     = 0;
  unsigned char *_start          = nullptr;
  unsigned char *_end            = nullptr;
  unsigned char *_cur_data       = nullptr;
  unsigned char *_segStart       = nullptr;
  unsigned char *_segEnd         = nullptr;
  TextLineTrait *_pTextTait      = nullptr;
  p_line_wrap_info *_wrapperInfo = nullptr;
  TextLine* _textline  = nullptr;
  p_line_gc_info* _gcAttri = nullptr;
};
} // namespace editor_model