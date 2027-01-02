#include "stdafx.h"
#include "BackForwardViewSearch.h"

namespace editor_model
{
  bool BackForwardViewSearch::SearchNext(TextModel* model, POINT& ptStart, SearchOutPara& outPara)
  {
    if (_searchStr.empty() || !model)
      return false;

    POINT ptTemp = ptStart;

    TextLine tmp_line(model, ptTemp.y, false);

    unsigned char* pLineText = NULL;
    while (tmp_line.IsValid())
    {
      pLineText = tmp_line.Buffer();
      int startByte = utf8_str_pos(pLineText, tmp_line.GetLength(), ptTemp.x);
      // utf8_str_pos returns -1 once the column is past the line's last char,
      // and Search(text, len, -1) would read src[-1]; move on instead.
      if (startByte < 0)
      {
        if (!tmp_line.NextLine())
        {
          break;
        }
        ptTemp.x = 0;
        ptTemp.y++;
        continue;
      }

      int pos = _forwardSearch.Search(pLineText, tmp_line.GetLength(), startByte);

      if (pos >= 0)
      {
        ptTemp.x = utf8_ch_number(pLineText, pos);
        outPara.start = ptTemp;
        outPara.len = utf8_ch_number((unsigned char*)_searchStr.c_str());
        return true;
      }
      if (!tmp_line.NextLine())
      {
        break;
      }

      ptTemp.x = 0;
      ptTemp.y++;
    }

    return false;
  }

  bool BackForwardViewSearch::SearchPrev(TextModel* model, const POINT& ptStart,SearchOutPara &outPara)
  {
    if (_searchStr.empty() || !model)
      return false;

    POINT ptTemp = ptStart;
    if (ptTemp.x == 0)
    {
        ptTemp.x = -1;
        ptTemp.y--;
    }

    if (ptTemp.y < 0)
    {
        return false;
    }

    TextLine tmp_line(model, ptTemp.y, false);
    if (ptTemp.x == -1) {
      ptTemp.x = tmp_line.GetCharNumber() - 1;
    }

    unsigned char* pLineText = tmp_line.Buffer();

    if (tmp_line.IsValid())
    {
      while (TRUE)
      {
        int pos = _backwardSearch.ReverseSearch(pLineText, tmp_line.GetLength(),
          utf8_str_pos(pLineText, tmp_line.GetLength(), ptTemp.x));

        if (pos >= 0)
        {
          ptTemp.x = utf8_ch_number(pLineText, pos);
          outPara.start = ptTemp;
          outPara.len = utf8_ch_number((unsigned char*)_searchStr.c_str());
          return true;
        }

        if (!tmp_line.PreLine() || !tmp_line.IsValid()) break;

        pLineText = tmp_line.Buffer();
        ptTemp.x = tmp_line.GetCharNumber() - 1;
        ptTemp.y--;
      }
    }

    return false;
  }

  bool BackForwardViewSearch::SearchNext(TextModel* model, const  SearchInputPara& inPara,SearchOutPara &outPara)
  {
    SetSearchText(inPara);
    POINT ptStart = inPara.start;
    if (SearchNext(model, ptStart,outPara)) {
      return true;
    }

    ptStart.x = 0;
    ptStart.y = 0;
    if (SearchNext(model, ptStart,outPara))
    {
      return true;
    }
    return false;
  }

  bool BackForwardViewSearch::SearchPrev(TextModel* model, const  SearchInputPara& inPara,SearchOutPara &outPara)
  {
    SetSearchText(inPara);
    POINT ptStart = inPara.start;

    if (ptStart.x >= _searchStr.length())
    {
      ptStart.x -= (int)_searchStr.length() + 1;
    }

    if (SearchPrev(model, ptStart,outPara))
    {
      return true;
    }

    ptStart.y = model->GetLines() - 1;
    ptStart.x = -1;
    if (SearchPrev(model, ptStart,outPara)) {
      return true;
    }

    return false;
  }

  void BackForwardViewSearch::SetSearchText(const  SearchInputPara& inPara)
  {
    if (inPara.searchText == _searchStr && _forwardSearch._searchFlags.GetEntireStatus() == inPara.flags)
    {
      return;
    }

    _searchStr = inPara.searchText;
    _forwardSearch._searchFlags.SetEntireStatus(inPara.flags);
    _backwardSearch._searchFlags.SetEntireStatus(inPara.flags);
    _forwardSearch.SetPattern((unsigned char*)_searchStr.c_str(), (int)_searchStr.length(), FORWARD_SEARCH);
    _backwardSearch.SetPattern((unsigned char*)_searchStr.c_str(), (int)_searchStr.length(), BACKWARD_SEARCH);
  }

  bool BackForwardViewSearch::ReplaceText(TextModel* model, const  SearchInputPara& inPara,const Range &textRange, const std::string& text)
  {
    SetSearchText(inPara);
    do
    {
      if (!model)
        break;

        std::unique_ptr<AbstractObject> modifyGroup;
        modifyGroup.reset(model->CreateModifyGroup());

        TextModifyPara paras;
        paras.modifyType = TextModifyType_DeleteRegion;
        paras.ptStartRowCol = textRange.Start().ToPont();
        paras.ptEndRowCol = textRange.End().ToPont();
        paras.flags = LINE_OPERATE_CARET_BEFORE_END | LINE_OPERATE_BEFORE_SELECT;
        model->ModifyText(paras, modifyGroup.get());

        TextModifyPara paras2;
        paras2.modifyType = TextModifyType_Insert;
        paras2.ptStartRowCol = textRange.Start().ToPont();
        paras2.text = text;
        paras2.flags = LINE_OPERATE_CARET_AFTER_END;
        model->ModifyText(paras2, modifyGroup.get());

        return true;

    } while (0);

    return false;
  }

  int BackForwardViewSearch::ReplaceAll(TextModel* model,const  SearchInputPara& inPara, const std::string& text)
  {
    SetSearchText(inPara);
    if (_searchStr.empty() || !model) return 0;

    int chReplaceLen = utf8_ch_number((const unsigned char*)text.c_str());
    // A multi-line replacement pushes the search start down to the end of its
    // last inserted line.
    int addLines = 0;
    const char *lastSegment = text.c_str();
    for (size_t i = 0; i < text.size(); i++) {
      if (text[i] == '\n') {
        addLines++;
        lastSegment = text.c_str() + i + 1;
      }
    }

    std::unique_ptr<AbstractObject> modifyGroup;
    modifyGroup.reset(model->CreateModifyGroup());

    SearchOutPara outPara;
    ZwPoint ptStart(0, 0);
    int count = 0;
    while (SearchNext(model, ptStart, outPara))
    {
      // SearchNext copies ptStart and only reports the match through
      // outPara.start, so anchor the edits on the real match instead of the
      // stale cursor we advanced ourselves.
      ZwPoint ptMatch = outPara.start.ToPont();

      TextModifyPara paras;
      paras.modifyType    = TextModifyType_DeleteRegion;
      paras.ptStartRowCol = ptMatch;
      // outPara.len is a char count, unlike _searchStr.length() (bytes), so
      // multi-byte (UTF-8) patterns delete the right span.
      paras.ptEndRowCol   = ZwPoint(ptMatch.x + outPara.len, ptMatch.y);
      model->ModifyText(paras, modifyGroup.get());

      TextModifyPara paras2;
      paras2.modifyType    = TextModifyType_Insert;
      paras2.ptStartRowCol = ptMatch;
      paras2.text          = text;
      model->ModifyText(paras2, modifyGroup.get());

      // Continue right after the replaced span so overlapping replacement text
      // is never re-matched (e.g. replacing "a" with "aa").
      if (0 == addLines) {
        ptStart = ZwPoint(ptMatch.x + chReplaceLen, ptMatch.y);
      } else {
        ptStart = ZwPoint(utf8_ch_number((const unsigned char*)lastSegment), ptMatch.y + addLines);
      }
      count++;
    }
 
    return count;
  }
}