#include "stdafx.h"
//#include "core/ZwTextLogic.h"
#include "Heighlight.h"
#include "editor/draw/LineDrawer.h"

namespace editor_app {
  Highlight::Highlight(EditorModel* pModel)
    :_findStringMemTrie(pModel->GetLineTrait()->_pMemPool)
  {
    _pModel = pModel;
    Reset();
  }

  BOOL Highlight::Reset()
  {
    _findStringMemTrie.ResetTree();
    _pSingleSelText = NULL;
    _singeSelTextLen = 0;
    return TRUE;
  }


  //HEIGHTLIGHTITEM* ZwHighlight::CreateHeightlightItem(unsigned char *pText,int len)
  //{
  //  HEIGHTLIGHTITEM* _pHeightItems = _heightItems.NewAndAddItem();
  //  _pHeightItems->text.InitFromTChar((char*)pText,len);
  //  _pHeightItems->_nCharNumber = utf8_ch_number(pText,len);
  //  _pHeightItems->kmpSearch.SetPattern(pText,len,FORWARD_SEARCH);
  //
  //  return _pHeightItems;
  //}

  BOOL Highlight::GetCaretTextInHeightlight(const ZwPoint& ptLineCol, ZwStringA* pStrText)
  {
    if (_findStringMemTrie._maxBranchLen == 0) return FALSE;
    BOOL bRet = FALSE;


    int nCaretColX = ptLineCol.x;

    editor_model::TextLine  textLine(_pModel);
    textLine.GotoLine(ptLineCol.y, false);
    editor_model::LineIterator selIteror(&textLine);
    selIteror.GotoChPos(nCaretColX);

    int backLen = (int)selIteror.StrPos();
    while (backLen - (int)selIteror.StrPos() < _findStringMemTrie._maxBranchLen)
    {
      if (!selIteror.prev_no_com_unicode()) break;
    }
    unsigned char* pData = selIteror._start;

    intptr_t curPos = selIteror.StrPos();
    int nHeightLightType = 0;
    int nPattermLen = 0;
    int nIndex;

    const unsigned char* p = _findStringMemTrie.CheckTokenListMaxLength(
      pData + curPos, (int)(selIteror.TotalLen() - curPos), nPattermLen, nHeightLightType, nIndex);

    int p1 = 0, p2 = 0;
    while (p)
    {
      curPos = p - pData;

      while (selIteror.StrPos() < curPos)  selIteror.step_next_no_compu_unicode();
      p1 = selIteror._chPos;

      if (nCaretColX < p1) break;

      while (selIteror.StrPos() < curPos + nPattermLen)  selIteror.step_next_no_compu_unicode();
      p2 = selIteror._chPos;


      if (nCaretColX >= p1 && nCaretColX < p2)
      {
        if (pStrText)
        {
          *pStrText = ZwStringA((const char*)pData + curPos, nPattermLen);
        }
        if (nHeightLightType & ZW_FINDSTR_ATTRI_HEIGHTLIGHT)
        {
          bRet = TRUE;
        }
        break;
      }

      curPos += nPattermLen;
      p = _findStringMemTrie.CheckTokenListMaxLength(
        pData + curPos, (int)(selIteror.TotalLen() - curPos), nPattermLen, nHeightLightType, nIndex);
    }

    return bRet;
  }

  int Highlight::UnHeightlightText(unsigned char* pText, int len, int nType, BOOL forceRepaint)
  {
    int nRet = 0;
    nRet = _findStringMemTrie.DelBranch(pText, len, nType);
    _findStringMemTrie.BuildACFailPointInfo();
    return nRet;
  }

  int  Highlight::HeightlightSelectText(const unsigned char* pText, int len, int heightType)
  {
    if (len > 512) return 0;

    BOOL bNeedBuildFailPointer = FALSE;
    if (_pSingleSelText)
    {
      _findStringMemTrie.DelBranch(_pSingleSelText, _singeSelTextLen, ZW_FINDSTR_ATTRI_SELECT);
      SAFE_FREE_POOL(_findStringMemTrie._pMemPool, _pSingleSelText);
      bNeedBuildFailPointer = TRUE;
    }

    if (pText && len > 0) {
      if (heightType & ZW_FINDSTR_ATTRI_SELECT) {
        _pSingleSelText = (unsigned char*)_findStringMemTrie._pMemPool->malloc_buffer(len + 1);
        _singeSelTextLen = len;
        memcpy(_pSingleSelText, pText, len);
        _pSingleSelText[len] = 0;
      }

      _findStringMemTrie.AddItems(pText, len, heightType);
      bNeedBuildFailPointer = TRUE;
    }

    if (bNeedBuildFailPointer)
    {
      _findStringMemTrie.BuildACFailPointInfo();
    }

    return 0;
  }

  int  Highlight::HeightlightText(const ZwStringA& text)
  {
    if (text.length() == 0 || text.length() > 512) return 0;

    _findStringMemTrie.AddItems((unsigned char*)text.c_str(), (int)text.length(), ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
    _findStringMemTrie.BuildACFailPointInfo();

    return 0;
  }


  void Highlight::GetHeightlightInfo(TextDrawContext& drawContext)
  {
    if (_findStringMemTrie._maxBranchLen == 0) return;

    editor_model::LineIterator it = drawContext.iteror;

    int startStrOffset = 0;
  
    int startStrPos = (int)it.StrPos();
    int nFindStart = startStrPos;
    int nFindEnd   = nFindStart + drawContext.logicLine.GetLogicLineLen();

    nFindStart = startStrPos - _findStringMemTrie._maxBranchLen;
    if (nFindStart < 0)
      nFindStart = 0;
    nFindEnd += _findStringMemTrie._maxBranchLen;

    if (nFindEnd - nFindStart > MAX_DRAW_LINE_LEN) {
      nFindEnd = nFindStart + MAX_DRAW_LINE_LEN - 1;
    }

    if (nFindEnd - startStrPos > it.RightLen())
    {
      nFindEnd = startStrPos + it.RightLen();
    }

    int index = 0;
    int nIndex = 0;
    intptr_t curPos = 0;
    int nHeightLightType = 0;
    int nPattermLen = 0;
    unsigned char* pData = it._start;

    const unsigned char* p = _findStringMemTrie.CheckTokenListMaxLength(pData + nFindStart, nFindEnd - nFindStart, nPattermLen, nHeightLightType, nIndex);
    while (p)
    {
      curPos = p - pData;
      while (it.StrPos() < curPos)
      {
        it.step_next_no_compu_unicode();
        index++;
      }

      while (it.StrPos() < curPos + nPattermLen)
      {
        if (it.StrPos() >= startStrPos)
        {
          drawContext._drawItemInfos[index].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
          drawContext._drawItemInfos[index].flags |= ZWSYNTAX_ATTI_SEARCH;
          if (nHeightLightType & ZW_FINDSTR_ATTRI_SELECT)
          {
            switch (*(it._cur_data))
            {
            case 0x0d:
            case 0x0a:
              drawContext._drawItemInfos[index].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER;
              break;
            case 0x09:
              drawContext._drawItemInfos[index].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE;
              break;
            case 0x20:
              drawContext._drawItemInfos[index].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE;
              break;
            }
          }
        }

        it.step_next_no_compu_unicode();
        index++;
        if (it.StrPos() - startStrPos >= nFindEnd) break;
      }

      nFindStart = (int)curPos + nPattermLen;
      p = _findStringMemTrie.CheckTokenListMaxLength(pData + nFindStart, nFindEnd - nFindStart, nPattermLen, nHeightLightType, nIndex);

    }

    return;
  }
}