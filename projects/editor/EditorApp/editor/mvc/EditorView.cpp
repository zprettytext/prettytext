#include "stdafx.h"
#include "EditorView.h"
#include "EditorModel.h"
#include "global/CmdHandler.h"
#include "elements/lib/host/windows/D2DCanvas.h"
#include "editor/app/notebook/NotebookApp.h"
#include "editor/app/search/ViewSearchApp.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"

namespace editor_app
{
EditorView::EditorView(EditorApp *editorApp, EditorModel *editModel)
    : _editorApp(editorApp), _editModel(editModel), _lineHandler(editModel, this), _caret(this),
      _lineMarker(this), _selection(this)
{

    set_on_scroll([this](point pt, bool h, bool v) { on_scroll(pt,h,v); });
    _viewAttri.SetStatus(EditorAppAttri_Default);
}

void EditorView::SetTheme(const std::string &theme)
{
    (void)theme;
    _theme = &pretty_theme::ThemeManager::Instance().GetStyle(_editorApp->GetName());
}

// void ElementEditorView::LoadFont(const editor_model::Font &fontInfo, EditConfig &kEditConfig)
//{
//  kEditConfig._fontFace =
//    EditorFontMgr::SingleInstance().AddFontFace(ZW_UTF2W(fontInfo.name), fontInfo._size,
//    (EditorFontStyle)fontInfo._style);
//  kEditConfig._icoFontFace = EditorFontMgr::SingleInstance().GetIcoFontFace(fontInfo._size);
//
// /* HDC hDC = GetDC(NULL);
//
//  ::SelectObject(hDC, kEditConfig._fontFace->_hFont);
//  EditorDrawItemInfo icoItemInfo[3];
//  EditorDrawItemInfo normalItemInfo[3];
//  kEditConfig._icoFontFace->GetDrawItemInfo(*ZwBaseGetGlobalData()->GetMemDC(_window), 3, icoItemInfo[0]);
//
//  ::SelectObject(hDC, kEditConfig._icoFontFace->_hFont);
//  kEditConfig._fontFace->GetDrawItemInfo(hDC, 0x20, normalItemInfo[0]);
//  kEditConfig._fontFace->GetDrawItemInfo(hDC, 0x0d, normalItemInfo[1]);
//  kEditConfig._fontFace->GetDrawItemInfo(hDC, 0x09, normalItemInfo[2]);
//
//  kEditConfig._spaceOffset = (icoItemInfo[0].chWide - normalItemInfo[0].chWide) / 2;
//  kEditConfig._enterOffset = (icoItemInfo[0].chWide - normalItemInfo[1].chWide) / 2;
//  kEditConfig._tabOffset   = (icoItemInfo[0].chWide - normalItemInfo[2].chWide) / 2;
//
//  ReleaseDC(NULL, hDC);*/
//  //SetLineColSize(GetCharSize());
//}



// EditConfig *ElementEditorView::GetConfig()
//{
//  return &kEditConfig;
//}

EditorView::~EditorView()
{
    // _editorApp is null once the app is gone (it clears the back pointer in
    // ~EditorApp); otherwise make sure it stops pointing at this dying view.
    if (_editorApp)
    {
        _editorApp->ClearEditView(this);
    }

    auto app = dynamic_cast<editor_app::ViewSearchApp *>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
    app->HideSearchPlane(GetId());
}

int EditorView::QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState)
{
    /*ZwPoint point;
    GetCursorPos(&point);
    ::ScreenToClient(_window, &point);

    ZwUpdateCaretInfo updateCaretInfo;
    _caret.SetCaretScreenPos(point, updateCaretInfo);*/

    return S_OK;
}

// bool ElementEditorView::Create(HWND hParentWnd,const PrettyTextAppInitParas& paras)
//{
//  bool bRet = false;
//
//  /*CreateWin(TEXTVIEW_CLASS, hParentWnd, CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS,
//    WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, (HINSTANCE)GetModuleHandle(0), nullptr);
//
//  ZwAppViewAdmin::SingleInstance().AddAppView(this);
//
//  ZWASSERT(_window != NULL);
//
//  SetLineColSize(GetCharSize());
//
//  if (nullptr != _yScollbar)
//  {
//    _yScollbar->SetAlwayShow(true);
//  }
//  if (_viewAttri.GetStatus(ZwEditorView_Attri_ARROWCURSUR)) {
//    _dwCursor = IDC_ARROW;
//  }
//
//  _dropTarget = std::make_unique<ZwDropTarget>(_window);*/
//  //LoadSetting();
//  bRet = true;
//  return bRet;
//}

void EditorView::InvalidScreenRegion(const rect &rcScreen)
{
    _editorApp->GetView()->refresh(rcScreen);
}

void EditorView::InvalidFull(BOOL includeLeftFix)
{
    if (includeLeftFix) {
        InvalidScreenRegion(get_region());
    } else {
        rect rc(get_region());
        rc.left += GetFixLeftWidth();
        InvalidScreenRegion(rc);
    }
}

void EditorView::InvalidDocRegion(const rect &docRegion, bool includeLeftFix)
{
    rect rcScreen;
    DocToScreenRegion(docRegion, includeLeftFix, rcScreen);
    InvalidScreenRegion(rcScreen);
}

void EditorView::InvalidTextRegion(const ZwRect &rcTextRegion, bool includeLeftFix)
{
    rect rcScreen;
    TextToScreenRegion(rcTextRegion, includeLeftFix, rcScreen);
    rcScreen.right = _region.right;
    rcScreen.bottom += 0.5;
    _editorApp->GetView()->refresh(rcScreen);
}

void EditorView::InvalidTextRegionAfterLineCol(const ZwPoint &startLineCol, BOOL includeLeftFix)
{
    point ptDoc;
    LineColToDoc(startLineCol, ptDoc);

    point ptScreen;
    DocToScreenPos(ptDoc, ptScreen);

    ptScreen.x = 0;
    if (includeLeftFix) {
        ptScreen.x -= GetFixLeftWidth();
    }
    rect rc(_region);
    rc.top  = ptScreen.y;
    rc.left = ptScreen.x;

    InvalidScreenRegion(rc);
}

float EditorView::GetScrollBarWidth()
{
    return scrollbar_width();
}

void EditorView::GetBaseViewContextMenu(basic_menu*menu, const LinePointInfo &linePointInfo)
{
    CmdHandler &ec = AppImpl::Singleton().GetCmdHandler();
    ec.AddCommandMenu(menu, ZWEDITCMD_COPY, NULL, _selection.HasSelectRegion(),icons::copy);
    ec.AddCommandMenu(menu, ZWEDITCMD_CUT, NULL,
        _selection.HasSelectRegion() && _viewAttri.GetStatus(EditorAppAttri_CutText), icons::cut);

    menu->add_spacer();
    bool paste = false;
    bool html  = false;
    if (_viewAttri.GetStatus(EditorAppAttri_Paste)) {
        if ((IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT))) {
            paste = true;
        }
        else {
            ZwClipBoard clipBoard(AppImpl::Singleton().GetMainWin());
            if (clipBoard.HasClipDataHtmlFormat()) {
                html = true;
            }
        }
    }

    ec.AddCommandMenu(menu, ZWEDITCMD_PASTE, NULL, paste, icons::paste);
    
    if (_editModel->GetStatus().GetStatus(ZwModel_Attri_InAltBuffer)) {
        ec.AddCommandMenu(menu, ZWEDITCMD_VIM_PASTE, NULL, paste);
    }
   
    ec.AddCommandMenu(menu, ZWEDITCMDEX_PASTEHTML, NULL, html);


    bool hightlight   = false;
    bool unhightlight = _editModel->GetHighLight().GetCaretTextInHeightlight(linePointInfo.lineCol);
    if (!unhightlight) {
        if (_selection.IsSingleLineSel()) {
            hightlight = true;
        }
    }

    if (hightlight) {
        ec.AddCommandMenu(menu, ZWEDITCMD_HEIGHTLIGHT, NULL, true, icons::highlight);
    }
    if (unhightlight) {
        ec.AddCommandMenu(menu, ZWEDITCMD_UNHEIGHTLIGHT, NULL, true, icons::highlight);
    }

    menu->add_spacer();


    ec.AddCommandMenu(menu, ZWEDITCMD_SEARCH, NULL, _selection.IsSingleLineSel() 
        && !_viewAttri.GetStatus(EditorAppAttri_ShowInBottom)
        && (EditorAppType_Cmd == GetEditorApp()->GetAppType() || IsTextEditorApp(GetEditorApp()->GetAppType()))
      , icons::magnifying_glass);

    bool searched = false;
    auto app      = dynamic_cast<editor_app::ViewSearchApp *>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
    if (nullptr != app) {
        searched = app->IsAppSearched(GetEditorApp()->GetId());
    }

    ec.AddCommandMenu(menu, ZWEDITCMD_CANCEL_SEARCH_DISPLAY, NULL, searched);
    menu->add_spacer();

    if (EditorAppType_Cmd != GetEditorApp()->GetAppType())
    {
        if (!_selection._selSatus.GetStatus(ZWSELECT_SATAUS_SEL_START)) {
            ec.AddCommandMenu(menu, ZWEDITCMD_SELECT_START, NULL, true);
        }
        else {
            ec.AddCommandMenu(menu, ZWEDITCMD_SELECT_END, NULL, true);
        }
    }
    
    ec.AddCommandMenu(menu, ZWEDITCMD_SELECTALL, NULL, true);

    // Word wrap is a display setting, not an edit: it stays available in read-only views,
    // which is how the Explorer's floating preview gets it. Console buffers keep their own
    // fixed layout.
    if (_editModel->GetStatus().GetStatus(ZwModel_Attri_AllowAutoWrapper) &&
        !_editModel->IsConsoleMode()) {

        if (!_editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
            ec.AddCommandMenu(menu, ZWEDITCMD_WRAPPERLINE, NULL, true);
        }
        else {
            ec.AddCommandMenu(menu, ZWEDITCMD_UNWRAPPERLINE, NULL, true);
        }
    }

    if (!_viewAttri.GetStatus(EditorAppAttri_ReadOnly)) {

        menu->add_spacer();
        if (!_viewAttri.GetStatus(EditorAppAttri_AutoReload)) {
            ec.AddCommandMenu(menu, ZWEDITCMD_ENABLE_AUTO_RELOAD, NULL, true);
        }
        else {
            ec.AddCommandMenu(menu, ZWEDITCMD_DISENABLE_AUTO_RELOAD, NULL, true);
        }
        ec.AddCommandMenu(menu, ZWEDITCMD_RELOAD_MODIFY, NULL, _editModel->IsDiskFileExternalModify());
        ec.AddCommandMenu(menu, ZWEDITCMD_FORMAT, NULL, _editModel->CanFormat(), icons::format);

        // Chinese conversion rewrites the buffer, so it belongs in the edit
        // section and only while the view is writable. It used to sit in the
        // global Tools menu, where it stayed enabled in read-only views.
        if (_viewAttri.GetStatus(EditorAppAttri_CutText)) {
            auto* convertItem = menu->add_simple_menu_item(
                9001, PR_STR(PR_STR_TOOL_CHINESE_CONVERT));
            if (nullptr != convertItem) {
                auto* convertMenu = new basic_menu(get_view(), 0, menu_position::bottom_right, false);
                convertMenu->parent_id(convertItem->GetId());
                convertMenu->menu_width(160.f);
                convertMenu->add_simple_menu_item(200, PR_STR(PR_STR_TOOL_TO_TRADITIONAL));
                convertMenu->add_simple_menu_item(201, PR_STR(PR_STR_TOOL_TO_SIMPLIFIED));
                convertItem->child_menu(convertMenu);

                auto* app = GetEditorApp();
                convertMenu->menu_item_click([app](const event_para& p) {
                    if (nullptr == app) {
                        return;
                    }
                    app->Invoke((int)p.lp == 200 ? EditorAppCmd_ConvertToTraditional
                                                : EditorAppCmd_ConvertToSimplified, {});
                });
            }
        }
    }
    if (_editModel->IsConsoleMode()) {
        auto* editorApp = GetEditorApp();
        ec.AddCommandMenu(menu, ZWEDITCMD_CLEAR_SCREEN, NULL,
            nullptr != editorApp);
        ec.AddCommandMenu(menu, ZWEDITCMD_CLEAR_SCREEN_SEND_CLS, NULL,
            nullptr != editorApp &&
            std::any_cast<bool>(editorApp->GetCmd(EditorAppGetCmd_CanSendClearCommand)));
    }

    // Markdown split-layout mode (only for apps that support it). Keeping it
    // in the source menu is what lets "source only" switch back.
    if (GetEditorApp() && GetEditorApp()->GetMarkdownViewMode() >= 0) {
        menu->add_spacer();
        auto* viewItem = menu->add_simple_menu_item(9000, PR_STR(PR_STR_MD_VIEW));
        if (viewItem) {
            const int cur = GetEditorApp()->GetMarkdownViewMode();
            auto* viewMenu = new basic_menu(get_view(), 0, menu_position::bottom_right, false);
            viewMenu->parent_id(viewItem->GetId());
            viewMenu->menu_width(160.f);

            auto* itSplit = viewMenu->add_simple_menu_item(
                100, PR_STR(PR_STR_MD_SPLIT));
            if (itSplit && cur == MarkdownSplit_Split) itSplit->checked(true);
            auto* itSource = viewMenu->add_simple_menu_item(
                101, PR_STR(PR_STR_MD_SOURCE_ONLY));
            if (itSource && cur == MarkdownSplit_SourceOnly) itSource->checked(true);
            auto* itPreview = viewMenu->add_simple_menu_item(
                102, PR_STR(PR_STR_MD_PREVIEW_ONLY));
            if (itPreview && cur == MarkdownSplit_PreviewOnly) itPreview->checked(true);

            viewItem->child_menu(viewMenu);
            auto* app = GetEditorApp();
            viewMenu->menu_item_click([app](const event_para& p) {
                if (app) app->SetMarkdownViewMode((int)p.lp - 100);
            });
        }
    }
}

int EditorView::GetLogicLine(float docPos)
{
    if (docPos < 0)
        docPos = 0;
    int logicLine = int(docPos / _editModel->GetLineHeight());

    if (logicLine >= _editModel->GetLogicLines())
        logicLine = _editModel->GetLogicLines() - 1;

    return logicLine;
}

void EditorView::GotoLine(int lineNumber)
{
    if (lineNumber <= 0)
    {
        lineNumber = 1;
    }
    else if (lineNumber >= _editModel->GetLines())
    {
        lineNumber = _editModel->GetLines();
    }
    MakeCollapseLineVisible(lineNumber - 1);
    UpdateCaretInfo updateCaretInfo;
    updateCaretInfo.visibleFlags = (CaretVisable_X | CaretVisable_Y | CaretVisable_X_MINEST_MOVE | CaretVisable_Y_MIDDLE);
    _caret.SetCaretLineCol(ZwPoint(0, lineNumber - 1), updateCaretInfo);
}

void EditorView::OnBecomeBackground(bool bBackground)
{
    if (!bBackground) {
        //_pModel->_editLanguage.RestoreTokenTree();
    }
}

// intptr_t ElementEditorView::Notify(EditorApp_Cmd cmd, const NotifyParas& notifyParas)
//{
//  switch (cmd)
//  {
//  case ExecuteCommand_SetSelectRegion:
//    _selection.SetSelRegion(notifyParas.point1, notifyParas.point2);
//    _caret.MakeVisable();
//    return 1;
//  default:
//    break;
//  }
//
//  return -1;
//}

// void ElementEditorView::SetCaretPos(const ZwPoint &ptLineCol,bool makeVisible)
//{
//  ZwUpdateCaretInfo updateCaretInfo;
//  if (!makeVisible)
//  {
//    updateCaretInfo.makeVisbale = 0;
//  }
//  _caret.SetCaretLineCol(ptLineCol, updateCaretInfo);
//}

// void ElementEditorView::SetSelectRegion(const ZwPoint &startLineCol, const ZwPoint &endLineCol, bool bColumnMode)
//{
//  _selection.SetSelRegion(startLineCol, endLineCol);
//}

void EditorView::FileStatusChanged(editor_model::FileStatus status)
{
    if (status & editor_model::FileStatus_LogicLines) {
        InvalidFull(TRUE);
    }

    if (status & editor_model::FileStatus_Lines) {
        _lineMarker.SetMaxLineNumber(_editModel->GetLines());
    }
    if (status & editor_model::FileStatus_Modify) {
        auto sink = GetEditorApp()->GetSink();
        if (sink) {
            sink->OnEditorAppNotify(EditorAppNotifySinkCmd_FileModifyStatusChanged, {});
        }
    }
    if (status & editor_model::FileStatus_SavedToFile) {
        auto sink = GetEditorApp()->GetSink();
        if (sink) {
            auto app = dynamic_cast<editor_app::NotebookApp*>(
                editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Notebook));
            if (nullptr != app) {
                app->OnFileSaved(_editModel->GetFilePath());
            }
        }
    }

    /*if (status & editor_model::FileStatus_Size) {
      _pModel->UpdateStatusBar(EDITOR_STATUS_FLAGS_SIZE);
    }

    if (status & editor_model::FileStatus_Modified)
    {
      _pModel->UpdateTabelNameStatus(TRUE);
    }
    else if (status & editor_model::FileStatus_NoModied)
    {
      _pModel->UpdateTabelNameStatus(FALSE);
    }*/
    // ZwEditorLanguageMgr::SingleInstance().OnEditViewModify(this);
}

// void ElementEditorView::SetModel(ZwEditorModel *pModel)
//{
//  if (pModel) {
//    //_pModel = pModel;
//    //_pModel->_editView.reset(this);
//    //_pModel->SetSink(this);
//  }
//}

void EditorView::Reset()
{
    /* _selection.CancelSelRegion();
     _viewAttri.UnSetStatus(ZwEditorView_Attri_AutoWrapper);*/
}

void EditorView::OnSwitchForeground(bool isForeground)
{
    if (isForeground) {
        _caret.UpdateStatusBar();
        // from_click, not from_code: view::set_focus refuses any request lower
        // than the last one, so claiming from_code here would permanently
        // out-rank every later click and stop other panes (the markdown
        // preview) from ever taking focus.
        _editorApp->GetView()->set_focus(this, element::focus_request::from_click);
    }
    // The caret is only painted while the window is active, so repaint its line:
    // otherwise it lingers when the window goes away and stays missing when the
    // window comes back until something else happens to redraw.
    _caret.InvalidCaretLineRect();

    _editModel->UpdateStatusBar();
}

void EditorView::OnLoadData(const EditorAppInitParas& initParas)
{
    _lineMarker.SetMaxLineNumber(_editModel->GetLines());

    ZwPoint caretPos;
    UpdateCaretInfo updateCaretInfo;
    if (initParas._flags & AppOpenFlags_SetCaretPos)
    {
        caretPos = initParas._caretPos;
        updateCaretInfo.makeVisbale = true;
    }
    _caret.SetCaretLineCol(caretPos, updateCaretInfo);

    if (initParas._flags & AppOpenFlags_SetScrollPos)
    {
        SetVScroll(initParas._scrollPos);
    }
    auto ctrol = _editorApp->GetView()->FindControl(ElementUIId_DocTabBar);
    if (ctrol)
    {
        event_out_para o;
        event_para ep(update_title, GetId());
        ctrol->notify(ep, o);
    }
    _lineHandler.UpdateHScrollOnVScrollChange();
    _editModel->UpdateStatusBar();

    //  DEBUG_OUTPUT_POS;
    //  if (initParas._flags & (FILE_OPEN_FLAGS_SEARCHFILE_OCCUR_POS | FILE_OPEN_FLAGS_SEARCHVIEW_OCCUR_POS)) {
    //     ZwViewSearch *viewSearch = nullptr;
    //    if (initParas._flags & FILE_OPEN_FLAGS_SEARCHFILE_OCCUR_POS) {
    //      viewSearch = &ZwEditorSearchServiceImpl::GetFileContentViewSearch();
    //    } else {
    //      viewSearch = &ZwEditorSearchServiceImpl::GetViewSearch();
    //    }
    //
    //    int gotoSearchOccur = initParas._gotoSearchOccur;
    //    /*base::App::GetInstance()->PostDelayTaskToUIThread([this,viewSearch, gotoSearchOccur](){
    //      viewSearch->SearchView(this, FALSE, NULL, 0);
    //      if (gotoSearchOccur >= 0) {
    //        ZwPoint pt;
    //        ZwEditorSearchServiceImpl::GetViewSearch().GetPosInfoByOccurIndex(this,
    //          gotoSearchOccur, pt);
    //        _selection.SetSingleLineSelecteRegion(pt, (int)viewSearch->GetSearchString().length(), TRUE);
    //      }
    //    },15);*/
    //  }
    //  //InvalidRegion(_rcClient);
}

int EditorView::ProcessDragDrop()
{
    //

    return 0;
}

void EditorView::ScheduleAutoWrapper()
{
    constexpr int kAutoWrapperDelayMs       = 150;
    constexpr int kAutoWrapperHiddenDelayMs = 1000;
    const int delay = is_visible() ? kAutoWrapperDelayMs : kAutoWrapperHiddenDelayMs;
    auto weakPtr = _editorApp->GetWeakPtr();
    _wrapperTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _wrapperTask, delay, [this, weakPtr]() {
            if (weakPtr.WasInvalidated()) {
                return;
            }
            if (!_editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
                return;
            }
            _lineHandler.WrapperAllLine();
            UpdateCaretInfo updateCaretInfo;
            updateCaretInfo.forceChange = TRUE;
            updateCaretInfo.makeVisbale = FALSE;
            _caret.UpdateCaretDocPos(updateCaretInfo);
        });
}

void EditorView::set_region(const rect &val)
{
    bool bChange = _region != val;
    element::set_region(val);
    if (bChange) {
        if (_editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
            ScheduleAutoWrapper();
        }
        InvokeParas notifyParas;
        _editorApp->Invoke(EditorAppCmd_OnRelayout, notifyParas);
        _lineHandler.UpdateHScrollOnVScrollChange();
    }
}

BOOL EditorView::DocToLineCol(const point &ptDoc, ZwPoint &ptLineCol, point &outDocPos)
{
    editor_model::LogicLine logicLine(_editModel);
    return logicLine.DocToLineCol(ptDoc, ptLineCol, outDocPos);
}

BOOL EditorView::LineColToDoc(const ZwPoint &ptLineCol, point &ptDoc)
{
    editor_model::LogicLine logicLine(_editModel);
    return logicLine.LineColToDoc(ptLineCol, ptDoc);
}

// void ElementEditorView::MakeCollapseLineVisable(const ZwPoint &ptLineCol)
//{
//  editor_model::TextLine line_info(_pModel);
//  if (!line_info.GotoLine(ptLineCol.y, false))
//    return;
//
//  int line = ptLineCol.y;
//  while (!line_info.IsVisiable()) {
//    line_info.DeleteCommonExLineItem(TEXT_LINE_EX_COLLAPSE);
//    line_info.PreLine();
//    line--;
//  }
//  UnCollapseLine(line);
//}

BOOL EditorView::LineColToLogicLineCol(const ZwPoint &ptLineCol, ZwPoint &logicLineCol)
{
    point ptDoc;
    if (LineColToDoc(ptLineCol, ptDoc)) {
        logicLineCol.y = std::round(ptDoc.y / _editModel->GetLineHeight());
        logicLineCol.x = std::round(ptDoc.x / _editModel->GetColumnWidth());
        return TRUE;
    }

    return FALSE;
}

BOOL EditorView::LogicLineColToLineCol(const ZwPoint &logicLineCol, ZwPoint &ptLineCol)
{
    point ptDoc = {logicLineCol.x * _editModel->ColumWidth(), logicLineCol.y * _editModel->GetLineHeight()};

    point outDocpos;
    if (DocToLineCol(ptDoc, ptLineCol, outDocpos)) {
        return TRUE;
    }

    return FALSE;
}

void EditorView::ScreenToDocPos(const point &ptScreen, point &ptDoc)
{
    ptDoc            = ptScreen;
    float lineHeight = _editModel->GetLineHeight();
    ptDoc.y          = lineHeight * ((ptDoc.y - _region.top) / lineHeight);
    ptDoc.y += GetVScrollPos();

    ptDoc.x -= _region.left;
    ptDoc.x -= GetFixLeftWidth();
    ptDoc.x += GetHScrollPos();
    if (ptDoc.x < 0)
        ptDoc.x = 0;
}

void EditorView::DocToScreenPos(const point &ptDoc, point &ptScreen)
{
    ptScreen.x = ptDoc.x + _region.left - GetHScrollPos() + GetFixLeftWidth();
    ptScreen.y = ptDoc.y + _region.top - GetVScrollPos();
}

BOOL EditorView::ScreenToDocLineCol(const point &ptScreen, point &ptDoc, ZwPoint &ptLineCol)
{
    point docPos;
    ScreenToDocPos(ptScreen, docPos);
    return DocToLineCol(docPos, ptLineCol, ptDoc);
}

int EditorView::GetVScrollLines() const
{
  if (_viewAttri.GetStatus(EditorAppAttri_NoExSpaceView)) {
    auto lh = _editModel->GetLineHeight();
    if (lh <= 0) {
      return 0;
    }
    return _editModel->GetLogicLines() - (int)(_region.height() / lh);
  }
  else
  {
    return  _editModel->GetLogicLines() - 1;
  }
}

double EditorView::GetVScrollRange() const
{
    return GetVScrollLines() * _editModel->GetLineHeight();
}

double EditorView::GetVScrollPos()
{
    return GetVScrollRange() * get_v_scroll_pos();
}

double EditorView::GetHScrollPos()
{
    return (GetDisplayDocWidth() - _region.width()) * get_h_scroll_pos();
}

void EditorView::DocToScreenRegion(const rect &docRegion, BOOL includeLeftFix, rect &screenRegion)
{
    screenRegion       = docRegion;
    screenRegion.left  = 0;
    screenRegion.right = _region.right;

    screenRegion = screenRegion.move(GetFixLeftWidth() /*- ptOffset.x * szChar.cx*/,
        _region.top - GetVScrollPos());
    screenRegion.bottom += _editModel->GetLineHeight(); // adjust for last line

    if (includeLeftFix) {
        screenRegion.left -= GetFixLeftWidth();
    }
}

void EditorView::TextToScreenRegion(const ZwRect &textRegion, BOOL includeLeftFix, rect &screenRegion)
{
    rect docRegion;
    _editModel->GetTextDocRegion(ZwPoint(textRegion.left, textRegion.top),
        ZwPoint(textRegion.right, textRegion.bottom), false, docRegion);

    DocToScreenRegion(docRegion, includeLeftFix, screenRegion);
}

int EditorView::CollapseLine(int lineNumber, int collapsLines, const std::string& tail)
{
    if (collapsLines <= 0)
        return FALSE;

    editor_model::TextLine textLine(_editModel);
    if (!textLine.GotoLine(lineNumber, false))
        return FALSE;

    editor_model::p_line_collapse_item *pCollapseItem = textLine.GetCollapseInfo();
    if (pCollapseItem)
        return FALSE;

    pCollapseItem            = textLine.CheckGetCollapseItem(static_cast<int>(tail.size()));
    ZWASSERT(pCollapseItem);
    pCollapseItem->flags     = 0;
    pCollapseItem->hideLines = collapsLines;
    pCollapseItem->tailPos   = static_cast<int>(tail.size());
    pCollapseItem->tailCh    = tail.empty()
        ? 0
        : utf8_ch_number(reinterpret_cast<const unsigned char*>(tail.data()),
                         static_cast<int>(tail.size()));
    if (!tail.empty()) {
        memcpy(editor_model::CollapseTailText(pCollapseItem), tail.data(), tail.size());
    }
    auto vpos = GetVScrollPos();
    int skipLine = collapsLines;
    while (skipLine) {
        textLine.NextLine();
        textLine.SetVisiable(false);
        skipLine--;
    }

    SetVScroll(vpos);
    return TRUE;
}

int EditorView::UnCollapseLine(int lineNumber)
{
    editor_model::TextLine textLine(_editModel);
    if (!textLine.GotoLine(lineNumber, false))
        return FALSE;

    editor_model::p_line_collapse_item *pCollapseItem = textLine.GetCollapseInfo();
    if (!pCollapseItem)
        return FALSE;

    editor_model::TextLine text_line(textLine);

    // UnCollapse
    auto vpos = GetVScrollPos();
    int childSkipLine = 0;
    int skipLine      = pCollapseItem->hideLines;

    while (skipLine) {
        text_line.NextLine();

        if (childSkipLine-- <= 0) {
            text_line.SetVisiable(true);
        }
        skipLine--;
        if (childSkipLine < 0) {
            if (editor_model::p_line_collapse_item *pChildCollapseItem = text_line.GetCollapseInfo()) {
                childSkipLine = pChildCollapseItem->hideLines;
            }
        }
    }

    textLine.DeleteCommonExLineItem(TEXT_LINE_EX_COLLAPSE);
    SetVScroll(vpos);
    return TRUE;
}

void EditorView::MakeCollapseLineVisible(int lineNumber)
{
    editor_model::TextLine target(_editModel);
    if (!target.GotoLine(lineNumber, false)) {
        return;
    }

    // A collapsed region hides the lines that follow its owner. Walk up to the
    // first visible line (the owner) and expand it; repeat for nested folds.
    while (!target.IsVisiable()) {
        editor_model::TextLine owner(_editModel);
        if (!owner.GotoLine(target.GetLineNumber(), false)) {
            return;
        }
        while (!owner.IsVisiable()) {
            if (!owner.PreLine()) {
                return;
            }
        }
        if (nullptr == owner.GetCollapseInfo()) {
            return;
        }
        if (!UnCollapseLine(owner.GetLineNumber())) {
            return;
        }
        if (!target.GotoLine(lineNumber, false)) {
            return;
        }
    }
}

void EditorView::HandleCollapseLine(const LinePointInfo &linePointInfo)
{
    const int line = linePointInfo.lineCol.y;
    const editor_model::SyntaxHighlightData &highlight = _editModel->GetHighlightData();
    if (!highlight.IsFoldStart(line))
        return;

    editor_model::TextLine textLine(_editModel);
    if (!textLine.GotoLine(line, false))
        return;

    auto *pCollapseItem = textLine.GetCollapseInfo();
    if (!pCollapseItem) {
        // Hide the whole region (the closing line included) and show its text as
        // a draw-only tail, so a paired block looks like `<script ...>...</script>`
        // on one line.
        const int endLine = highlight.GetFoldEnd(line);
        const int skipLine = endLine - line;
        if (skipLine > 0) {
            std::string tail;
            editor_model::TextLine endLineObj(_editModel);
            if (endLineObj.GotoLine(endLine, false)) {
                const int len = endLineObj.GetLengthExcludeEnter();
                const unsigned char *buf = endLineObj.Buffer();
                int start = 0;
                while (start < len && (buf[start] == ' ' || buf[start] == '\t')) ++start;
                // No ellipsis text: the collapsed line draws a fold icon glyph
                // instead (see LineDrawer); the tail is the closing line's text.
                tail.assign(reinterpret_cast<const char *>(buf) + start,
                            static_cast<size_t>(len - start));
                constexpr size_t kMaxTailBytes = 256;
                if (tail.size() > kMaxTailBytes) tail.resize(kMaxTailBytes);
            }
            tail += "\n";
            CollapseLine(line, skipLine, tail);
        }
    } else {
        UnCollapseLine(line);
    }
}

double EditorView::GetDocHeight() const
{
    if (!_viewAttri.GetStatus(EditorAppAttri_NoExSpaceView))
    {
      return _editModel->GetDocHeight() + _region.height() - _editModel->GetLineHeight();
    }
    else
    {
      return _editModel->GetDocHeight();
    }
}

double EditorView::GetDisplayDocWidth() const
{
    return _displayDocWidth;
}

void EditorView::on_scroll(point p, bool h, bool v)
{
   //ZWASSERT(p.y <= 1);
  
    if (v)
    {
        auto weakPtr = GetEditorApp()->GetWeakPtr();
        _upScrollTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(_upScrollTask, 250, [this, weakPtr] {
            if (weakPtr.WasInvalidated()) {
                return;
            }
            _lineHandler.UpdateHScrollOnVScrollChange();
            });
        if (_onScrollChanged) {
            _onScrollChanged();
        }
    }
}

double EditorView::GetTextContentWidth()
{
   return _region.width() - GetFixLeftWidth() - GetScrollBarWidth();
}

void EditorView::SetVScrollLine(int line)
{
  set_v_line(line);
}

void EditorView::SetVScroll(double pos)
{
  auto scrollHeight = GetVScrollRange();
  if (scrollHeight > 0)
  {
    set_v_position(pos /scrollHeight, true);
    _editorApp->GetView()->refresh();
  }
}

void EditorView::SetHScroll(double pos)
{
    if (pos < 0) {
        pos = 0;
    }
    double p = 0.f;
    double scrollRange = _displayDocWidth - _region.width();
    if (scrollRange < 1.0f) {
        p = 0;
    }
    else {
        p = pos / scrollRange;
    }
    ZWASSERT(!std::isnan(p));
    set_h_position(p);
    _editorApp->GetView()->refresh(_region);
}

void EditorView::SetAllowHScroll(bool allow)
{
    allow_hscroll_bar(allow);
}

void EditorView::OnTabSizeChanged()
{
    if (_editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
        _lineHandler.WrapperAllLine(true);
    } else {
        _lineHandler.UpdateHScrollOnVScrollChange();
    }

    UpdateCaretInfo updateCaretInfo;
    updateCaretInfo.makeVisbale = false;
    _caret.UpdateCaretDocPos(updateCaretInfo);
    InvalidFull(TRUE);
}

view_limits EditorView::limits(context const &ctx) const
{
    return full_limits;
}

void EditorView::draw(context const &ctx)
{
    auto st = ctx.canvas.new_state();
    ctx.canvas.GetNativeCanvas()->GetRenderTarget()->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    ctx.canvas.SetFontProfile(_editModel->GetFontProfile());
    ctx.canvas.ClipRect(_region);
    ctx.canvas.SetColor(FromColor(_editorApp->get_theme_color(0)));
    ctx.canvas.FillRect(_region);
    _lineHandler.draw(ctx);
    _caret.draw_caret(ctx);
    scroller_base::draw(ctx);

    // App-owned controls on top of the text, e.g. the console's jump-to-bottom
    // chip. They stay inside this view's clip region, so the tab switch and the
    // panel size need no extra bookkeeping here.
    if (_onOverlayDraw) {
        _onOverlayDraw(ctx);
    }
}

int EditorView::mouse_interact() const
{
    return cycfi::elements::mouse_focus | cycfi::elements::mouse_click| cycfi::elements::mouse_focus;
}

bool EditorView::click(context const &ctx, mouse_button btn)
{
    if (scroller_base::click(ctx, btn))
    {
      return true;
    }

  
    LinePointInfo linePointInfo;
    GetLinePointInfo(btn.pos, linePointInfo);
    _lastClickPos = linePointInfo.lineCol;
    /*if (!linePointInfo.logicLine.IsValid())
    {
        return false;
    }*/

    if (_editorApp->click(ctx, btn, linePointInfo)) {
        return true;
    }


    if ( btn.pos.x - _region.left < GetFixLeftWidth())
    {
        if (btn.down && btn.state == mouse_button::left)
        {
            HandleCollapseLine(linePointInfo);
        }
        //return true;
    }

    _caret.OnClick(btn, linePointInfo);
    _selection.OnClick(btn, linePointInfo);

    if (btn.state == mouse_button::right) {
        if (btn.down) {
            basic_menu *menu = new basic_menu(&ctx.view, EditorAppNotify_ViewContextMenu);
            menu->mouse_interact(mouse_focus);
            menu->owner_id(GetId());
            GetBaseViewContextMenu(menu, linePointInfo);
            get_view()->PostTask([this, menu,pos = btn.pos]{
                basic_menu::show_menu(*get_view(), menu, pos, 300.f);
             });
            
        }
    }
    if (btn.state == mouse_button::left && !btn.down) {
        if (GetKeyState(VK_LCONTROL) & 0x8000) {
            editor_model::p_line_wrap_info* p = linePointInfo.logicLine.GetHttpItem();
            if (nullptr != p) {
                for (size_t i = 0; i < p->line_count; i++) {
                    if (linePointInfo.lineCol.x >= p->wrap_item[i].start_char_pos
                        && linePointInfo.lineCol.x < p->wrap_item[i].start_char_pos + p->wrap_item[i].str_len) {
                        std::string url((char*)linePointInfo.logicLine.GetData() + p->wrap_item[i].start_str_pos, p->wrap_item[i].str_len);
                        ::ShellExecute(nullptr,L"open",ZW_UTF2W(url).c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                        break;
                    }
                }
            }
        }
    }
    return true;
}

void EditorView::drag(context const &ctx, mouse_button btn)
{
    if (_tracking != none) {
        scroller_base::drag(ctx, btn);
        return;
    }

    LinePointInfo linePointInfo;
    GetLinePointInfo(btn.pos, linePointInfo);

    if (_editorApp->cursor(ctx, btn.pos, linePointInfo)) {
        return;
    }

    _selection.OnDrag(btn.pos, linePointInfo);
}

void EditorView::GetLinePointInfo(const point &pos, LinePointInfo &linePointInfo)
{
    
    point ptMouse(pos);
    point docPos;
    ScreenToDocPos(ptMouse, docPos);
    linePointInfo.rawPos = docPos;

    linePointInfo.logicLine.SetTextTree(_editModel);
    linePointInfo.logicLine.DocToLineCol(docPos, linePointInfo.lineCol, linePointInfo.docPos);
}

bool EditorView::cursor(context const &ctx, point p, cursor_tracking  status , cursor_type& cursorType)
{
    if (scroller_base::cursor(ctx, p, status, cursorType))
    {
       return false;
    }

    LinePointInfo linePointInfo;
    GetLinePointInfo(p, linePointInfo);

    if (_editorApp->cursor(ctx, p, linePointInfo)) {
        return true;
    }
   
    if (_region.includes(p)) {
        cursorType = cursor_type::ibeam;
        if (_editModel->IsConsoleMode())
        {
            cursorType = cursor_type::arrow;
        }
    }

    _selection.OnCursor(p, linePointInfo, cursorType);
   
    if (_region.includes(p)) {
        if (p.x - _region.left >= _lineMarker.GetWidth() && _viewAttri.GetStatus(EditorAppAttri_ShowCaret)) {
            if (GetKeyState(VK_LCONTROL) & 0x8000) {
                editor_model::p_line_wrap_info* p = linePointInfo.logicLine.GetHttpItem();
                if (nullptr != p) {
                    for (size_t i = 0; i < p->line_count; i++) {
                        if (linePointInfo.lineCol.x >= p->wrap_item[i].start_char_pos
                            && linePointInfo.lineCol.x < p->wrap_item[i].start_char_pos + p->wrap_item[i].str_len) {
                            cursorType = cursor_type::hand;
                            break;
                        }
                    }
                }
            }
        } else {
            cursorType = cursor_type::arrow;
        }
    }
    return false;
}

bool EditorView::HasFocus()
{
    view* v = get_view();
    return v != nullptr && v->get_context().focus_id == GetId();
}

void EditorView::begin_focus(context const &ctx, focus_request /*req*/)
{
    // The host may delete the app before this element (see ~EditorApp), and the
    // elements view keeps the focused element as a raw pointer, so focus can
    // still be delivered to a view whose app is already gone.
    if (nullptr == _editorApp) {
        return;
    }
    _caret.OnFocus(true);
    _editorApp->Invoke(EditorAppCmd_Focus, true);
}

bool EditorView::end_focus(context const &ctx)
{
    if (nullptr == _editorApp) {
        // _editModel is gone with the app as well, so leave the model alone.
        _caret.OnFocus(false);
        return true;
    }
    _caret.OnFocus(false);
    _editorApp->Invoke(EditorAppCmd_Focus, false);
    return true;
}

std::any EditorView::get_cmd(get_cmd_id cmd) const
{
    if (get_cmd_id::get_lineheight == cmd) {
        return _editModel->GetLineHeight();
    }
    if (get_cmd_id::get_vscroll_lines == cmd) {
      return int(GetVScrollLines());
    }
    if (get_cmd_id::scrolllines == cmd) {
        return 3U;
    }
    if (get_cmd_id::get_colwidth == cmd) {
        return _editModel->GetColumnWidth();
    }
    if (get_cmd_id::title == cmd) {
        return _editorApp->GetCmd(EditorAppGetCmd_GetTitle);
    }
    if (get_cmd_id::tooltip == cmd) {
        return _editorApp->GetCmd(EditorAppGetCmd_Tooltip);
    }
    if (get_cmd_id::file_path == cmd) {
      return _editorApp->GetEditModel()->GetFilePath();
    }
    if (get_cmd_id::has_icon == cmd) {
        return _editorApp->GetCmd(EditorAppGetCmd_HasIcon);
    }
    if (get_cmd_id::icon_id == cmd) {
       return _editorApp->GetCmd(EditorAppGetCmd_IconId);
    }
    if (get_cmd_id::icon_color == cmd) {
       return _editorApp->GetCmd(EditorAppGetCmd_IconColor);
    }
    if (get_cmd_id::tab_menu == cmd) {
        return _editorApp->GetCmd(EditorAppGetCmd_TabMenu);
    }
    if (get_cmd_id::tab_badge == cmd) {
        return _editorApp->GetCmd(EditorAppGetCmd_TabBadge);
    }
    if (get_cmd_id::app_id == cmd) {
        return _editorApp->GetId();
    }

    return element::get_cmd(cmd);
}

bool EditorView::key(context const &ctx, key_info k)
{
    do {
        if (_editorApp->key(ctx, k)) {
            break;
        }

        if (k.action == key_action::press
            && AppImpl::Singleton().GetCmdHandler().ProcShutcutKey(_editorApp, nullptr, k)) {
            break;
        }

        if (_caret.HandleKey(ctx, k)) {
            break;
        }
        if (_selection.HandleKey(ctx, k)) {
            break;
        }
        if (_lineHandler.HandleKey(ctx, k)) {
            break;
        }
        return false;
    } while (false);
    return true;
}

bool EditorView::text(context const &ctx, text_info info)
{
    do {
        if (_editorApp->text(ctx, info)) {
            break;
        }

        if (_lineHandler.HandleText(ctx, info)) {
            break;
        }
        return false;
    } while (false);
    return true;
}

bool EditorView::get_ime_input_pos(context const &ctx, point &pos)
{
    return _caret.GetImeInputPos(ctx, pos);
}

cycfi::elements::point EditorView::get_doc_range()
{
    return { (float)GetDisplayDocWidth(), GetDocHeight()};
}

void EditorView::OnIdle(int64_t idleCnt)
{
    if (HasFocus()) {
        _caret.OnIdle(idleCnt);
    }
}

void EditorView::MakeVisable(const point &pos, bool isScreenPos)
{
    if (_region.is_empty()) {
        return;
    }

    point newPos(pos);
    if (isScreenPos) {
        newPos.x += GetHScrollPos();
        newPos.y += GetVScrollPos();
    }

    auto lineHeight = _editModel->GetLineHeight();
    auto colWidth   = _editModel->GetColumnWidth();

    if (newPos.x >= 0) {
        if (GetHScrollPos() + _region.width() - 5 * colWidth - GetFixLeftWidth() < newPos.x) {
            newPos.x = newPos.x - _region.width() + GetFixLeftWidth() + 5 * colWidth;
            SetHScroll(newPos.x);
        } else if (newPos.x < GetHScrollPos()) {
            SetHScroll(newPos.x - 5 * colWidth);
        }
    }
    int delta = 3;
    if (_viewAttri.GetStatus(EditorAppAttri_NoExSpaceView)) {
      delta = 2;
    }
    if (newPos.y >= 0) {
        int line = newPos.y/ lineHeight;
        if (GetVScrollPos() + _region.height() - delta * lineHeight < newPos.y) {
            newPos.y = newPos.y - _region.height() + delta * lineHeight;
            SetVScroll(newPos.y);
        } else if (newPos.y < GetVScrollPos()) {
            SetVScroll(newPos.y - delta * lineHeight);
        }
    }
    // SetVScroll(pos.y);
    // SetHScroll(pos.x);
}

bool EditorView::scroll(context const &ctx, point dir, point p)
{
    auto ret = scroller_base::scroll(ctx, dir, p);  
    if (_editorApp)
    {
        _editorApp->scroll(ctx, dir, p);
    }
    return ret;
}

void EditorView::set_visible(bool isVisible)
{
    if (!isVisible)
    {
        auto app = dynamic_cast<editor_app::ViewSearchApp *>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
        app->HideSearchPlane(GetId());
    }
    scroller_base::set_visible(isVisible);
}

int EditorView::get_event_ability()
{
    return element::get_event_ability() | element::event_drop;
}

void EditorView::notify(const event_para &ep, event_out_para &eop)
{
    if (ep.event_code == drag_enter || ep.event_code == notify_code::drop) {
        auto* params = static_cast<Win32DragDropParams*>(ep.point);
        if (nullptr != params && nullptr != _editorApp) {
            if (ep.event_code == drag_enter) {
                // Accept the drag; whether the file is wanted is decided on the drop.
                *params->pdwEffect = DROPEFFECT_COPY;
                eop.return_code    = element_ret_success;
                return;
            }

            // POINTL is in screen pixels; the app reasons in DIP view coordinates.
            POINT p{ (LONG)params->pt_x, (LONG)params->pt_y };
            ::ScreenToClient(get_view()->GetHostWindow(), &p);
            const float scale = get_view()->get_scale();

            InvokeParas paras;
            paras.paras.push_back(
                FilePathsFromDataObject(static_cast<IDataObject*>(params->pDataObj)));
            paras.pt = { p.x / scale, p.y / scale };
            if (0 < _editorApp->Invoke(EditorAppCmd_DropFiles, paras)) {
                *params->pdwEffect = DROPEFFECT_COPY;
                eop.return_code    = element_ret_success;
            }
            // Not handled (a plain text editor, for one): leave the drop unclaimed so the
            // window fallback still opens the file as a document.
            return;
        }
    }

    if (ep.event_src_id == EditorAppNotify_ViewContextMenu) {
        AppImpl::Singleton().HandleContextCmd(GetEditorApp(), (int)ep.lp);
    }
}

// bool EditorView::IsAutoWrapper()
//{
//  return false;
//  /*return _viewAttri.GetStatus(ZwEditorView_Attri_AutoWrapper);*/
//}
} // namespace editor_app