#include "stdafx.h"
#include "NormalLine.h"
#include "BufferLine.h"
#include "textbuffer/SharedLineText.h"

namespace editor_model
{

  void NormalLine::AdjustBuflintHeaderOnMoveCopy()
  {
    if (IsBufLine()) {
      _p_buffer_line->_head = this;
    }
  }

  int NormalLine::GetByteLen()
  {
    if (IsBufLine()) {
      return _p_buffer_line->_len;
    }
    return (int)_len;
  }

  int NormalLine::GetLogicLines()
  {
    if (!IsVisiable())
    {
      return 0;
    }
    return GetSubLines();
  }

  int NormalLine::GetSubLines()
  {
    if (IsBufLine()) {
      return _len;
    } else {
      return 1;
    }
  }

  void NormalLine::SetSubLines(int lines)
  {
    if (IsBufLine()) {
      _len = lines;
    }
  }
  void NormalLine::SetLength(int len)
  {
    if (IsBufLine()) {
      _p_buffer_line->_len = len;
      if (_p_buffer_line->_shared != nullptr) {
        _p_buffer_line->_shared->SetLength(len);
      }
    }
    else
    {
      _len = len;
      if (_mem_mode == LINE_MEM_MODE_SHARED && _line_data != nullptr) {
        reinterpret_cast<SharedLineText*>(_line_data)->SetLength(len);
      }
    }
  }

  void NormalLine::InitLine()
  {
      _len                             = 0;
      _mem_mode                        = LINE_MEM_MODE_POOL;
      _line_data                       = nullptr;  // empty: no owned buffer yet
      _status                          = TEXTLINE_STATE_NORMAL_ITEM;
  }

  } // namespace editor_model