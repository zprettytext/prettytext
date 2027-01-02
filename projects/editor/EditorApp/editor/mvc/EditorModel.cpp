#include "stdafx.h"
#include "EditorModel.h"

namespace editor_app {
  
    EditorModel::EditorModel() : editor_model::TextModel(base::GenerateGUID(),false), _highLight(this)
    {
        _highLight._findStringMemTrie._pMemPool = _trait._pMemPool;
        _status.SetStatus(ZwModel_Attri_DEFAULT | ZwModel_Attri_MayUseTokenTree);
        _fontProfile = DWriteFontMgr::Singleton().GetDefaultFonttProfile();
    }

    EditorModel::~EditorModel()
    {
        ClearData();
    }

    int EditorModel::GetScrollLine()
    {
        return _editorView->get_v_scroll_line();
    }

    void EditorModel::SetScrollLine(int line)
    {
        _editorView->set_v_line(line);
    }

    double EditorModel::GetLineHeight()
    {
        return _fontProfile->GetCharHeight();
    }

    void EditorModel::RedrawDocRegion(rect& region, bool redawLeftLabel)
    {
        _editorView->InvalidDocRegion(region, redawLeftLabel);
    }

    void EditorModel::Redraw()
    {
        _editorView->InvalidFull(true);
    }

    bool EditorModel::IsHostWindowVisible() const
    {
        HWND hwnd = AppImpl::Singleton().GetMainWin();
        return hwnd != nullptr && ::IsWindowVisible(hwnd) != FALSE && ::IsIconic(hwnd) == FALSE;
    }

    void EditorModel::FileStatusChanged(editor_model::FileStatus status)
    {
        UpdateStatusBar(EditorAppStatusBar_FileSize);
        _editorView->FileStatusChanged(status);
        if (_onTextChanged) {
            _onTextChanged();
        }
    }

    void EditorModel::OnModifyGroupCompleted(const editor_model::ModifyGroupRange& range)
    {
        if (_onModifyGroupCompleted) {
            _onModifyGroupCompleted(range);
        }
    }

    double EditorModel::GetTextRegionWidth()
    {
        return _editorView->GetTextContentWidth();
    }

    bool EditorModel::IsAutoWrapper()
    {
        return _status.GetStatus(ZwModel_Attri_AutoWrapper);
    }

   void EditorModel::UpdateHScroll(int fromLine, int toLine) 
   {
     auto pos = _editorView->GetHScrollPos();
     _editorView->_lineHandler.UpdateHScrollOnVScrollChange();
     _editorView->SetHScroll(pos);
   }

    void EditorModel::OnSetLanguage(const std::string &name)
    {
        UpdateStatusBar(EditorAppStatusBar_Language);
    }

    void EditorModel::OnHighlightSettled()
    {
        // A parse finished and the delay elapsed; pair the bracket under the
        // current caret against the now-current snapshot.
        _editorView->GetCaret().UpdateBracketMatch();
    }

    double EditorModel::GetColumnWidth() const
    {
        return  _fontProfile->GetAvgCharWidth();
    }


    double EditorModel::GetDocHeight()
    {
        return GetLogicLines() * GetLineHeight();
    }

    double EditorModel::ColumWidth() const
    {
        return  _fontProfile->GetAvgCharWidth();
    }

    std::unique_ptr<editor_model::TextDrawContext> EditorModel::CreateTextDrawContext()
    {
        class D2DTextDrawContext : public editor_model::TextDrawContext
        {
        public:
            virtual ~D2DTextDrawContext() {}
            D2DTextDrawContext(EditorModel* editApp) :_editModel(editApp)
            {
                _isConsole = _editModel->GetStatus().GetStatus(ZwModel_Attri_Console);
            }

            int StartDrawLine()  override
            {
                _currentWidth = 0;
                return 0;
            }

            double GetLineCharWidth(const editor_model::LineIterator& it, bool inverse) override
            {
                DrawItemInfo drawItemInfo;
                _editModel->GetFontProfile()->GetDrawItemInfo(
                    {(unsigned)it._value, _currentWidth, inverse, _isConsole, _editModel->GetTabSize()},
                    drawItemInfo);
                drawItemInfo.width *= it.GetCharCount();
                _currentWidth += drawItemInfo.width;
                return drawItemInfo.width;
            }

            void SetCurrentWidth(double width) override
            {
                _currentWidth = width;
            }

        private:
            EditorModel* _editModel = nullptr;
            float _currentWidth = 0;
            bool _isConsole = false;
        };
        return std::make_unique<D2DTextDrawContext>(this);
    }

    void EditorModel::SetCaretPos(const ZwPoint& ptLineCol, bool makeVisible)
    {
        UpdateCaretInfo updateCaretInfo;
        if (!makeVisible)
        {
            updateCaretInfo.makeVisbale = 0;
        }
        _editorView->GetCaret().SetCaretLineCol(ptLineCol, updateCaretInfo);
    }

    void EditorModel::MakeCaretPosValid()
    {
        _editorView->GetCaret().MakeCaretPosValid();
    }

    void EditorModel::SetSelectRegion(const ZwPoint& startLineCol, const ZwPoint& endLineCol, bool bColumnMode, bool notify)
    {
        _editorView->GetSelection().SetSelRegion(startLineCol, endLineCol, notify);
    }

    void EditorModel::LoadNewFile(const EditorAppInitParas& paras)
    {
        PrettyBuffer buffer;

        /* _status.SetStatus(ZwModel_Attri_NEW_TMPFILE);

         int languageIndex = 0;
         auto langFileTypes = editor_model::EditorSetting::SingleInstance().GetAllLanguageFileTypes();
         if (paras._langIndex > 0) {
           languageIndex = paras._langIndex;
         }
         _editLanguage.SetLanguage(langFileTypes[languageIndex].name);

         auto lang = editor_model::EditorSetting::SingleInstance().GetLanguage(langFileTypes[languageIndex].name);
         if (lang > 0) {
           ZwStringA fileData;
           ZwStringA filePath = lang->syntaxFile;
           filePath = filePath.substr(0, filePath.length() - 4);
           filePath.append("template");
           if (fileData.ReadFile(ZW_A2W(filePath.StdString()))) {
             buffer.Init(fileData.c_str(), (int)fileData.length());
           }
         }

         _pApplication->LoadBuffer(buffer, paras);*/
    }

    void EditorModel::ClearData()
    {
        if (!IsValid())
        {
            return;
        }
        _highLight.Reset();
        _status.UnSetStatus(ZwModel_Attri_HasTokenTree | ZwModel_Attri_BIN | ZwModel_Attri_NEW_TMPFILE);

        //_editView->Reset();
       
        editor_model::TextModel::Reset();
    }

    void EditorModel::FlushBlank()
    {
        PrettyBuffer buffer;
        EditorAppInitParas paras(EditorAppType_FileEditor);
        ClearData();
        LoadBuffer(buffer, editor_model::FILE_ENCODE_UTF8);
        OnLoadData();
    }

    std::string EditorModel::GetLanguageName()
    {
        return GetLanguage();
    }

    //DwriteFontFace* EditorApp::GetFontFace()
    //{
    //  return _font.GetFontFace();
    //}

    bool EditorModel::IsInSearch()
    {
        return false;
        //return _searViewItem != nullptr;
    }

    void EditorModel::UpdateTabelNameStatus(BOOL bSetModify)
    {
        if (_status.GetStatus(ZwModel_Attri_CHANGE_TAB_NAME))
        {
            wchar_t buffer[1024];
            std::wstring filePath = GetFilePath();
            if (filePath.length() > 0)
            {
                wcscpy_s(buffer, filePath.c_str());

                if (bSetModify)
                {
                    int len = (int)filePath.length();
                    buffer[len] = '*';
                    buffer[len + 1] = '\0';
                }
                //ZwEditorImpl::SingleInstance().SetTableLable(_pApplication, buffer);
            }
        }
    }

    void EditorModel::OnLoadData()
    {
        // The markdown source editor always uses the markdown grammar; its right
        // pane is a separate md4c preview and is not affected. Other editors
        // detect the language from the file path once, here, and fall back to the
        // content for unknown extensions.
        EditorApp* app = _editorView ? _editorView->GetEditorApp() : nullptr;
        const bool isMarkdown = app != nullptr && app->GetAppType() == EditorAppType_Markdown;
        if (isMarkdown) {
            SetLanguage("Markdown");
        }
        else {
            std::string detected;
            const std::wstring widePath = GetFilePath();
            if (!widePath.empty()) {
                ZwStringW detectPath(widePath);
                detected = editor_model::EditorSetting::SingleInstance().DetectFileLanguageFromPath(detectPath);
                // Unknown extension (or none): highlight XML when the content is
                // an XML document, e.g. .config, .csproj or extension-less files.
                if (detected.empty() && IsXmlContent()) {
                    detected = "XML";
                }
            }
            SetLanguage(detected.empty() ? DEFAULT_LANGUAGE : detected);
        }
        RequestHighlight();
    }

    

    void EditorModel::InvalidView()
    {
        //_editView->InvalidRegion(_editView->ZwGetClientRect());
    }

    //void EditorApp::UpdateDocRegion(rect& rcDocRegion)
    //{
    //  if (_editView != NULL)
    //  {
    //    rect rc(rcDocRegion);
    //    rc.OffsetRect(_editView->GetFixLeftWidth() - _editView->GetHScrollPos(), - _editView->GetVScrollPos() );
    //    rc.IntersectRect(rc, _editView->ZwGetClientRect());
    //    _editView->DrawRegion(rc);
    //  }
    //}

    void EditorModel::OnBeforeReload()
    {
        _highLight.Reset();
        _status.UnSetStatus(ZwModel_Attri_HasTokenTree | ZwModel_Attri_BIN | ZwModel_Attri_NEW_TMPFILE);
    }

    void EditorModel::OnPoolReset()
    {
        // The find highlight trie allocates its nodes from the model's pool.
        _highLight.Reset();
    }

    void EditorModel::ReloadFile(int codePage)
    {
        ZWASSERT(IsValid());

        // A file that cannot be read is retried for this long before the model
        // gives up; a later external modification starts a new window.
        constexpr int64_t kReloadRetryWindowMs = 2 * 60 * 1000;

        std::wstring path = GetFilePath();
        if (!::PathFileExists(path.c_str()))
        {
            // The file is being replaced right now (a writer renaming into place);
            // keep the current text and retry on the next check.
            LOG(WARNING) << "ReloadFile: file not found, keeping the loaded document. Path: " << path;
            ScheduleReloadRetry(kReloadRetryWindowMs);
            return;
        }

        EditorApp* app = _editorView->GetEditorApp();
        const int appType = (app != nullptr) ? app->GetAppType()
                                             : static_cast<int>(EditorAppType_FileEditor);
        EditorAppInitParas initParas(appType, AppOpenFlags_SetScrollPos|AppOpenFlags_SetCaretPos);
        initParas._scrollPos = _editorView->GetVScrollPos();
        initParas._caretPos = _editorView->GetCaret()._ptLineCol;
        initParas._codePage = codePage;
        initParas._filePath = path;

        // TextModel::ReloadFile() reads the new content before releasing the
        // current text, so a failed load keeps the document that is on screen and
        // only schedules a retry.
        if (!TextModel::ReloadFile(path, codePage))
        {
            LOG(WARNING) << "ReloadFile: read failed, keeping the loaded document. Path: " << path;
            ScheduleReloadRetry(kReloadRetryWindowMs);
            return;
        }
        _reloadPending       = false;
        _reloadRetryDeadline = 0;

        OnLoadData();

        // The reloaded document can be shorter than the previous one: keep the
        // caret and the scroll offset inside it.
        if (initParas._caretPos.y >= GetLines())
        {
            initParas._caretPos.y = (GetLines() > 0) ? GetLines() - 1 : 0;
        }
        if (initParas._caretPos.y < 0)
        {
            initParas._caretPos.y = 0;
        }
        const double maxScrollPos = _editorView->GetVScrollRange();
        if (maxScrollPos > 0 && initParas._scrollPos > maxScrollPos)
        {
            initParas._scrollPos = maxScrollPos;
        }
        if (initParas._scrollPos < 0)
        {
            initParas._scrollPos = 0;
        }

        _editorView->OnLoadData(initParas);
        // Do NOT re-run Create(): on the same app instance it would clobber
        // the app type (e.g. EditorAppType_Markdown -> FileEditor, which
        // breaks OnLoadData's markdown language choice) and rebuild the view
        // hierarchy. A reload only needs the app to refresh its own state.
        if (app != nullptr)
        {
            app->OnFileReloaded(initParas);
        }
        UpdateTabelNameStatus(FALSE);
    }

    void EditorModel::ScheduleReloadRetry(int64_t windowMs)
    {
        const int64_t now = static_cast<int64_t>(GetTickCount64());
        if (0 == _reloadRetryDeadline)
        {
            _reloadRetryDeadline = now + windowMs;
        }

        _reloadPending = now < _reloadRetryDeadline;
        if (!_reloadPending)
        {
            _reloadRetryDeadline = 0;
            LOG(ERROR) << "ReloadFile: giving up, the file stayed unreadable. Path: " << GetFilePath();
        }
    }
    void EditorModel::UpdateStatusBar(int index)
    {
        if (EditorSI.GetAppMgr().IsForegroundApp(_editorView->_editorApp))
        {
            if (index & EditorAppStatusBar_Language)
            {
                element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_Language), GetLanguage());
            }
            if (index & EditorAppStatusBar_Encode)
            {
                ZwStringA strTmp = ZW_W2UTF(GetFileInfo().encodeName);
                int pos1 = (int)strTmp.find("(");
                int pos2 = (int)strTmp.find(")");

                strTmp = strTmp.substr(pos1 + 1, pos2 - pos1 - 1);
                element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_Encode), strTmp);
            }

            if (index & EditorAppStatusBar_FileSize)
            {
                ZwStringA strFileSize;
                double size = (double)GetFileSize();
                if (size < 1024)
                {
                    strFileSize.Format("%.0f B", size);
                }
                else if (size < 1024 * 1024)
                {
                    strFileSize.Format("%.2f KB", size / 1024.0);
                }
                else if (size < 1024 * 1024 * 1024)
                {
                    strFileSize.Format("%.2f MB", size / (1024.0 * 1024.0));
                }
                else
                {
                    strFileSize.Format("%.2f GB", size / (1024.0 * 1024.0 * 1024.0));
                }
                element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_FileSize), strFileSize);
            }

            if (index & EditorAppStatusBar_Enter)
            {
                if (GetSaveEnterMode())
                {
                    element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_Enter), ZW_W2UTF(GetSaveEnterMode()->name));
                }
            }

            if (index & EditorAppStatusBar_Tab)
            {
                ZwStringA strTmp;
                strTmp.Format("Tab:%d", _trait._tab_len);
                element_ui::StatusBar::CheckUpdateItemDisplayText(int_log2(EditorAppStatusBar_Tab), strTmp);
            }
        }
    }


    bool EditorModel::SaveToBuffer(PrettyBuffer& buffer)
    {
        editor_model::TextModel::SaveToBuffer(buffer);
        return true;
    }
}
