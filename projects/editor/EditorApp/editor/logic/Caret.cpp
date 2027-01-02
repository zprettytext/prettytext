#include "stdafx.h"
#include "Caret.h"
#include "editor/EditorModel/syntax/SyntaxService.h"
#include "PrettyUtils/ui/ResourceMgr/ZwGlobalData.h"

namespace editor_app {
  Caret::Caret(EditorView* hParentView)
  {
    _editView = hParentView;
    _caretWidth = 0;
  }
  Caret::~Caret() {}

  void Caret::SetCaretScreenPos(point& ptScreen, const UpdateCaretInfo& updateCaretInfo)
  {
    point ptDoc;
    _editView->ScreenToDocPos(ptScreen, ptDoc);

    ZwPoint       ptLineCol;
    point         ptDocPos;
    _editView->DocToLineCol(ptDoc, ptLineCol, ptDocPos);
    SetCaret(ptLineCol, ptDocPos, updateCaretInfo);
  }

  void Caret::MakeCaretPosValid()
  {
      point ptDoc;
      UpdateCaretInfo updateCaretInfo;
      updateCaretInfo.makeVisbale = false;
      _editView->LineColToDoc(_ptLineCol, ptDoc);
      SetCaret(_ptLineCol, ptDoc, updateCaretInfo);
  }

  void Caret::SetCaretLineCol(const ZwPoint& ptLineCol, const UpdateCaretInfo& updateCaretInfo)
  {
    point ptDoc;
    _editView->LineColToDoc(ptLineCol, ptDoc);
    SetCaret(ptLineCol, ptDoc, updateCaretInfo);
  }

  void Caret::UpdateCaretDocPos(const UpdateCaretInfo& updateCaretInfo)
  {
    point ptDoc;
    _editView->LineColToDoc(_ptLineCol, ptDoc);
    SetCaret(_ptLineCol, ptDoc, updateCaretInfo);
  }

  void Caret::SetCaret(const ZwPoint& ptLineCol, const point& ptDoc, const UpdateCaretInfo& updateCaretInfo)
  {
    if (!updateCaretInfo.forceChange && !_editView->_viewAttri.GetStatus(EditorAppAttri_ChangeCaret)) {
      return;
    }
    editor_model::TextLine text_line(_editView->GetEditorModel());
    // A document without lines (a failed load) or a stale caret line has no
    // position to place the caret on: keep the previous one instead of using a
    // line that does not exist.
    if (ptLineCol.y < 0 || !text_line.GotoLine(ptLineCol.y)) {
      LOG(WARNING) << "SetCaret: line " << ptLineCol.y << " does not exist, lines: "
                   << _editView->GetEditorModel()->GetLines();
      return;
    }

    if (updateCaretInfo.makeVisbale) _editView->MakeVisable(ptDoc, false);
    InvalidCaretLineRect();
    _ptLineCol = ptLineCol;
    _ptDocPos = ptDoc;
    InvalidCaretLineRect();

    text_line.IsCaretPosValid(_editView->GetEditorModel()->GetLineTrait(), _ptLineCol.x);
   
    if (updateCaretInfo.updateMatchInfo) UpdateBracketMatch();
    OS_SetCaretPos(updateCaretInfo.forceChange, updateCaretInfo.updateStatusBar);
  }

  void Caret::UpdateBracketMatch()
  {
    if (_inBracketMatch) {
      InvalidateBracketLines();
      _inBracketMatch = false;
    }

    if (_editView == nullptr) return;
    editor_app::EditorModel* model = _editView->GetEditorModel();
    if (model == nullptr || !model->IsValid()) return;

    // While the document is being edited (and until the delayed re-match after
    // the highlight parse) the bracket highlight stays hidden, so the caret is
    // not paired against a stale snapshot.
    if (!model->IsHighlightSettled()) return;

    const syntax::BracketMatch match = syntax::SyntaxService::Instance().GetBracketMatch(
        model->GetGuid(), static_cast<uint32_t>(_ptLineCol.y),
        static_cast<uint32_t>(_ptLineCol.x));
    if (!match.valid) return;

    ZwPoint openPt;
    ZwPoint closePt;
    if (!model->GetLineColByByteOffset(static_cast<int>(match.open_byte), openPt)) return;
    if (!model->GetLineColByByteOffset(static_cast<int>(match.close_byte), closePt)) return;

    _ptBracketMatchStart = openPt;
    _ptBracketMatchEnd   = closePt;
    _inBracketMatch      = true;
    InvalidateBracketLines();
  }

  void Caret::InvalidateBracketLines()
  {
    if (_editView == nullptr) return;
    const ZwRect startLine(ZwPoint(0, _ptBracketMatchStart.y),
                           ZwPoint(0, _ptBracketMatchStart.y));
    _editView->InvalidTextRegion(startLine, false);
    if (_ptBracketMatchEnd.y != _ptBracketMatchStart.y) {
      const ZwRect endLine(ZwPoint(0, _ptBracketMatchEnd.y),
                           ZwPoint(0, _ptBracketMatchEnd.y));
      _editView->InvalidTextRegion(endLine, false);
    }
  }

  void Caret::GetBracketMatchInfo(DrawItemInfo* fontItemInfo, int nLine, int startCol)
  {
    if (!_inBracketMatch || fontItemInfo == nullptr) return;
    if (_ptBracketMatchStart.y == nLine) {
      const int index = _ptBracketMatchStart.x - startCol;
      if (index >= 0 && index < 1024) {
        fontItemInfo[index].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
      }
    }
    if (_ptBracketMatchEnd.y == nLine) {
      const int index = _ptBracketMatchEnd.x - startCol;
      if (index >= 0 && index < 1024) {
        fontItemInfo[index].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
      }
    }
  }

  void Caret::OnClick(const mouse_button& btn, LinePointInfo& linePointInfo)
  {
    if (!btn.down || btn.state != mouse_button::left  /*|| btn.pos.x - _editView->get_region().left <= _editView->GetFixLeftWidth()*/)
    {
      return;
    }

    UpdateCaretInfo updateCaretInfo;
    SetCaret(linePointInfo.lineCol, linePointInfo.docPos, updateCaretInfo);
  }

  void Caret::ShowCaret(bool show)
  {
    if (show && !_show)
    {
      _lastBlurTicket = GetTickCount64();
      _blurShow = true;
    }
    _show = show;
    //InvalidCaretLineRect();
  }

  BOOL Caret::ShowCaretRelativeY(int len, const UpdateCaretInfo& updateCaretInfo)
  {
    if (len == 0) return TRUE;

    point ptDoc(_ptDocPos);
    ptDoc.y += _editView->_editModel->GetLineHeight() * len;
    if (_inUpdown)
      ptDoc.x = _upDownPos;

    ZwPoint         ptLineCol;
    point         ptDocPos;
    _editView->DocToLineCol(ptDoc, ptLineCol, ptDocPos);
    SetCaret(ptLineCol, ptDocPos, updateCaretInfo);
    return TRUE;
  }

  BOOL Caret::ShowCaretRelativeX(int len, BOOL bLogic, BOOL bWrapper, const UpdateCaretInfo& updateCaretInfo)
  {
    //LOG(INFO)<<__FUNCTION__;
    if (len == 0) return TRUE;
    //DEBUG_OUTPUT_POS;
    EditorModel* editorModel = _editView->_editModel;
    ZwPoint ptLineCol(_ptLineCol);

    int lineChCount = 0;
    editor_model::LogicLine logicLine(editorModel);
    logicLine.GotoLineCol(_ptLineCol.y, _ptLineCol.x);

    if (len > 0)
    {
      lineChCount = logicLine.GetLogicCharCount() - _ptLineCol.x;
      while (len > 0)
      {
        if (len > lineChCount)
        {
          len -= lineChCount;
          ptLineCol.x += lineChCount;
          if (!logicLine.GoNextLine(false)) break;
          lineChCount = logicLine.GetLogicCharCount();
          ptLineCol.x = 0;
          len--;
        }
        else
        {
          ptLineCol.x += len;
          if (logicLine._wrapperInfo)
          {
            while (!logicLine.IsLastWrapperLine())
            {
              if (!logicLine.GoNextLogicLine() || logicLine._ch_offset > ptLineCol.x)
              {
                break;
              }
            }
          }
          len = 0;
          break;
        }
      }
    }
    else
    {
      len = -len;

      lineChCount = _ptLineCol.x;
      ptLineCol.x = lineChCount;

      while (len > 0)
      {
        if (len > lineChCount)
        {
          len -= lineChCount;
          ptLineCol.x -= lineChCount;
          if (!logicLine.GoPreLine(TRUE)) break;
          lineChCount = logicLine.GetLogicCharCount();
          ptLineCol.x = lineChCount;
          len--;
        }
        else {
          ptLineCol.x -= len;
          if (logicLine._wrapperInfo) {
            while (1) {
              if (logicLine._ch_offset <= ptLineCol.x) {
                len = 0;
                break;
              }
              logicLine.GoPreLogicLine();
            }
          }
          break;
        }
      }
    }

    InvalidCaretLineRect();
    ptLineCol.y = logicLine.GetLineNumber();
    point ptDoc;
    logicLine.LineColToDoc(ptLineCol, ptDoc);
    SetCaret(ptLineCol, ptDoc, updateCaretInfo);
    return TRUE;
  }

  bool Caret::IsInScreenRegion()
  {
    point ptScreen;
    _editView->DocToScreenPos(_ptDocPos, ptScreen);
    rect rc = _editView->get_region();
    rc.left += _editView->GetFixLeftWidth();
    rc.top -= _editView->_editModel->GetLineHeight();
    return rc.includes(ptScreen);
  }

  bool Caret::HandleKey(context const& ctx, key_info k)
  {
    if (k.action == key_action::release
      || k.action == key_action::unknown
      )
    {
      return false;
    }

    if (!_inUpdown && (k.key == key_code::up || k.key == key_code::down))
    {
      _inUpdown = true;
      _upDownPos = _ptDocPos.x;
    }

    if (k.key != key_code::up && k.key != key_code::down)
    {
      _inUpdown = false;
    }

    UpdateCaretInfo updateCaretInfo;
    switch (k.key)
    {
    case key_code::up:
      ShowCaretRelativeY(-1, updateCaretInfo);
      break;
    case key_code::down:
      ShowCaretRelativeY(1, updateCaretInfo);
      break;
    case key_code::left:
      ShowCaretRelativeX(-1, TRUE, TRUE, updateCaretInfo);
      break;
    case key_code::right:
      ShowCaretRelativeX(1, TRUE, TRUE, updateCaretInfo);
      break;

    case key_code::home:
    {
      UpdateCaretInfo updateCaretInfo;
      if (k.modifiers & mod_action)
      {
        SetCaretLineCol(ZwPoint(0, 0), updateCaretInfo);
      }
      else
      {
        SetCaretLineCol(ZwPoint(0, _ptLineCol.y), updateCaretInfo);
      }
      return false; //scroll bar need process this key
    }
    case key_code::end:
    {
      UpdateCaretInfo updateCaretInfo;
      if (k.modifiers & mod_action)
      {
        SetCaretLineCol(ZwPoint(0, (std::numeric_limits<int>::max)()), updateCaretInfo);
      }
      else
      {
        SetCaretLineCol(ZwPoint((std::numeric_limits<int>::max)(), _ptLineCol.y), updateCaretInfo);
      }
      return false; //scroll bar need process this key
    }
    }

    return false;
  }

  void Caret::OS_SetCaretPos(BOOL bForceChange, BOOL bUpdateStatusBar)
  {
    //LOG(INFO) << __FUNCTION__;

    bool showCaret = false;
    if (bForceChange || _editView->_viewAttri.GetStatus(EditorAppAttri_ChangeCaret))
    {
      editor_model::TextLine startLine(_editView->_editModel, _ptLineCol.y, false);
      if (startLine.IsValid()) {
        editor_model::LineIterator line_iter(&startLine);
        line_iter.GotoChPos(_ptLineCol.x);
        _curChar = line_iter._value;
        std::wstring text;
        text.resize(1);
        text[0] = _curChar;
        OutputDebugStringW(text.c_str());
      }
      //::SetCaretPos(ptSreenPos.x, ptSreenPos.y);
      //LOG(INFO)<<"::SetCaretPos: x"<<x<<" y: "<<y;
      if (bUpdateStatusBar) {
        UpdateStatusBar();
      }

      showCaret = true;
    }
    ShowCaret(showCaret);
  }

  void Caret::OnFocus(bool hasFocus)
  {
    ShowCaret(hasFocus);
  }


  void Caret::MakeVisable()
  {
    //_editView->_scrollCtrl.MakeVisable(_ptDocPos,FALSE);
  }

  void Caret::InvalidCaretLineRect()
  {
    rect rcTemp = GetCaretLineRect();
    _editView->InvalidScreenRegion(rcTemp);
  }

  rect Caret::GetCaretLineRect()
  {
    rect rcTemp(_editView->get_region());
    //rcTemp.left = _editView->_linemarker.GetWidth();

    point ptCaretScreen;
    _editView->DocToScreenPos(_ptDocPos, ptCaretScreen);
    rcTemp.top = ptCaretScreen.y;
    rcTemp.bottom = rcTemp.top + _editView->_editModel->GetLineHeight();
    return rcTemp;
  }

  bool Caret::GetImeInputPos(context const& ctx, point& pos)
  {
    _editView->DocToScreenPos(_ptDocPos, pos);
    return true;
  }

  void Caret::SetImeInputPos()
  {
    // Move IME Window to current caret position
    /*HIMC hIMC = ::ImmGetContext(*_editView);
    ZwPoint pos;
    _editView->DocToScreenPos(_ptDocPos, pos);
    ::SetCaretPos(pos.x, pos.y);

    CANDIDATEFORM	candf;
    candf.dwIndex = 0;
    candf.dwStyle = CFS_EXCLUDE;
    candf.ptCurrentPos.x = static_cast<int>(pos.x);
    candf.ptCurrentPos.y = static_cast<int>(pos.y);
    BOOL ret = ImmSetCandidateWindow(hIMC, &candf);


    COMPOSITIONFORM CompForm;
    CompForm.dwStyle = CFS_POINT;
    CompForm.ptCurrentPos.x = static_cast<int>(pos.x);
    CompForm.ptCurrentPos.y = static_cast<int>(pos.y);
    ret = ::ImmSetCompositionWindow(hIMC, &CompForm);*/


    /*ZwFontFace *font = _editView->GetDefautFont();
    if (font)
    {
      LOGFONT LogFont = { 0 };
      ::GetObject(font->_hFont, sizeof(LOGFONT), &LogFont);
      ::ImmSetCompositionFont(hIMC, &LogFont);
    }*/

    //::ImmReleaseContext(*_editView, hIMC);
  }

  void Caret::OnInsertText(const ZwPoint& p1, const ZwPoint& p2)
  {
    /* if (_caretSatus.GetStatus(ZWCARET_SATAUS_BracketMatch))
     {
       InsertAdjustLineCol(p1, p2, _ptBracketMatchStart);
       InsertAdjustLineCol(p1, p2, _ptBracketMatchEnd);
       _editView->InvalidTextRegion(ZwRect(_ptBracketMatchStart, _ptBracketMatchEnd), FALSE);
     }*/
  }

  void Caret::OnDeleteText(const ZwPoint& p1, const ZwPoint& p2)
  {
    if (_caretSatus.GetStatus(_inBracketMatch))
    {
      /*if (!DeleteAdjustLineCol(p1, p2, _ptBracketMatchStart))
      {
        _caretSatus.UnSetStatus(ZWCARET_SATAUS_BracketMatch);
      }*/
      /*if (!DeleteAdjustLineCol(p1, p2, _ptBracketMatchEnd))
      {
        _caretSatus.UnSetStatus(ZWCARET_SATAUS_BracketMatch);
      }
      _editView->InvalidTextRegion(ZwRect(_ptBracketMatchStart, _ptBracketMatchEnd), FALSE);*/
    }
  }

  void Caret::OnIdle(int64_t idleCnt)
  {
    if (!_show || !IsInScreenRegion())
    {
      return;
    }

    if (GetTickCount64() - _lastBlurTicket > 500)
    {
      _lastBlurTicket = GetTickCount64();
      _blurShow = !_blurShow;
      InvalidCaretLineRect();
    }
  }

  void Caret::OnActive(bool active)
  {

  }

  void Caret::draw_caret(context const& ctx)
  {
    if (!_editView->GetEditorModel()->IsVadlid())
    {
        return;
    }

    // An inactive window cannot take input, so a blinking caret there is a false
    // promise. The terminal keeps blinking on its own schedule (contour owns that
    // timer and never asks about focus), which is why this is checked where the
    // caret is painted rather than where it is told to show.
    if (!ZwBaseGetGlobalData()->GetIsAppActive())
    {
      return;
    }

    if (!_show  || !IsInScreenRegion() || !_editView->HasFocus() ||
      !_editView->_viewAttri.GetStatus(EditorAppAttri_ShowCaret))
    {
      return;
    }
    if (!_blurShow && !_insertMode)
    {
      return;
    }

    point ptSreenPos;
    _editView->DocToScreenPos(_ptDocPos, ptSreenPos);

   
    auto  left  = ptSreenPos.x;
    auto  top   = ptSreenPos.y;
    if (!_insertMode)
    {
      auto  width = 1.0f;
      ctx.canvas.SetLineWidth(width);
      ctx.canvas.SetColor(rgba(255, 255, 255, 255));
      ctx.canvas.DrawLine({left, top}, {left, top + _editView->_editModel->GetLineHeight()});
    }
    else
    {
      auto ch = _curChar;
      if (ch == '\x09')
      {
        ch = '\x20';
      }

      DrawItemInfo drawItemInfo;
      _editView->GetEditorModel()->GetFontProfile()->GetDrawItemInfo({(unsigned)ch, 0}, drawItemInfo);

      rect rc(left, top, left + drawItemInfo.width, top + _editView->_editModel->GetLineHeight());
      ctx.canvas.SetColor(FromColor(_editView->_theme->Get(pretty_theme::ColorId::EditorFront)));
      ctx.canvas.FillRect(rc);
      if (!fast_issapce(ch))
      {
        ctx.canvas.SetColor(FromColor(_editView->_theme->Get(pretty_theme::ColorId::EditorBack)));
        
        drawItemInfo.font->DrawGlyphRun(ctx, {ptSreenPos.x, top + _editView->_editModel->GetLineHeight()},
          &drawItemInfo, 0, 1);
      }
    }
  }

  void Caret::UpdateStatusBar()
  {
      if (EditorSI.GetAppMgr().IsForegroundApp(_editView->_editorApp))
      {
          ZwStringA strTmp;
          strTmp.Format("C%d,L%d", _ptLineCol.x, _ptLineCol.y + 1);
          element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_LineCol), strTmp);

          strTmp.Format("U+%04X", _curChar);
          element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_Unicode), strTmp);
      }
  }

}
