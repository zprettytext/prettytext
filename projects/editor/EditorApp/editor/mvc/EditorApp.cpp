#include "stdafx.h"
#include "EditorApp.h"
#include "elements/element/loading_animation.hpp"
#include "elements/element/dialog.hpp"
#include "EditorApp/editor/draw/ChromeTheme.h"
#include "editor/app/search/ViewSearchApp.h"
#include "editor/app/file_search/FileContentSearchApp.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"

namespace
{
    // Converts UTF-8 text between Simplified and Traditional Chinese through the
    // Windows NLS mapping table. Returns the input unchanged when the mapping
    // fails.
    std::string ConvertChineseScript(const std::string& utf8Text, bool toTraditional)
    {
        if (utf8Text.empty()) {
            return utf8Text;
        }

        const int textLen = static_cast<int>(utf8Text.size());
        const int wideLen = ::MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), textLen, nullptr, 0);
        if (wideLen <= 0) {
            LOG(ERROR) << "ConvertChineseScript: UTF-8 decode failed, error: " << ::GetLastError();
            return utf8Text;
        }
        std::wstring wide(wideLen, L'\0');
        if (::MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), textLen, &wide[0], wideLen) != wideLen) {
            LOG(ERROR) << "ConvertChineseScript: UTF-8 decode failed, error: " << ::GetLastError();
            return utf8Text;
        }

        const wchar_t* locale = toTraditional ? L"zh-TW" : L"zh-CN";
        const DWORD mapFlags  = toTraditional ? LCMAP_TRADITIONAL_CHINESE : LCMAP_SIMPLIFIED_CHINESE;
        const int mappedLen   = ::LCMapStringEx(locale, mapFlags, wide.data(), wideLen,
                                               nullptr, 0, nullptr, nullptr, 0);
        if (mappedLen <= 0) {
            LOG(ERROR) << "ConvertChineseScript: size query failed, error: " << ::GetLastError();
            return utf8Text;
        }
        std::wstring mapped(mappedLen, L'\0');
        if (::LCMapStringEx(locale, mapFlags, wide.data(), wideLen, &mapped[0], mappedLen,
                            nullptr, nullptr, 0) != mappedLen) {
            LOG(ERROR) << "ConvertChineseScript: mapping failed, error: " << ::GetLastError();
            return utf8Text;
        }

        const int outLen = ::WideCharToMultiByte(CP_UTF8, 0, mapped.data(), mappedLen,
                                                 nullptr, 0, nullptr, nullptr);
        if (outLen <= 0) {
            LOG(ERROR) << "ConvertChineseScript: UTF-8 encode failed, error: " << ::GetLastError();
            return utf8Text;
        }
        std::string out(outLen, '\0');
        if (::WideCharToMultiByte(CP_UTF8, 0, mapped.data(), mappedLen, &out[0], outLen,
                                  nullptr, nullptr) != outLen) {
            LOG(ERROR) << "ConvertChineseScript: UTF-8 encode failed, error: " << ::GetLastError();
            return utf8Text;
        }
        return out;
    }
}

namespace editor_app
{
    EditorApp::EditorApp(view* view_) :BaseApp(view_)
    {
        _editorModel.reset(new editor_app::EditorModel());
        _editView = new editor_app::EditorView(this, _editorModel.get());
        _editorModel->SetEditView(_editView);
        _editorModel->SetModifyGroupCallback(
            [this](const editor_model::ModifyGroupRange& range) {
                OnModifyGroupCompleted(range);
            });
    }

    EditorApp::~EditorApp()
    {
        if (_editView)
        {
            // The view may outlive us (the host owns it); drop its back pointer
            // so its destructor does not touch this freed app.
            _editView->_editorApp = nullptr;
            _editView = nullptr;
        }
    }

    void EditorApp::ClearEditView(EditorView* view)
    {
        if (_editView == view)
        {
            _editView = nullptr;
        }
    }

    bool EditorApp::Create(const EditorAppInitParas& paras)
    {
        SetAppType(paras._appType);
        LoadSetting();
        if (IsTextEditorApp(GetAppType()))
        {
            bool initSuccess = false;
            if (paras._flags & AppOpenFlags_NewFile)
            {
                _editorModel->LoadFile(FormatPathW(GetNoNameFilePath(L".txt")), editor_model::FILE_ENCODE_UTF8);
                //_editorModel->LoadFile(L"e:/work/prettytext_new/projects/editor/EditorApp/editor/mvc/EditorApp.cpp");
                //_editorModel->LoadFile(L"E:/work/devhelper/src/win-util/database/sqlite3.c");
                //_editorModel->LoadFile(L"C:/Users/perry/Desktop/WinSpy/Zoom.exe_20240808_002546_2788_0.log");
                initSuccess = true;
            }
            else if (paras._filePath.empty())
            {
                _editorModel->NewFile();
                initSuccess = true;
            }

            if (initSuccess)
            {
                _editorModel->OnLoadData();
                _editView->OnLoadData(paras);
            }
        }

        return true;
    }

    void EditorApp::OnIdle(int64_t idleCnt)
    {
        if (_editView)
        {
            _editView->OnIdle(idleCnt);
        }
    }

    void EditorApp::OnThemeChanged()
    {
        // Re-resolve the cached Style* (ThemeManager rebuilt it) and repaint; the
        // per-line highlight data stores ColorId, so no reparse is needed.
        if (_editView)
        {
            _editView->SetTheme("");
            _editView->InvalidFull(TRUE);
        }
    }

    void EditorApp::OnFileReloaded(const EditorAppInitParas& paras)
    {
        // A reload reuses the existing app and view, so refresh only the
        // theme/font. Create() must not run again: it would SetAppType()
        // (clobbering e.g. EditorAppType_Markdown) and re-do one-time setup.
        (void)paras;
        LoadSetting();
    }

    void EditorApp::LoadSetting()
    {
        _editView->SetTheme("");
        const pretty_theme::Style& style = pretty_theme::ThemeManager::Instance().GetStyle(GetName());
        FontKey key;
        key.family = ZW_UTF2W(style.text.family);
        key.size   = style.text.size;
        key.weight = static_cast<DWRITE_FONT_WEIGHT>(style.text.weight);
        key.style  = style.text.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
        _editView->_editModel->SetFontProfile(DWriteFontMgr::Singleton().GetOrCreateProfile(key));
    }

   uint32_t EditorApp::get_theme_color(int index)
    {
        if (!_editView) {
            return 0xFF000000u;
        }
        switch (index) {
        case 0: return _editView->_theme->Get(pretty_theme::ColorId::EditorBack);
        case 1: return _editView->_theme->Get(pretty_theme::ColorId::EditorFront);
        default: return 0xFF000000u;
        }
    }

    intptr_t EditorApp::Invoke(EditorApp_Cmd cmd, const InvokeParas &notifyParas)
    {
        switch (cmd)
        {
        case EditorAppCmd_LoadFile: {
            auto paras = std::any_cast<EditorAppInitParas>(notifyParas.paras[0]);
            const bool loaded = _editorModel->LoadFile(FormatPathW(paras._filePath), paras._codePage);
            if (!loaded) {
                // An unreadable file (no access rights, locked by another process,
                // too large, ...) must not leave the model without any line: the
                // caret and the line handlers expect a valid document. Keep an
                // empty one until the tab is closed, and report the failure. The
                // close is requested from the dialog callback, so the message box
                // is not destroyed together with the view.
                LOG(ERROR) << "LoadFile failed, closing the document. Path: " << paras._filePath;
                _editorModel->FlushBlank();
                _editView->OnLoadData(paras);
                BaseAppSink* sink   = GetSink();
                const int64_t appId = GetId();
                const pretty_theme::Style& style =
                    pretty_theme::ThemeManager::Instance().GetStyle(GetName());
                basic_dialog::show_msg_box(*GetView(), button_ok, PR_STR(PR_STR_DLG_TITLE_ERROR),
                    PR_STR(PR_STR_MSG_OPEN_FILE_FAILED),
                    [sink, appId](int64_t, std::string&) {
                        if (nullptr == sink) {
                            return;
                        }
                        InvokeParas closeParas;
                        closeParas.iv = appId;
                        sink->OnEditorAppNotify(EditorAppNotifySinkCmd_CloseApp, closeParas);
                    },
                    0.f, icons::error, ToElemColor(style.Get(pretty_theme::ColorId::Error)));
                break;
            }

            // A floating preview never becomes a document: keep it out of the recent list.
            if (!paras._isPreview) {
                EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFILES,
                                                               ZW_W2UTF(GetAliasPath()));
            }

            if (paras._gotoSearchOccur >= 0) {
                int occurPos = paras._gotoSearchOccur;
                TaskManager::Singleton().PostUITask([this, occurPos]() {
                    auto searchApp = dynamic_cast<FileContentSearchApp *>(
                        AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
                    if (nullptr != searchApp) {
                        searchApp->GotoSearchOccurPos(this, occurPos);
                    }
                });
            }

            _editorModel->OnLoadData();
            _editView->OnLoadData(paras);

        } break;
        case EditorAppCmd_SaveAsfile:
        {
          // The save dialog reports the chosen encoding through paras; callers
          // that do not offer a choice keep the current one.
          bool saved = false;
          if (2 == notifyParas.paras.size()) {
            const int  codePage = std::any_cast<int>(notifyParas.paras[0]);
            const bool hasBom   = std::any_cast<bool>(notifyParas.paras[1]);
            saved = _editorModel->SaveToFile(notifyParas.wstrv, TRUE, codePage, hasBom);
          } else {
            saved = _editorModel->SaveToFile(notifyParas.wstrv, TRUE);
          }

          if (saved) {
            EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFILES, ZW_W2UTF(GetAliasPath()));
            _editorModel->UpdateStatusBar(EditorAppStatusBar_Encode);
          }
        }
        break;
        case EditorAppCmd_Savefile:
            if (_editorModel->IsModified())
            {
                if (_editorModel->IsDiskFileModified())
                {
                    basic_dialog::show_msg_box(*GetView(), button_ok | button_cancel, "", PR_STR(PR_STR_DLG_OVERWRITE_MODIFIED),
                        [this](int64_t btn_id, std::string &text) {
                            if (btn_id == common_control_ok) {
                                _editorModel->SaveToFile(L"", FALSE);
                                EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFILES,
                                    ZW_W2UTF(GetAliasPath()));
                            }
                        });
                }
                else
                {
                    _editorModel->SaveToFile(L"", FALSE);
                    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFILES, ZW_W2UTF(GetAliasPath()));
                }
            }
            break;
        case EditorAppCmd_OnAppScroll:
            _editView->on_scroll(notifyParas.pt,false,true);
            break;
        case EditorAppCmd_SwitchForeground:
            _editorModel->SetForeground(notifyParas.iv);
            EditorSI.GetAppMgr().SetForegroundApp(this);
            _editView->OnSwitchForeground(notifyParas.iv);
            BaseApp::Invoke(cmd, notifyParas);
            break;
        case EditorAppCmd_SearchNext:
        {
            auto inPara = std::any_cast<editor_model::SearchInputPara>(notifyParas.paras[0]);
            inPara.start = _editView->GetCaret()._ptLineCol;
            editor_model::SearchOutPara outPara;
            if (_editorModel->SearchNext(inPara, outPara))
            {
              auto pt = outPara.start.ToPont();
              _editView->_selection.SetSingleLineSelecteRegion(pt, outPara.len, TRUE);
            }
        }
        break;
        case EditorAppCmd_SearchPrev:
        {
            auto inPara = std::any_cast<editor_model::SearchInputPara>(notifyParas.paras[0]);
            inPara.start = _editView->GetCaret()._ptLineCol;
            inPara.start.SetCol(inPara.start.GetCol() - _editView->GetSelection().GetSingleLineSelLength());
            editor_model::SearchOutPara outPara;
            if (_editorModel->SearchPrev(inPara, outPara))
            {
              auto pt = outPara.start.ToPont();
                _editView->_selection.SetSingleLineSelecteRegion(pt, outPara.len, TRUE);
            }
        }
        break;
        case EditorAppCmd_ReplaceCurrent:
        {
            auto inPara = std::any_cast<editor_model::SearchInputPara>(notifyParas.paras[0]);
            auto replaceText = std::any_cast<std::string>(notifyParas.paras[1]);
            ReplaceCurrent(inPara, replaceText);
        }
        break;
        case EditorAppCmd_ReplaceAll:
        {
            auto inPara = std::any_cast<editor_model::SearchInputPara>(notifyParas.paras[0]);
            auto replaceText = std::any_cast<std::string>(notifyParas.paras[1]);
            ReplaceAllText(inPara, replaceText);
        }
        break;
        case EditorAppCmd_Search:
        {
            auto inPara = std::any_cast<editor_model::SearchInputPara>(notifyParas.paras[0]);
          
            SearchText(inPara, false);

            
        }
        break;
        case EditorAppCmd_CheckFileModify:
        {
            if (!GetEditView()->_viewAttri.GetStatus(EditorAppAttri_AutoReload))
            {
              break;
            }
            
            // A failed reload keeps a pending state: retry it even when the write
            // stamp is now inside the settle window, because the document still
            // shows the old text.
            const bool retryPending = _editorModel->HasPendingReload();
            if (!(_editorModel->IsDiskFileModified() || retryPending)
                || !_editorModel->IsDiskFileReadable())
            {
                break;
            }

            // Ask before discarding unsaved edits, but only once: retrying a
            // reload the user already approved must not show the dialog again.
            if (_editorModel->IsModified() && !retryPending)
            {
                basic_dialog::show_msg_box(*GetView(), button_ok | button_cancel, "",
                    PR_STR(PR_STR_DLG_RELOAD_MODIFIED),
                    [this](int64_t btn_id, std::string &text) {
                        if (btn_id == common_control_ok) {
                          _editorModel->ReloadFile(editor_model::FILE_ENCODE_NONE);
                        }
                        else {
                            GetEditView()->_viewAttri.UnSetStatus(EditorAppAttri_AutoReload);
                        }
                    });
            }
            else
            {
                _editorModel->ReloadFile(editor_model::FILE_ENCODE_NONE);
            }
        }
        break;
        case EditorAppCmd_ConvertToTraditional:
            ConvertChinese(true);
            break;
        case EditorAppCmd_ConvertToSimplified:
            ConvertChinese(false);
            break;
        default:
            break;
        }
        return 0;
    }

    std::any EditorApp::GetCmd(EditorAppGetCmd cmd)
    {
        switch (cmd)
        {
        case EditorAppGetCmd_GetScheme: return std::string("file://");
        case EditorAppGetCmd_URI:
            if (!_editorModel->GetFilePath().empty())
            {
                return std::string("file://" + ZW_W2UTF(_editorModel->GetFilePath()));
            }
            break;
        case EditorAppGetCmd_GetFilePath:
            return _editorModel->GetFilePath();
            break;
        case EditorAppGetCmd_GetFileInfo:
            return _editorModel->GetFileInfo();
            break;
        case EditorAppGetCmd_GetCodepageInfos:
        {
            // The list is the same data the status bar offers for re-decoding.
            auto &setting = editor_model::EditorSetting::SingleInstance();
            setting.LoadCodePagesFromJson();
            return setting.GetCodePages();
        }
        case EditorAppGetCmd_CanSave:
            return _editorModel->IsModified();
            break;
        case EditorAppGetCmd_CanSendClearCommand:
            return false;
        case EditorAppGetCmd_GetTitle:
        {
            std::filesystem::path filePath(GetEditModel()->GetFilePath());
            std::wstring text = filePath.filename().wstring();
            if (GetEditModel()->IsModified())
            {
                text += L"*";
            }
            return text;
        }
        case EditorAppGetCmd_Tooltip:
            return GetAliasPath();
        case EditorAppGetCmd_TabMenu:
            return (int64_t)ElementUIId_DocTabFileMenu;
        default:
            break;
        }
        return {};
    }

    element* EditorApp::GetEditorView()
    {
        return _editView;
    }

    void EditorApp::CollectFocusableViews(std::vector<element*>& views)
    {
        if (nullptr != _editView)
        {
            views.push_back(_editView);
        }
        BaseApp::CollectFocusableViews(views);
    }

    editor_app::EditorView *EditorApp::GetEditView()
    {
        return _editView;
    }

    editor_app::EditorModel* EditorApp::GetEditModel()
    {
        return _editorModel.get();
    }

    std::wstring EditorApp::GetAliasPath() 
    {
        return editor_app::AppImpl::Singleton().FullPathToAlias(_editorModel->GetFilePath());
    }

    void EditorApp::SearchSelectText()
    {
        PrettyBuffer buffer;
        auto &selection = GetEditView()->GetSelection();
        if (selection.GetSelectText(buffer)) {
            if (buffer.Size() > 0) {
                editor_model::SearchInputPara searchPara;
                searchPara.searchText = ZwStringA((char*)buffer, buffer.Size());
                // A selection that fits in one line is searched in place: opening
                // the plane would only repeat the text the user already picked.
                // A multi-line selection keeps the plane (and its replace row).
                SearchText(searchPara, true, !selection.IsSingleLineSel());
            }
        }
        else
        {
            auto app = dynamic_cast<editor_app::ViewSearchApp *>(
                editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
            app->ShowSearchPlane(GetEditorView()->get_region(), GetEditorView()->GetId());
            // from_code: focus for typing without opening the suggestion list
            // (only from_click emits get_focus). A real click on the box reports
            // get_focus itself (search_editbox::click).
            GetView()->set_focus(EditorAppControlId_ViewSearch, element::from_code);
        }
    }

    void EditorApp::SearchText(editor_model::SearchInputPara &searchPara,bool upSearchText,bool showPlane)
    {
        auto app = dynamic_cast<editor_app::ViewSearchApp *>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
        if (nullptr != app) {
            if (GetEditModel()->GetLines() > 50000) {
                loading_animation::show(*_view, GetEditorView()->get_region().center());
            }
            TaskManager::Singleton().PostUITask([this, app, searchPara, showPlane]() {
                if (!app->Search(this, GetId(), searchPara)) {
                    infotip::show(*_view, _editView->get_region().center(), PR_STR(PR_STR_MSG_NO_RESULT));
                }
                if (showPlane) {
                    app->ShowSearchPlane(GetEditorView()->get_region(),GetEditorView()->GetId(), searchPara.flags & STR_SEARCH_FLAG_CASE,
                        searchPara.flags & STR_SEARCH_FLAG_WORDBOUND);
                }
                // Keep an already open plane in sync with the searched term; a
                // no-op when the plane was never created or was just removed.
                GetView()->SetControlValue(EditorAppControlId_ViewSearch, searchPara.searchText);
                // Setting the text drops the selection, so select the term again:
                // the next keystroke replaces it instead of appending to it.
                app->SelectSearchTerm();
                loading_animation::hide(*_view);
            });
        }
    }

    void EditorApp::ReplaceCurrent(const editor_model::SearchInputPara &searchPara, const std::string &replaceText)
    {
        auto editView = GetEditView();
        if (editView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly)
            || !editView->_viewAttri.GetStatus(EditorAppAttri_CutText)) {
            return;
        }

        auto &selection = editView->GetSelection();
        if (!selection.HasSelectRegion()) {
            InvokeParas para;
            para.paras.push_back(searchPara);
            Invoke(EditorAppCmd_SearchNext, para);
            if (!selection.HasSelectRegion()) {
                return;
            }
        }

        std::unique_ptr<editor_model::AbstractObject> modifyGroup;
        modifyGroup.reset(_editorModel->CreateModifyGroup());
        selection.DeleteSelectedText(modifyGroup.get());
        editView->_lineHandler.InsertTextAtCaret(ZwStringA(replaceText), false, modifyGroup.get());

        InvokeParas para;
        para.paras.push_back(searchPara);
        Invoke(EditorAppCmd_SearchNext, para);
    }

    void EditorApp::ReplaceAllText(const editor_model::SearchInputPara &searchPara, const std::string &replaceText)
    {
        auto editView = GetEditView();
        if (editView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly)
            || !editView->_viewAttri.GetStatus(EditorAppAttri_CutText)) {
            return;
        }

        bool showLoading = GetEditModel()->GetLines() > 50000;
        if (showLoading) {
            loading_animation::show(*_view, GetEditorView()->get_region().center());
        }
        int count = _editorModel->ReplaceAll(searchPara, replaceText);
        editView->GetSelection().CancelSelRegion();
        if (showLoading) {
            loading_animation::hide(*_view);
        }

        if (count <= 0) {
            infotip::show(*_view, editView->get_region().center(), PR_STR(PR_STR_MSG_NO_RESULT));
            return;
        }

        std::string msg = PrettyRes_Format(PR_STR_MSG_REPLACE_COUNT, { std::to_string(count) });
        infotip::show(*_view, editView->get_region().center(), msg);

        // The replacement text can itself contain the search term, so a full
        // re-search is needed even if the edit group is contiguous. Reuse the
        // debounced fallback to avoid blocking here.
        auto app = dynamic_cast<editor_app::ViewSearchApp *>(
            editor_app::AppImpl::Singleton().GetAppMgr().GetSpecialEditApp(EditorAppType_ViewSearch));
        if (nullptr != app && app->IsAppSearched(GetId())) {
            app->ScheduleReSearch(GetId());
        }
    }

    void EditorApp::ConvertChinese(bool toTraditional)
    {
        auto editView = GetEditView();
        if (nullptr == editView || nullptr == _editorModel || !_editorModel->IsValid()
            || !IsTextEditorApp(GetAppType())) {
            return;
        }
        if (editView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly)
            || !editView->_viewAttri.GetStatus(EditorAppAttri_CutText)) {
            return;
        }

        auto &selection = editView->GetSelection();
        if (selection.IsColummnMode()) {
            LOG(WARNING) << "ConvertChinese: column selection is not supported";
            return;
        }

        if (selection.HasSelectRegion()) {
            ZwPoint start(0, 0);
            ZwPoint end(0, 0);
            if (!selection.GetSelectRegion(start, end)) {
                return;
            }
            // GetSelectRegion does not order the points (a drag may report either way).
            if (end.y < start.y || (end.y == start.y && end.x < start.x)) {
                ZwPoint tmp = start;
                start       = end;
                end         = tmp;
            }

            PrettyBuffer selBuf;
            if (!_editorModel->GetRegionText(start, end, false, false, selBuf)) {
                return;
            }
            const std::string selectedText((char *)selBuf.CharData(), selBuf.Size());
            const std::string converted = ConvertChineseScript(selectedText, toTraditional);
            if (converted == selectedText) {
                return;
            }

            // Replace the selection as one undo step and keep the result selected.
            std::unique_ptr<editor_model::AbstractObject> group(_editorModel->CreateModifyGroup());
            editor_model::TextModifyPara delPara;
            delPara.modifyType    = editor_model::TextModifyType_DeleteRegion;
            delPara.ptStartRowCol = start;
            delPara.ptEndRowCol   = end;
            if (!_editorModel->ModifyText(delPara, group.get())) {
                return;
            }

            editor_model::TextModifyPara insPara;
            insPara.modifyType    = editor_model::TextModifyType_Insert;
            insPara.ptStartRowCol = start;
            insPara.text          = converted;
            insPara.flags         = LINE_OPERATE_CARET_AFTER_END | LINE_OPERATE_END_SELECT;
            if (!_editorModel->ModifyText(insPara, group.get())) {
                LOG(ERROR) << "ConvertChinese: selection insert failed";
            }
            return;
        }

        // No selection: convert the whole document, then refresh it like a reload
        // so the caret, scroll and status bar match the new text.
        EditorAppInitParas reloadParas(GetAppType(), AppOpenFlags_SetScrollPos | AppOpenFlags_SetCaretPos);
        reloadParas._scrollPos = editView->GetVScrollPos();
        reloadParas._caretPos  = editView->GetCaret()._ptLineCol;
        reloadParas._filePath  = _editorModel->GetFilePath();

        std::string docText;
        _editorModel->GetDocumentText(docText);
        const std::string converted = ConvertChineseScript(docText, toTraditional);
        if (converted == docText) {
            return;
        }

        {
            std::unique_ptr<editor_model::AbstractObject> group(_editorModel->CreateModifyGroup());
            editor_model::TextModifyPara delPara;
            delPara.modifyType    = editor_model::TextModifyType_DeleteRegion;
            delPara.ptStartRowCol = {0, 0};
            delPara.ptEndRowCol   = {INT_MAX, _editorModel->GetLines() - 1};
            if (!_editorModel->ModifyText(delPara, group.get())) {
                return;
            }

            editor_model::TextModifyPara insPara;
            insPara.modifyType    = editor_model::TextModifyType_Insert;
            insPara.ptStartRowCol = {0, 0};
            insPara.text          = converted;
            if (!_editorModel->ModifyText(insPara, group.get())) {
                LOG(ERROR) << "ConvertChinese: whole document insert failed";
                return;
            }
        }

        _editorModel->OnLoadData();
        editView->OnLoadData(reloadParas);
    }

    void EditorApp::OnModifyGroupCompleted(const editor_model::ModifyGroupRange& range)
    {
        // Only touch the ViewSearch app when it already exists and has results for
        // this document; GetSpecialEditApp avoids creating it on every edit.
        auto app = dynamic_cast<editor_app::ViewSearchApp *>(
            editor_app::AppImpl::Singleton().GetAppMgr().GetSpecialEditApp(EditorAppType_ViewSearch));
        if (nullptr == app || !app->IsAppSearched(GetId())) {
            return;
        }

        if (range.contiguous) {
            // Shift cached match positions immediately without re-searching.
            app->AdjustSearchResults(GetId(), range);
        }
        else {
            // Disjoint edits cannot be adjusted in place; fall back to a
            // debounced full re-search.
            app->ScheduleReSearch(GetId());
        }
    }

}