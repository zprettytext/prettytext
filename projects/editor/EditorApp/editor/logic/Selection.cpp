#include "stdafx.h"
#include "Selection.h"
#include "Caret.h"
#include "editor/draw/Syntax.h"
#include "editor/utils/DoubleclickSelectHelp.h"

namespace editor_app
{
Selection::Selection(EditorView *pParentView)
{
    _editView                 = pParentView;
    _mouse_move_speed_counter = 0;
}

void Selection::NotifySelectionChanged()
{
    if (_onSelectionChanged) {
        _onSelectionChanged();
    }
}

BOOL Selection::InSelectRegion(const ZwPoint &ptLineCol, const point &ptDoc)
{
    if (HasSelectRegion()) {
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            ZwPoint ptCmp = {ptLineCol.x, ptLineCol.y};
            if (ComparePoint(_ptStartColRow, ptCmp) <= 0 && ComparePoint(_ptEndColRow, ptCmp) >= 0) {
                return TRUE;
            }
        } else {
            const int x = (int)ptDoc.x;
            const int y = (int)ptDoc.y;
            if (x >= _ptStartColRow.x && x <= _ptEndColRow.x && y >= _ptStartColRow.y
                && y <= _ptEndColRow.y) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

LRESULT Selection::OnSetSelStart()
{
    // for cmd app,caret can't changed,so there is a bug.
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_SEL_START)) {
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            _ptLBDown = _ptStartColRow = _editView->_lastClickPos;
        } else {
            const point& docPos = _editView->GetCaret()._ptDocPos;
            _ptLBDown = _ptStartColRow = ZwPoint((int)docPos.x, (int)docPos.y);
        }

        _selSatus.SetStatus(ZWSELECT_SATAUS_SEL_START);
    } else {
        ChooseSelectModByCtrlKey();
        ZwPoint tmp;
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            tmp = _editView->_lastClickPos;
        } else {
            const point& docPos = _editView->GetCaret()._ptDocPos;
            tmp = ZwPoint((int)docPos.x, (int)docPos.y);
        }

        _setSelRegion(_ptLBDown, tmp);
        _selSatus.UnSetStatus(ZWSELECT_SATAUS_SEL_START);
    }

    return 0;
}

LRESULT Selection::OnRButtonDown(WPARAM wParam, LPARAM lParam)
{
    point ptMouse; // (lParam);
    point doc;
    ZwPoint lineCol;
    _editView->ScreenToDocLineCol(ptMouse, doc, lineCol);

    BOOL setCaret = TRUE;
    if (HasSelectRegion()) {
        setCaret = !InSelectRegion(lineCol, doc);
        if (setCaret) {
            CancelSelRegion();
        }
    }

    if (setCaret) {
        UpdateCaretInfo updateCaretInfo;
        _editView->GetCaret().SetCaret(lineCol, doc, updateCaretInfo);
    }
    return 0;
}

void Selection::OnLeftButtonDown(const point &pos, LinePointInfo &linePointInfo)
{
    _selSatus.SetStatus(ZWSELECT_SATAUS_LEFTBUTTON_DOWN);
    // SetCapture(*_editView);

    // Holding Alt while starting a selection enters block/column mode.
    const bool altHeld = (GetCtrlKeyState() & CTRLKEY_STATE_ALT) != 0;

    if (HasSelectRegion()) {
        if (_selSatus.GetStatus(ZWSELECT_SATAUS_MOUSE_INSELECTREGION)) {
            _dwLButtondownMouseinTime = GetTickCount64();
            _selSatus.SetStatus(ZWSELECT_SATAUS_CAN_DRAG);
        }
    }

    if (altHeld || _selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)
        || !_selSatus.GetStatus(ZWSELECT_SATAUS_MOUSE_INSELECTREGION)) {

        CancelSelRegion();
        _selSatus.UnSetStatus(ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT | ZWSELECT_SATAUS_SEL_START
                              | ZWSELECT_SATAUS_CAN_DRAG);
        _selSatus.SetStatus(ZWSELECT_SATAUS_PROCESSING | ZWSELECT_SATAUS_SETTIMER);
        // SetTimer(*_editView,(UINT_PTR)this,1,NULL);
        if (altHeld) {
            _selSatus.SetStatus(ZWSELECT_SATAUS_COLUMN_MOD);
            _ptLastLBDown = _ptLBDown =
                ZwPoint((int)linePointInfo.rawPos.x, (int)linePointInfo.rawPos.y);
            set_cursor(cursor_type::cross_hair);
        } else {
            _ptLastLBDown = _ptLBDown = linePointInfo.lineCol;
        }
    }
}

void Selection::OnLButtonUp(const mouse_button& btn, LinePointInfo& linePointInfo)
{
    // ReleaseCapture();
    // if (_selSatus.GetStatus(ZWSELECT_SATAUS_SETTIMER))  KillTimer(*_editView,(UINT_PTR)this);
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_DRAG))
    {
        if (!_editView->get_region().includes(btn.pos)) {
            return;
        }
        auto& caret = _editView->GetCaret();
        if (!InSelectRegion(caret._ptLineCol, caret._ptDocPos)) {
            POINT ptTmp = caret._ptLineCol;
            if (ComparePoint(ptTmp, _ptEndColRow) >= 0) {
                if (ptTmp.y == _ptEndColRow.y) {
                    if (_ptEndColRow.y == _ptStartColRow.y) {
                        // like this **************sssssssss************|
                        ptTmp.x -= _ptEndColRow.x - _ptStartColRow.x;
                    }
                    else {
                        // like this **************sssssssss
                        //          sssssssss************|
                        ptTmp.x -= _ptEndColRow.x;
                    }
                }
                ptTmp.y -= _ptEndColRow.y - _ptStartColRow.y;
            }

            PrettyBuffer buffer;
            if (GetSelectText(buffer)) {
                InvokeParas notifyParas;
                notifyParas.strv = std::string(buffer.CharData(), buffer.Size());
                notifyParas.pt = linePointInfo.docPos;
                if (_editView->GetEditorApp()->Invoke(EditorAppCmd_OnDragDropText, notifyParas) > 0)
                {
                    return;
                }
                std::unique_ptr<editor_model::AbstractObject> modifyGroup;
                modifyGroup.reset(_editView->GetEditorModel()->CreateModifyGroup());
                if (!(GetCtrlKeyState() & CTRLKEY_STATE_CTRL)){
                    DeleteSelectedText(modifyGroup.get(),
                        LINE_OPERATE_BEFORE_SELECT | LINE_OPERATE_CARET_BEFORE_END);
                }

                editor_model::TextModifyPara paras;
                paras.modifyType = editor_model::TextModifyType_Insert;
                paras.ptStartRowCol = ptTmp;
                paras.text = ZwStringA((char*)buffer, buffer.Size());
                paras.flags = LINE_OPERATE_CARET_AFTER_END | LINE_OPERATE_END_SELECT;
                _editView->GetEditorModel()->ModifyText(paras, modifyGroup.get());
            }
        }
    }
    else if (_selSatus.GetStatus(ZWSELECT_SATAUS_MOUSE_INSELECTREGION)
        && GetTickCount64() - _dwLButtondownMouseinTime < 400) {
        CancelSelRegion();
    }
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        /* ZwRect rc(_ptStartColRow, _ptEndColRow);
         ZwRect rcScreen;
         _editView->DocToScreenRegion(rc, FALSE, rcScreen);
         _editView->InvalidRegion(rcScreen);*/
    }

    _selSatus.UnSetStatus(ZWSELECT_SATAUS_SETTIMER | ZWSELECT_SATAUS_LEFTBUTTON_DOWN
                          | ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT | ZWSELECT_SATAUS_PROCESSING);
}

void Selection::OnClick(const mouse_button &btn, LinePointInfo &linePointInfo)
{
    if (btn.state == mouse_button::left) {
        if (btn.down) {
            std::string dddd = std::to_string(btn.num_clicks);

            if (2 == btn.num_clicks) {
                OnLButtonDoubleClick(btn.pos, linePointInfo);
            } else {
                OnLeftButtonDown(btn.pos, linePointInfo);
            }
        } else {
            OnLButtonUp(btn, linePointInfo);
        }
    }
}

void Selection::OnLButtonDoubleClick(const point &pos, LinePointInfo &linePointInfo)
{
    DoubleclickSelectHelp doubleClickHelp(_editView);
    if (doubleClickHelp.ProceesDoubleClick(pos, linePointInfo)) {
        POINT ptLineCol = linePointInfo.lineCol;
        ptLineCol.x -= doubleClickHelp._leftRange;
        int select_len = doubleClickHelp._leftRange + doubleClickHelp._rightRange;

        SetSingleLineSelecteRegion(ptLineCol, select_len, TRUE);
        InitSingelLineSearch();
    }
}

void Selection::OnDrag(const point& pos, LinePointInfo& linePointInfo)
{
    if (_editView->_viewAttri.GetStatus(EditorAppAttri_Dragdrop) &&
      _selSatus.GetStatus(ZWSELECT_SATAUS_DRAG| ZWSELECT_SATAUS_CAN_DRAG))
    {
        _selSatus.SetStatus(ZWSELECT_SATAUS_DRAG);

        if (!_editView->get_region().includes(pos)) {
            set_cursor(cursor_type::drag_disable);
            return;
        }

        UpdateCaretInfo updateCaretInfo;
        _editView->GetCaret().SetCaretLineCol(linePointInfo.lineCol, updateCaretInfo);
       
        auto& caret = _editView->GetCaret();
        if (!InSelectRegion(caret._ptLineCol, caret._ptDocPos)) {
            if (!(GetCtrlKeyState() & CTRLKEY_STATE_CTRL))
            {
                set_cursor(cursor_type::drag_move);
            }
            else
            {
                set_cursor(cursor_type::drag_copy);
            }
        }
        else
        {
            set_cursor(cursor_type::drag_disable);
        }
    }
    else if (_selSatus.GetStatus(ZWSELECT_SATAUS_PROCESSING)) 
    {
        ChooseSelectModByCtrlKey();

        UpdateCaretInfo updateCaretInfo;
        _editView->GetCaret().SetCaret(linePointInfo.lineCol, linePointInfo.docPos, updateCaretInfo);
        _editView->MakeVisable(linePointInfo.docPos, false);
        point ptTemp = pos;
        _selSatus.UnSetStatus(ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT);
        /* ZwRect rcTemp(_editView->_rcClient);
         rcTemp.left += _editView->GetFixLeftWidth();
         if (!rcTemp.PtInRect(ptTemp))
         {
           _selSatus.SetStatus(ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT);
         }*/

        ZwPoint tmp;
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            tmp = linePointInfo.lineCol;
        }
        else {
            tmp = ZwPoint((int)linePointInfo.rawPos.x, (int)linePointInfo.rawPos.y);
        }
        if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            set_cursor(cursor_type::cross_hair);
        } else {
            set_cursor(cursor_type::ibeam);
        }
        _setSelRegion(_ptLBDown, tmp);
        InitSingelLineSearch();
        //_editView->GetCaretCtrl().MakeVisable(linePointInfo.docPos,FALSE);
        _ptLastLBDown = tmp;
    }
}

void Selection::OnCursor(const point &pos, LinePointInfo &linePointInfo, cursor_type& cursorType)
{
    point ptMouse(pos);
    _selSatus.UnSetStatus(ZWSELECT_SATAUS_MOUSE_INSELECTREGION|ZWSELECT_SATAUS_DRAG| ZWSELECT_SATAUS_CAN_DRAG);
    if (HasSelectRegion() && InSelectRegion(linePointInfo.lineCol, linePointInfo.docPos)) {
        _selSatus.SetStatus(ZWSELECT_SATAUS_MOUSE_INSELECTREGION);
        cursorType = cursor_type::arrow;
    }
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        cursorType = cursor_type::cross_hair;
    }
}

void Selection::ChooseSelectModByCtrlKey()
{
    const bool altHeld    = (GetCtrlKeyState() & CTRLKEY_STATE_ALT) != 0;
    const bool columnMode = _selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD) != 0;
    if (altHeld == columnMode) {
        return;
    }

    // Convert the anchor between line/col and document pixels so the region
    // keeps pointing at the same text when the mode changes mid-drag.
    if (altHeld) {
        point docPos;
        if (!_editView->LineColToDoc(_ptLBDown, docPos)) {
            return;
        }
        _ptLBDown = ZwPoint((int)docPos.x, (int)docPos.y);
    } else {
        ZwPoint lineCol;
        point outDocPos;
        point docPos = {(double)_ptLBDown.x, (double)_ptLBDown.y};
        if (!_editView->DocToLineCol(docPos, lineCol, outDocPos)) {
            return;
        }
        _ptLBDown = lineCol;
    }

    CancelSelRegion();
    _selSatus.SetStatus(ZWSELECT_SATAUS_COLUMN_MOD, altHeld);
    _ptLastLBDown = _ptLBDown;
    _editView->InvalidFull(FALSE);
}

namespace {
void MarkSelectDrawItem(DrawItemInfo &item)
{
    item.sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSelectionFront);
    item.flags |= ZWSYNTAX_ATTI_SELECT;
    if (item.width == 0) {
        return;
    }
    switch (item.uniCode) {
    case 0x0d:
    case 0x0a: item.flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER; break;
    case 0x09: item.flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE; break;
    case 0x20: item.flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE; break;
    }
}
} // namespace

void Selection::GetSelectInfo(DrawItemInfo *fontItemInfo, int nLine, int nCloumn, int chNumber)
{
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION))
        return;
    // printf("nLine:%d\n",nLine);
    // printf("%d,%d,%d,%d\n",_ptSelStartPhysicColRow.y,_ptSelStartPhysicColRow.x,_ptSelEndPhysicColRow.y,_ptSelEndPhysicColRow.x);
    if (nLine < _ptStartColRow.y || nLine > _ptEndColRow.y)
        return;

    if (_ptStartColRow.y == _ptEndColRow.y) {
        for (int i = 0; i < chNumber; i++) {
            int curCol = nCloumn + i;
            if (curCol >= _ptStartColRow.x && curCol < _ptEndColRow.x) {
                fontItemInfo[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSelectionFront);
                fontItemInfo[i].flags |= ZWSYNTAX_ATTI_SELECT;
                if (fontItemInfo[i].width == 0)
                    continue;
                switch (fontItemInfo[i].uniCode) {
                case 0x0d:
                case 0x0a: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER; break;
                case 0x09: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE; break;
                case 0x20: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE; break;
                }
            }
        }
    } else if (nLine > _ptStartColRow.y && nLine < _ptEndColRow.y) {
        for (int i = 0; i < chNumber; i++) {
            fontItemInfo[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSelectionFront);
            fontItemInfo[i].flags |= ZWSYNTAX_ATTI_SELECT;
            if (fontItemInfo[i].width == 0)
                continue;
            switch (fontItemInfo[i].uniCode) {
            case 0x0d:
            case 0x0a: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER; break;
            case 0x09: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE; break;
            case 0x20: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE; break;
            }
        }
    } else if (nLine == _ptStartColRow.y) {
        for (int i = 0; i < chNumber; i++) {
            if (nCloumn + i >= _ptStartColRow.x) {
                fontItemInfo[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSelectionFront);
                fontItemInfo[i].flags |= ZWSYNTAX_ATTI_SELECT;
                if (fontItemInfo[i].width == 0)
                    continue;
                switch (fontItemInfo[i].uniCode) {
                case 0x0d:
                case 0x0a: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER; break;
                case 0x09: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE; break;
                case 0x20: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE; break;
                }
            }
        }
    } else if (nLine == _ptEndColRow.y) {
        for (int i = 0; i < chNumber; i++) {
            if (nCloumn + i < _ptEndColRow.x) {
                fontItemInfo[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSelectionFront);
                fontItemInfo[i].flags |= ZWSYNTAX_ATTI_SELECT;
                if (fontItemInfo[i].width == 0)
                    continue;
                switch (fontItemInfo[i].uniCode) {
                case 0x0d:
                case 0x0a: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_ENTER; break;
                case 0x09: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_TABLE; break;
                case 0x20: fontItemInfo[i].flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_SAPCE; break;
                }
            }
        }
    }
}

void Selection::GetSelectInfoInColumnMode(DrawItemInfo *fontItemInfo, int chNumber, double lineStartDocX,
                                          double lineDocY, double lineHeight)
{
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
        return;
    }
    if (lineHeight > 0) {
        // Compare line indices so the (possibly truncated) integer selection y
        // maps to the drawn line regardless of a fractional line height.
        const int startLine = (int)(_ptStartColRow.y / lineHeight + 0.5);
        const int endLine   = (int)(_ptEndColRow.y / lineHeight + 0.5);
        const int line      = (int)(lineDocY / lineHeight + 0.5);
        if (line < startLine || line > endLine) {
            return;
        }
    }

    double docX = lineStartDocX;
    for (int i = 0; i < chNumber; i++) {
        const double chWidth = fontItemInfo[i].width;
        if (docX + chWidth > _ptStartColRow.x && docX < _ptEndColRow.x) {
            MarkSelectDrawItem(fontItemInfo[i]);
        }
        docX += chWidth;
    }
}

bool Selection::DeleteSelectedText(editor_model::AbstractObject *modifyContext, DWORD dwFlags)
{
    if (!HasSelectRegion()) {
        return false;
    }

    EditorModel* editorModel = _editView->_editModel;
    //auto editConfig = _editView->GetConfig();
    if (_editView->_viewAttri.GetStatus(EditorAppAttri_CutText))
    {
      if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD))
      {
        DeleteColumnSelectRegion(modifyContext, dwFlags);
        /*std::unique_ptr<editor_model::AbstractObject> modifyGroup;

        if (nullptr == modifyContext)
        {
           modifyGroup.reset(_editView->_pModel->CreateModifyGroup());
           modifyContext = modifyGroup.get();
        }

        BOOL bStartNewRec = TRUE;
        HDC hDC = *ZwBaseGetGlobalData()->GetMemDC(*_editView);
        int base_char_width = 0;
        int tab_width = pModel->GetLineTrait()->_tab_len;
        int strLen = 0;
        editor_model::TextLineTrait *pLineTrait = pModel->GetLineTrait();

        editor_model::LineIterator line_iter;
        editor_model::LogicLine text_line(pModel);
        int yPos = _ptStartColRow.y;
        EditorFontFace *font = _editView->GetDefautFont();
        SIZE szCh = font->_charSize;

        text_line.GotoLogicLine(yPos/szCh.cy);
        do
        {
          line_iter.attach(&text_line);

          base_char_width = 0;
          EditorDrawItemInfo drawItemInfo;
          do
          {
            if (base_char_width >= _ptStartColRow.x) break;
            _editView->GetDrawItemInfo(editConfig, hDC, line_iter._value, base_char_width, drawItemInfo);
            base_char_width += drawItemInfo.width;
          }while(line_iter.step_next());

          if (!line_iter.is_go_end())
          {
            editor_model::TextModifyPara paras;
            paras.modifyType    = editor_model::TextModifyType_DeleteRegion;
            paras.ptStartRowCol.x = line_iter._chPos;
            paras.ptStartRowCol.y = text_line.GetLineNumber();

            strLen = 0;
            if (!line_iter.IsEnter())
            {
              do
              {
                _editView->GetDrawItemInfo(editConfig, hDC, line_iter._value, base_char_width, drawItemInfo);
                if (base_char_width + drawItemInfo.width > _ptEndColRow.x) break;
                strLen += line_iter._ch_len;
                base_char_width += drawItemInfo.width;

              }while(line_iter.next_ignore_enter());
            }

            if (strLen > 0)
            {
              paras.ptEndRowCol.x = line_iter._chPos;
              paras.ptEndRowCol.y = paras.ptStartRowCol.y;

              if (bStartNewRec)
              {
                POINT ptTmp = _editView->_caret._ptLineCol;
                bStartNewRec = FALSE;
              }
              _editView->_pModel->ModifyText(paras, modifyContext);
            }
          }

          yPos += szCh.cy;
          if (yPos > _ptEndColRow.y) break;
        } while (text_line.GoNextLogicLine());*/
      }
      else
      {
        editor_model::TextModifyPara paras;
        paras.modifyType    = editor_model::TextModifyType_DeleteRegion;
        paras.ptStartRowCol = _ptStartColRow;
        paras.ptEndRowCol = _ptEndColRow;
        paras.flags         = dwFlags;
        editorModel->ModifyText(paras, modifyContext);
      }

    CancelSelRegion();
    return true;
    }

    return false;
}

bool Selection::SurroundSelectRegion(const std::string& left, const std::string& right)
{
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        return false;
    }

    editor_model::TextModel* model = _editView->GetEditorModel();
    if (nullptr == model) {
        return false;
    }

    ZwPoint start(0, 0), end(0, 0);
    const bool hasRegion = HasSelectRegion() && GetSelectRegion(start, end) &&
                           !(start.x == end.x && start.y == end.y);

    // Caret only: insert the pair and leave the caret between the markers.
    if (!hasRegion) {
        const ZwPoint caret = _editView->GetCaret()._ptLineCol;

        editor_model::TextModifyPara insPara;
        insPara.modifyType    = editor_model::TextModifyType_Insert;
        insPara.ptStartRowCol = caret;
        insPara.text          = left + right;
        model->ModifyText(insPara);

        ZwPoint mid = caret;
        mid.x += (int)left.size();   // markers are ASCII, so bytes == columns
        model->SetCaretPos(mid, true);
        return true;
    }

    // GetSelectRegion does not order the points (a drag may report either way).
    if (end.y < start.y || (end.y == start.y && end.x < start.x)) {
        ZwPoint tmp = start;
        start = end;
        end   = tmp;
    }

    // Read via the ordered points so the text matches start/end above (the
    // selection's own points may be in drag order).
    PrettyBuffer selBuf;
    if (!model->GetRegionText(start, end, false, false, selBuf)) {
        return false;
    }
    const std::string sel((char*)selBuf.CharData(), selBuf.Size());

    // Toggle: strip the markers when they are already there, either inside the
    // selection (the user selected "**text**") or immediately around it.
    ZwPoint     delStart = start;
    ZwPoint     delEnd   = end;
    ZwPoint     insAt    = start;
    std::string inner;
    bool        wrap = true;

    if (sel.size() >= left.size() + right.size() &&
        sel.compare(0, left.size(), left) == 0 &&
        sel.compare(sel.size() - right.size(), right.size(), right) == 0) {
        wrap  = false;
        inner = sel.substr(left.size(), sel.size() - left.size() - right.size());
    } else {
        PrettyBuffer docBuf;
        model->GetTextBuffer(docBuf);
        const std::string doc((char*)docBuf.CharData(), docBuf.Size());
        const int a = model->GetByteOffset(start);
        const int b = model->GetByteOffset(end);
        // start.x >= left.size() also keeps the opening marker on the same
        // line as the selection start (byte test alone could match the end of
        // the previous line).
        const bool wrappedAround =
            start.x >= (int)left.size() && a >= (int)left.size() && b >= 0 &&
            (size_t)b + right.size() <= doc.size() &&
            doc.compare(a - (int)left.size(), left.size(), left) == 0 &&
            doc.compare(b, right.size(), right) == 0;

        if (wrappedAround) {
            // The markers sit on the same line as the selection edges, so a
            // simple column shift reaches them.
            delStart.x = start.x - (int)left.size();
            delEnd.x   = end.x + (int)right.size();
            insAt      = delStart;
            wrap       = false;
        }
        inner = sel;
    }

    // A mapped selection can end at the START of the next line, and then the
    // region's text carries the previous line's terminator (GetTextInRegion
    // includes the line's enter on its multi-line path). Move any trailing
    // terminators AFTER the markup: otherwise the closing marker lands on the
    // next line and the paragraph breaks there.
    std::string tail;
    while (!inner.empty() && (inner.back() == '\n' || inner.back() == '\r')) {
        tail.insert(0, 1, inner.back());
        inner.pop_back();
    }

    const std::string text = wrap ? (left + inner + right + tail) : (inner + tail);

    // ONE modify group: delete the region, then insert the text and let the
    // model select exactly what it inserted (LINE_OPERATE_END_SELECT), so no
    // line/col bookkeeping is needed afterwards.
    std::unique_ptr<editor_model::AbstractObject> group(model->CreateModifyGroup());

    editor_model::TextModifyPara delPara;
    delPara.modifyType    = editor_model::TextModifyType_DeleteRegion;
    delPara.ptStartRowCol = delStart;
    delPara.ptEndRowCol   = delEnd;
    model->ModifyText(delPara, group.get());

    editor_model::TextModifyPara insPara;
    insPara.modifyType    = editor_model::TextModifyType_Insert;
    insPara.ptStartRowCol = insAt;
    insPara.text          = text;
    insPara.flags         = LINE_OPERATE_CARET_AFTER_END | LINE_OPERATE_END_SELECT;
    model->ModifyText(insPara, group.get());
    return true;   // group destructs here -> commits (one undo step)
}

void Selection::SetSingleLineSelecteRegion(POINT &p1, int len, BOOL setCaret, BOOL makeVisable)
{
    CancelSelRegion();
   
    LOG(INFO) << "len: " << len 
        << "setCaret: " << setCaret
        << "makeVisable: " << makeVisable << "\r\n";
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION | ZWSELECT_SATAUS_SINGLE_SEL);
        _ptEndColRow = _ptStartColRow = p1;
        _ptEndColRow.x += len;
        _editView->InvalidTextRegion(ZwRect(_ptStartColRow, _ptEndColRow), FALSE);
        if (setCaret) {
            ZwPoint ptLineCol(p1.x + len, p1.y);
            UpdateCaretInfo updateCaretInfo;
            _editView->GetCaret().SetCaretLineCol(ptLineCol, updateCaretInfo);
        }
        if (makeVisable) {
            point docPos;
            _editView->LineColToDoc(p1, docPos);
            _editView->MakeVisable(docPos, false);

            p1.x += len;
            _editView->LineColToDoc(p1, docPos);
            _editView->MakeVisable(docPos, false);
        }
    }
    NotifySelectionChanged();
}

LRESULT Selection::OnTimer(WPARAM wParam, LPARAM lParam)
{
    // if (_selSatus.GetStatus(ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT))
    //{
    //  int distance_rect_x = 0;
    //  int distance_rect_y = 0;
    //  _mouse_move_speed_counter++;
    //  POINT pt;
    //  pt.x = (short)LOWORD(_lastlParam);
    //  pt.y = (short)HIWORD(_lastlParam);

    //  do
    //  {
    //    distance_rect_x =  _editView->GetFixLeftWidth() - pt.x;
    //    if (distance_rect_x > 0 &&  distance_rect_x <= 12) break;

    //    distance_rect_x =  pt.x - _editView->_rcClient.right;
    //    if (distance_rect_x > 0 &&  distance_rect_x <= 10) break;

    //    distance_rect_y =   pt.y - _editView->_rcClient.bottom;
    //    if (distance_rect_y <= 0)
    //    {
    //      distance_rect_y =  _editView->_rcClient.top - pt.y;
    //      if (distance_rect_y <= 0) distance_rect_y = 0;
    //    }

    //    //printf("distance_rect_x:%d,distance_rect_y:%d\n",distance_rect_x,distance_rect_y);
    //    if (distance_rect_y <= 16 ) break;
    //    if (distance_rect_y < 30)
    //    {
    //      if (_mouse_move_speed_counter%12 == 0)
    //      {
    //        SendMessage(*_editView,WM_MOUSEMOVE, _lastwParam,_lastlParam);
    //      }
    //    }
    //    else  if (distance_rect_y < 60)
    //    {
    //      if (_mouse_move_speed_counter%8 == 0)
    //      {
    //        SendMessage(*_editView,WM_MOUSEMOVE, _lastwParam,_lastlParam);
    //      }
    //    }
    //    else  if (distance_rect_y < 80 ==0)
    //    {
    //      if (_mouse_move_speed_counter%5 == 0)
    //      {
    //        SendMessage(*_editView,WM_MOUSEMOVE, _lastwParam,_lastlParam);
    //      }
    //    }
    //    else
    //    {
    //      SendMessage(*_editView,WM_MOUSEMOVE, _lastwParam,_lastlParam);
    //    }
    //  } while (0);
    //}
    return 0;
}

bool Selection::HandleKey(context const& ctx, key_info k)
{
    if (key_action::press != k.action)
    {
        return false;
    }
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_DRAG))
    {
        if (k.modifiers & mod_control)
        {
            set_cursor(cursor_type::drag_copy);
        }
        else
        {
            set_cursor(cursor_type::drag_move);
        }
    }
    switch (k.key) {
    case key_code::up:
    case key_code::down:
    case key_code::left:
    case key_code::right:
        if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            CancelSelRegion();
            break;
        }
        if (_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
            if (k.modifiers & mod_shift) {
                 POINT tmp = _editView->GetCaret()._ptLineCol;
                 if (tmp.x != _ptLastLBDown.x || tmp.y != _ptLastLBDown.y)
                 {
                   _setSelRegion(_ptLBDown,tmp);
                   _ptLastLBDown = tmp;
                 }
            } else {
                CancelSelRegion();
            }
        }
        break;
    default:
       
        break;
    }

    if (k.modifiers & mod_shift)
    {
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
            _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION);
             _ptStartColRow = _editView->GetCaret()._ptLineCol;
            _ptEndColRow = _ptStartColRow;
            _ptLastLBDown = _ptLBDown = _ptStartColRow;
        }
    }
    NotifySelectionChanged();
    return false;
}

BOOL Selection::HasSelectRegion()
{
    return _selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION) && !IsPointEqual(_ptEndColRow, _ptStartColRow);
}

int Selection::GetSingleLineSelLength()
{
   if (!IsSingleLineSel())
   {
       return 0;
   }

   return _ptEndColRow.x - _ptStartColRow.x;
}

bool Selection::IsSingleLineSel()
{
    return HasSelectRegion() && _ptEndColRow.y == _ptStartColRow.y;
}

bool Selection::IsInSelectRegion(int line)
{
  return HasSelectRegion() && line <=_ptEndColRow.y  && line >= _ptStartColRow.y;
}

bool Selection::GetSelectRegion(ZwPoint &startPos, ZwPoint &endPos)
{
    if (HasSelectRegion()) {
        startPos = _ptStartColRow;
        endPos   = _ptEndColRow;
        return true;
    }

    return false;
}

void Selection::SetSelRegion(POINT p1, POINT p2, bool notify)
{
    // Suppress the clear's notification too: it would otherwise re-enter the
    // selection-changed callback even when {notify} is false.
    CancelSelRegion(notify);

    if (p1.y < 0)
        p1.y = 0;
    if (p2.y < 0)
        p2.y = 0;

    if (!IsPointEqual(p1, p2)) {
        _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION);
        _ptStartColRow = p1;
        _ptEndColRow   = p2;

        UpdateCaretInfo updateCaretInfo;
        _editView->GetCaret().SetCaretLineCol(p2, updateCaretInfo);

        ReDrawSelRegion();
    }
    if (notify) {
        NotifySelectionChanged();
    }
}

BOOL Selection::SelectAll(BOOL bRedraw)
{
    _selSatus.UnSetStatus(ZWSELECT_SATAUS_COLUMN_MOD);
    _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION);

    _ptStartColRow.x = _ptStartColRow.y = 0;
    _ptEndColRow.y                      = _editView->_editModel->GetLines() - 1;

    editor_model::TextLine bufferLine(_editView->_editModel);
    bufferLine.GotoLine(_ptEndColRow.y, false);
    _ptEndColRow.x = bufferLine.GetCharCount();

    if (bRedraw) {
        _editView->InvalidFull(FALSE);
    }

    NotifySelectionChanged();
    return TRUE;
}

void Selection::CancelSelRegion(bool notify)
{
    _dwLButtondownMouseinTime = 0;
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
        if (_selSatus.GetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE)) {
            _editView->InvalidFull(FALSE);
            _selSatus.UnSetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE);
        } else {
            ReDrawSelRegion();
        }
        LOG(INFO) << __FUNCTION__;
        _selSatus.UnSetStatus(
            ZWSELECT_SATAUS_HASSELREGION | ZWSELECT_SATAUS_SINGLE_SEL | ZWSELECT_SATAUS_COLUMN_MOD);
        _editView->_editModel->GetHighLight().HeightlightSelectText(NULL, 0);
    }
    if (notify) {
        NotifySelectionChanged();
    }
}

void Selection::OffsetSelectRegion(int lineDelta, bool notify)
{
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
        return;
    }

    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        // Column mode stores document pixels, so shift the y bounds by whole lines.
        const int dy = (int)(lineDelta * _editView->_editModel->GetLineHeight());
        _ptStartColRow.y += dy;
        _ptEndColRow.y += dy;
    } else {
        _ptStartColRow.y += lineDelta;
        _ptEndColRow.y += lineDelta;
    }

    if (_ptStartColRow.y < 0 && _ptEndColRow.y < 0) {
        CancelSelRegion(notify);
        return;
    }
    if (_ptStartColRow.y < 0) {
        _ptStartColRow.y = 0;
    }
    if (_ptEndColRow.y < 0) {
        _ptEndColRow.y = 0;
    }

    ReDrawSelRegion();
    if (notify) {
        NotifySelectionChanged();
    }
}

void Selection::ReDrawSelRegion()
{
    if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        _editView->InvalidTextRegion(ZwRect(_ptStartColRow, _ptEndColRow), FALSE);
    } else {
        InvalidateColumnSelRegion(_ptStartColRow, _ptEndColRow);
    }
}

void Selection::_setSelRegion(POINT p1, POINT p2, BOOL bRedraw)
{
    // printf("--------------------------\n");
    // printf("%d %d %d %d\n",p1.x,p1.y,p2.x,p2.y);

    POINT ptDrawStart, ptDrawEnd;
    BOOL bSelChange = FALSE;

    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
        // Snap the y bounds down to the line the pointer is actually inside (not
        // the nearest line): rounding would flip to the next row as soon as the
        // pointer passes the middle of the current one, which feels floaty.
        const double lineHeight = _editView->_editModel->GetLineHeight();
        auto snapLineY = [lineHeight](int y) {
            return lineHeight > 0 ? (int)((int)(y / lineHeight) * lineHeight) : y;
        };
        POINT newStart = {p1.x < p2.x ? p1.x : p2.x, snapLineY(p1.y < p2.y ? p1.y : p2.y)};
        POINT newEnd   = {p1.x > p2.x ? p1.x : p2.x, snapLineY(p1.y > p2.y ? p1.y : p2.y)};
        const bool hadRegion = _selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION) != 0;
        if (!hadRegion || !IsPointEqual(_ptStartColRow, newStart)
            || !IsPointEqual(_ptEndColRow, newEnd)) {
            if (bRedraw && hadRegion) {
                InvalidateColumnSelRegion(_ptStartColRow, _ptEndColRow);
            }
            _ptStartColRow = newStart;
            _ptEndColRow   = newEnd;
            _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION);
            _selSatus.SetStatus(ZWSELECT_SATAUS_SINGLE_SEL, newStart.y == newEnd.y);
            if (bRedraw) {
                InvalidateColumnSelRegion(newStart, newEnd);
            }
            NotifySelectionChanged();
        }
        return;
    }

    if (_selSatus.GetStatus(ZWSELECT_SATAUS_HASSELREGION)) {
        if (IsPointEqual(p1, _ptStartColRow)) {
            if (!IsPointEqual(p2, _ptEndColRow)) {
                if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
                    ptDrawStart = _ptEndColRow;
                    ptDrawEnd   = p2;
                } else {
                    ptDrawStart = _ptStartColRow;
                    ptDrawEnd   = _ptLastLBDown;
                    if (p2.y > _ptLastLBDown.y)
                        ptDrawEnd = p2;
                }

                _ptEndColRow = p2;
                bSelChange   = TRUE;
            }
        } else {
            if (!IsPointEqual(p2, _ptStartColRow)) {
                if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
                    ptDrawStart = _ptStartColRow;
                    ptDrawEnd   = p2;
                } else {
                    ptDrawStart = _ptLastLBDown;
                    if (p2.y < _ptLastLBDown.y)
                        ptDrawStart = p2;
                    ptDrawEnd = _ptEndColRow;
                }

                _ptStartColRow = p2;
                bSelChange     = TRUE;
            }
        }

        OrderPiontSmallToBig(_ptStartColRow, _ptEndColRow);
        OrderPiontSmallToBig(ptDrawStart, ptDrawEnd);
    } else {
        OrderPiontSmallToBig(p1, p2);
        ptDrawStart = _ptStartColRow = p1;
        ptDrawEnd = _ptEndColRow = p2;
        bSelChange               = TRUE;
        _selSatus.SetStatus(ZWSELECT_SATAUS_HASSELREGION);
    }

    if (bSelChange)
        _selSatus.SetStatus(ZWSELECT_SATAUS_SINGLE_SEL, _ptStartColRow.y == _ptEndColRow.y);
    if (bRedraw && bSelChange /*&& !IsPointEqual(ptDrawStart,ptDrawEnd)*/) {
        if (!_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD)) {
            _editView->InvalidTextRegion(ZwRect(ptDrawStart, ptDrawEnd), FALSE);
        } else {
            // printf("p2p2 %d %d\n",p2.y,p2.x);

            /* ZwRect rc(_ptStartColRow, _ptEndColRow);
             ZwRect rcScreen;
             _editView->DocToScreenRegion(rc, FALSE, rcScreen);
             _editView->InvalidRegion(rcScreen);*/
        }
    }
    // printf("Start %d %d\n",_ptSelStartPhysicColRow.x,_ptSelStartPhysicColRow.y);
    // printf("End %d %d\n",_ptSelEndPhysicColRow.x,_ptSelEndPhysicColRow.y);
    if (bSelChange) NotifySelectionChanged();
}

void Selection::InvalidateColumnSelRegion(POINT start, POINT end)
{
    if (start.x == end.x && start.y == end.y) {
        return;
    }
    rect rc(start.x, start.y, end.x, end.y);
    _editView->InvalidDocRegion(rc, false);
}

void Selection::DeleteColumnSelectRegion(editor_model::AbstractObject *modifyContext, DWORD dwFlags)
{
    EditorModel *editorModel = _editView->_editModel;
    const double lineHeight  = editorModel->GetLineHeight();
    if (lineHeight <= 0 || editorModel->GetLines() <= 0) {
        return;
    }

    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
    if (nullptr == modifyContext) {
        modifyGroup.reset(editorModel->CreateModifyGroup());
        modifyContext = modifyGroup.get();
    }

    int firstLine = (int)(_ptStartColRow.y / lineHeight + 0.5);
    int lastLine  = (int)(_ptEndColRow.y / lineHeight + 0.5);
    if (firstLine < 0) {
        firstLine = 0;
    }
    if (lastLine >= editorModel->GetLines()) {
        lastLine = editorModel->GetLines() - 1;
    }

    ZwPoint blockStart;
    point   blockStartDoc;
    bool    hasBlockStart = false;

    // Delete bottom to top so the line indices of the remaining lines stay valid.
    for (int line = lastLine; line >= firstLine; --line) {
        const double lineDocY = line * lineHeight;
        ZwPoint startLineCol, endLineCol;
        point outDocPos;
        point startDocPos = {(double)_ptStartColRow.x, lineDocY};
        if (!_editView->DocToLineCol(startDocPos, startLineCol, outDocPos)) {
            continue;
        }
        if (line == firstLine) {
            blockStart    = startLineCol;
            blockStartDoc = outDocPos;
            hasBlockStart = true;
        }
        point endDocPos = {(double)_ptEndColRow.x, lineDocY};
        if (!_editView->DocToLineCol(endDocPos, endLineCol, outDocPos)) {
            continue;
        }
        if (startLineCol.x >= endLineCol.x) {
            continue;
        }

        editor_model::TextModifyPara paras;
        paras.modifyType    = editor_model::TextModifyType_DeleteRegion;
        paras.ptStartRowCol = startLineCol;
        paras.ptEndRowCol   = endLineCol;
        paras.flags         = dwFlags;
        editorModel->ModifyText(paras, modifyContext);
    }

    if (hasBlockStart) {
        UpdateCaretInfo updateCaretInfo;
        _editView->GetCaret().SetCaret(blockStart, blockStartDoc, updateCaretInfo);
    }
}

void Selection::InitSingelLineSearch()
{
    EditorModel *pModel = _editView->_editModel;
    if (_selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD))
        return;
    BOOL isSelTrace = _selSatus.GetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE);
    _selSatus.UnSetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE);
    if (_selSatus.GetMutiStatusAnd(ZWSELECT_SATAUS_HASSELREGION | ZWSELECT_SATAUS_SINGLE_SEL)) {
        if (_ptStartColRow.x != _ptEndColRow.x) {

            editor_model::LogicLine line(pModel);
            line.GotoLine(_ptStartColRow.y, false);
            editor_model::LineIterator line_iter;
            line_iter.attach(&line);

            unsigned char *p = line.Buffer();

            int strPos1, strPos2;

            line_iter.GotoChPos(_ptStartColRow.x);

            strPos1 = (int)line_iter.StrPos();
            line_iter.GotoChPos(_ptEndColRow.x);
            strPos2 = (int)line_iter.StrPos();

            BOOL bSellineSelTrace = TRUE;
            unsigned char startCh = *(p + strPos1);
            if ((strPos2 - strPos1 > 1) && (startCh == 0x20 || startCh == 0x09)) {
                bSellineSelTrace = FALSE;
                pModel->GetHighLight().HeightlightSelectText(NULL, 0);
                for (int i = strPos1 + 1; i < strPos2; i++) {
                    if (*(p + i) != startCh) {
                        bSellineSelTrace = TRUE;
                        break;
                    }
                }
            }

            if (bSellineSelTrace) {
                pModel->GetHighLight().HeightlightSelectText(p + strPos1, strPos2 - strPos1);
                _selSatus.SetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE, bSellineSelTrace);
            }
        }
    }
    if (isSelTrace && !_selSatus.GetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE)) {
        pModel->GetHighLight().HeightlightSelectText(NULL, 0);
    }

    if (isSelTrace || isSelTrace != _selSatus.GetStatus(ZWSELECT_SATAUS_SINGLE_SEL_TRACE)) {
        _editView->InvalidFull(FALSE);
    }
}

void Selection::SwitchColumnMode()
{
    CancelSelRegion();
    _selSatus.SwitchStatus(ZWSELECT_SATAUS_COLUMN_MOD);
}

bool Selection::GetSelectText(PrettyBuffer &buffer)
{
    if (!HasSelectRegion()) {
        return false;
    }
    return _editView->_editModel->GetRegionText(_ptStartColRow, _ptEndColRow, IsColummnMode(), false,
        buffer);
}
} // namespace editor_app