#include "stdafx.h"
#include "LogicLine.h"
#include "LineIterator.h"
#include "textbuffer/TextModel.h"

namespace editor_model
{
  bool LogicLine::GoNextLogicLine()
  {
    do
    {
      if (!_wrapperInfo || _sublineIndex >= _wrapperInfo->line_count - 1)
      {
        return GoNextLine(false);
      }

      _sublineIndex++;
      p_line_wrap_item& item = _wrapperInfo->wrap_item[_sublineIndex];
      _p_data = Buffer() + item.start_str_pos;
      _str_len = item.str_len;
      _ch_offset = item.start_char_pos;
      return true;
    } while (false);

    return false;
  }

  bool LogicLine::GoPreLogicLine()
  {
    bool bRet = false;
    do {
      if (!_wrapperInfo || _sublineIndex == 0) {
        return GoPreLine(true);
      }
      _sublineIndex--;
      p_line_wrap_item &item = _wrapperInfo->wrap_item[_sublineIndex];
      _p_data                = TextLine::Buffer() + item.start_str_pos;
      _str_len               = item.str_len;
      _ch_offset             = item.start_char_pos;

      return true;
    } while (false);
    return false;
  }

  bool LogicLine::GoNextLine(bool bLastLogicLine)
  {
    if (TextLine::NextVisableLine()) {
      _initLogicData(bLastLogicLine);
      return true;
    }

    return false;
  }

  bool LogicLine::GoPreLine(bool bLastLogicLine)
  {
    if (TextLine::PreVisableLine()) {
      _initLogicData(bLastLogicLine);
      return true;
    }

    return false;
  }

  bool LogicLine::IsLastWrapperLine()
  {
    return (!_wrapperInfo || _sublineIndex == _wrapperInfo->line_count - 1);
  }

  bool LogicLine::GotoSubLine(int offset)
  {
    if (_sublineIndex == offset) {
      return true;
    }
    bool bRet = false;

    do {
      if (!_wrapperInfo || offset > _wrapperInfo->line_count - 1) {
        break;
      }

      _sublineIndex = offset;
      p_line_wrap_item& item = _wrapperInfo->wrap_item[_sublineIndex];
      _p_data = TextLine::Buffer() + item.start_str_pos;
      _str_len = item.str_len;
      _ch_offset = item.start_char_pos;
      bRet = true;
    } while (false);

    return bRet;
  }

  bool LogicLine::GotoLine(int line, bool lastLogicLine)
  {
    if (TextLine::GotoLine(line, true)) {
      _initLogicData(lastLogicLine);
      return true;
    }

    return false;
  }

  bool LogicLine::GotoLineCol(int line, int col)
  {
    if (GotoLine(line, true)) {
      if (_wrapperInfo) {
        while (_wrapperInfo->wrap_item[_sublineIndex].start_char_pos > col)
          GoPreLogicLine();
      }
      return true;
    }

    return false;
  }
  
  bool LogicLine::DocToLine(double docy, LONG& line, double& outDocY)
  {
      if (GotoLogicLine(TextTree()->GetLogicLineByDocPos(docy))) {
          outDocY = GetLogicLine() * TextTree()->GetLineHeight();
          line = TextLine::GetLineNumber();
          return true;
      }
      return false;
  }

  bool LogicLine::DocToCol(double docx, LONG &outCol, double&outDocX, LineIterator &lineit)
  {
      outDocX = 0;
      outCol = _ch_offset;
      lineit.attach(this);
      
      auto textDrawCtx = TextTree()->CreateTextDrawContext();

      p_cache_docpos_info *pDocPosCache = nullptr;
      if (GetLogicLineLen() > CACHE_POSTION_LINE_LENGTH) {
          pDocPosCache = CheckGetDocCachePosItem();
          if (pDocPosCache) {
              if (abs(docx - pDocPosCache->doc_pos) < docx) {
                  outDocX = pDocPosCache->doc_pos;
                  outCol = pDocPosCache->start_char_pos;
                  textDrawCtx->SetCurrentWidth(outDocX);
                  lineit.set_pos(pDocPosCache->start_str_pos, pDocPosCache->start_char_pos);

                  if (pDocPosCache->doc_pos > docx) {
                      double chWidth = 0;
                      while (true) {
                          if (!lineit.seg_step_pre())
                              break;

                          chWidth = textDrawCtx->GetLineCharWidth(lineit,true);
                          outDocX -= chWidth;
                          outCol--;

                          if (outDocX < docx) {
                              break;
                          }
                      }
                  }
              }
          }
      }

      if (lineit.is_go_seg_end() || lineit.IsEnter())
          return true;

      float chWidth = 0;
      float tmp     = 0;
      while (true) {
          chWidth = textDrawCtx->GetLineCharWidth(lineit,false);
          tmp     = outDocX + chWidth;

          if (tmp >= docx && (tmp - docx > docx - outDocX)) {
              break;
          }
          outDocX += chWidth;
          outCol++;

          if (!lineit.seg_step_next() || lineit.IsEnter())
              break;
      }

      if (pDocPosCache) {
          if (lineit.IsEnter()) {
              lineit.prev();
          }
          pDocPosCache->start_str_pos  = (int)lineit.StrPos();
          pDocPosCache->start_char_pos = (int)lineit.ChPos();
          pDocPosCache->doc_pos        = outDocX;
      }
      return true;
  }


  bool LogicLine::DocToLineCol(const point &ptDoc, ZwPoint &ptLineCol, point &outDocPos)
  {
      if (DocToLine(ptDoc.y, ptLineCol.y, outDocPos.y)) {
          LineIterator line_iter(this);
          if (DocToCol(ptDoc.x, ptLineCol.x, outDocPos.x, line_iter)) {
              return true;
          }
      }
      return false;
  }
  
  bool LogicLine::LineColToDoc(const ZwPoint &ptLineCol, point &ptDoc)
  {
    bool bRet = false;
    if (GotoLineCol(ptLineCol.y, ptLineCol.x)) {
      ptDoc.y = TextTree()->GetLineHeight()*GetLogicLine();
      ptDoc.x = 0;
  
      LineIterator line_iter(this);
      int col = _ch_offset;
      auto textDrawCtx = TextTree()->CreateTextDrawContext();

      p_cache_docpos_info* pDocPosCache = nullptr;
      if (GetLogicLineLen() > CACHE_POSTION_LINE_LENGTH)
      {
        pDocPosCache = CheckGetDocCachePosItem();
        if (pDocPosCache)
        {
          if (abs(ptLineCol.x - pDocPosCache->start_char_pos) < ptLineCol.x)
          {
            ptDoc.x = pDocPosCache->doc_pos;
            col = pDocPosCache->start_char_pos;
            textDrawCtx->SetCurrentWidth(ptDoc.x);
            line_iter.set_pos(pDocPosCache->start_str_pos, pDocPosCache->start_char_pos);

            if (pDocPosCache->start_char_pos > ptLineCol.x)
            {
              float chWidth = 0;
              while (true) {
                if (!line_iter.seg_step_pre())
                  break;

                chWidth = textDrawCtx->GetLineCharWidth(line_iter,true);
                ptDoc.x -= chWidth;
                col--;

                if (col < ptDoc.x) {
                  break;
                }
              }
            }
          }
        }
      }

      if (line_iter.is_go_end() || line_iter.IsEnter())
        return true;
     
      float chWidth = 0;
      while (col < ptLineCol.x) {
        chWidth = textDrawCtx->GetLineCharWidth(line_iter,false);
        ptDoc.x += chWidth;
        col++;
  
        if (!line_iter.step_next() || line_iter.IsEnter())
          break;
      }
      return true;
    }
  
    return false;
  }

  void LogicLine::_initLogicData(bool bLastLogicLine)
  {
    _sublineIndex = 0;
    _wrapperInfo     = TextLine::GetWrapperInfo();
    if (_wrapperInfo) {
      if (!bLastLogicLine) {
        _sublineIndex = 0;
      } else {
        _sublineIndex = _wrapperInfo->line_count - 1;
      }
    }

    if (_wrapperInfo) {
      p_line_wrap_item &item = _wrapperInfo->wrap_item[_sublineIndex];
      _p_data                = TextLine::Buffer() + item.start_str_pos;
      _str_len               = item.str_len;
      _ch_offset             = item.start_char_pos;
    } else {
      _p_data    = TextLine::Buffer();
      _str_len   = TextLine::GetLength();
      _ch_offset = 0;
    }
  }

  bool LogicLine::GotoLogicLine(int logicLine)
  {
    if (TextTree()->GotoLogicLine(logicLine,*this))
    {
      _initLogicData();
      return GotoSubLine(logicLine - GetLogicLine());
    }
    return false;
  }


 int LogicLine::GetLogicCharCount()
 {
    int ret = utf8_ch_number(TextLine::Buffer(), TextLine::GetLength());
    ret -= TextLine::GetEnterLen();
    return ret;
 }

 int LogicLine::GetLogicLineLen()
 {
   return _str_len;
 }
}