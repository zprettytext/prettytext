#include "stdafx.h"
#include "DoubleclickSelectHelp.h"

namespace editor_app {

  bool DoubleclickSelectHelp::ProceesDoubleClick(const point& pos, LinePointInfo& linePointInfo)
  {
    bool ret = false;

    int chType = -1;
    editor_model::LogicLine logicLine = linePointInfo.logicLine;

    editor_model::LineIterator  line_iter;
    line_iter.attach(&logicLine);
    line_iter.GotoChPos(linePointInfo.lineCol.x);

    if (!line_iter.IsEnter())
    {
      _rightRange++;
      BOOL bNeedGoRight = TRUE;

      chType = _getCharType(line_iter._value);
      if (chType == ZWSELECT_CHAR_TYPE_SPACE)
      {
        if (line_iter.prev())
        {
          if (line_iter._value != ' ')
          {
            chType = _getCharType(line_iter._value);
            _leftRange++;
            _rightRange = 0;
            bNeedGoRight = FALSE;
          }
          else
          {
            line_iter.step_next();
          }
        }
      }

      if (bNeedGoRight)
      {
        line_iter.save_pos();
        while (line_iter.next_ignore_enter())
        {
          if (chType != _getCharType(line_iter._value)) break;
          _rightRange++;
        }
        line_iter.restore_pos();
      }
    }

    if (line_iter._chPos > 0)
    {
      if (chType < 0)
      {
        line_iter.prev();
        _leftRange++;
        chType = _getCharType(line_iter._value);
      }

      while (line_iter.prev())
      {
        if (chType != _getCharType(line_iter._value)) break;
        _leftRange++;
      }
    }

    if (_leftRange > 0 || _rightRange > 0)
    {
      ret = true;
    }

    return ret;
  }

  int DoubleclickSelectHelp::_getCharType(wchar_t ch)
  {
    int ret = ZWSELECT_CHAR_TYPE_SYMBOL;

    if (::IsCharAlphaNumeric(ch) || ch == L'_' || ch == L'$')
    {
      if (ch < 128)
      {
        ret = ZWSELECT_CHAR_TYPE_LETTER;
      }
      else
      {
        ret = ZWSELECT_CHAR_TYPE_CHARACTER;
      }
    }
    else if (ch == ' ' || ch == '\t')
    {
      ret = ZWSELECT_CHAR_TYPE_SPACE;
    }

    return ret;
  }
}