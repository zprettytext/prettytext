#include "stdafx.h"
#include "TextLineParser.h"

namespace editor_model
{
BOOL TextLineParser::GetOneLine(p_line_info *pLineInfo)
{
  if (_readpos == _len) {
    return FALSE;
  }

  *pLineInfo = {0};
  for (int i = _readpos; i < _len; i++) {
    if (inline_fast_is_edit_control(_pTxt[i])) {
      switch (_pTxt[i]) {
      case L'\x0d':
        pLineInfo->_enter_type = EnterMode_Mac;
        if (i < _len && _pTxt[i + 1] == L'\x0a') {
          pLineInfo->_enter_type = EnterMode_Win;
          i++;
        }
        pLineInfo->_text = &_pTxt[_readpos];
        _line_number++;
        pLineInfo->_len = i - _readpos + 1;
        _readpos        = i + 1;
        return TRUE;
      case L'\x0a':
        pLineInfo->_enter_type = EnterMode_Unix;
        _line_number++;
        pLineInfo->_text = &_pTxt[_readpos];
        pLineInfo->_len  = i - _readpos+ 1;
        _readpos         = i + 1;
        return TRUE;
      case L'\x09': pLineInfo->_has_tab = TRUE; break;
      }
    }
  }
  pLineInfo->_text       = &_pTxt[_readpos];
  pLineInfo->_len        = (int)(_len - _readpos);
  pLineInfo->_enter_type = EnterMode_Null;
  _readpos               = (int)_len;
  return TRUE;
}

int TextLineParser::GetLineNumber() const
{
  int lines = 0;
  for (int i = 0; i < _len; i++) {
    if (inline_fast_is_edit_control(_pTxt[i])) {
      switch (_pTxt[i]) {
      case L'\x0d':
        if (i < _len && _pTxt[i + 1] == L'\x0a') {
          i++;
        }
        lines++;
        break;
      case L'\x0a': lines++; break;
      }
    }
  }
  return lines;
}
} // namespace editor_model
