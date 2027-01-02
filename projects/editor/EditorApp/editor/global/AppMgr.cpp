#include "stdafx.h"
#include "AppMgr.h"
#include "elements/element/dialog.hpp"
#include <algorithm>

namespace editor_app {
    AppMgr::AppMgr()
    {
        //ZwEditorImpl::SingleInstance()._uiTimerTasks.PostTask(5000,TRUE,std::bind(&ZwAppViewAdmin::CheckFileModify, this));
    }

    void AppMgr::Reset()
    {
        _appViewList.clear();
    }

    void AppMgr::AddApp(BaseApp* editorApp)
    {
        if (editorApp != NULL) {
            _appViewList.insert(std::make_pair(editorApp->GetId(), editorApp));
        }
    }

    void AppMgr::UpdateSetting() 
    {
        for (auto it:_appViewList) {
            it.second->LoadSetting();
        }
        AppImpl::Singleton().GetView()->refresh();
    }

    BOOL AppMgr::CheckSwitchToFileView(const TCHAR *lpszFilePath)
    {
        BOOL bRet = FALSE;
        /*for (auto it:_appViewList)
        {
          ZwStringW filePath(it.second->_pModel->GetFilePath());
          if (!filePath.empty())
          {
            if (filePath.CompareNoCase(lpszFilePath) == 0)
            {
               ZwEditorImpl::SingleInstance()._editorClient->SetActiveTab(0,it.second->_pModel->_pApplication->GetTableId());
               bRet = TRUE;
               break;
            }
          }
        }*/

        return bRet;
    }

    BOOL AppMgr::UpdateViewFilePath(const TCHAR* lpszOldPath, const TCHAR* lpszNewPath)
    {
        BOOL bRet = FALSE;
        /*for (auto it:_appViewList) {
          ZwStringW filePath(it.second->_pModel->GetFilePath());
          if (!filePath.empty()) {
            if (filePath.CompareNoCase(lpszOldPath) == 0) {
              it.second->_pModel->SetFilePath(ZwStringW(lpszNewPath));
              bRet = TRUE;
              break;
            }
          }
        }*/

        return bRet;
    }

    //void AppMgr::SetCurAppView(BaseApp* editorApp, BOOL bSwitchTab)
    //{
    //    if (_curEditorApp != editorApp)
    //    {
    //        DEBUG_OUTPUT_POS
    //            /* if (bSwitchTab) ZwEditorImpl::SingleInstance()._editorClient->SetActiveTab(0,editorApp->_pModel->_pApplication->GetTableId());
    //             if (_curAppView)  _curAppView->OnBecomeBackground(TRUE);
    //             _curAppView = editorApp;
    //             _curAppView->_selection.InitSingelLineSearch();
    //             _curAppView->OnBecomeBackground(FALSE);
    //             _curAppView->_pModel->UpdateStatusBar();*/
    //    }
    //}

    int AppMgr::OnViewClose(BaseApp* editorApp)
    {
        int ret = 0;
        /*if (editorApp->_pModel->IsModified())
        {
          ExeClientCmdPara uData;
          uData.editApp = editorApp->_pModel->_pApplication;
          ret = ZwEditorImpl::SingleInstance()._editorClient->ExecuteClientCommand(EDITOR_CB_TYPE_FILE_SAVE_CHECK, uData);
          if (ZwEditor_SaveType_Save == ret || ZwEditor_SaveType_SaveAll == ret) {
            editorApp->_pModel->SaveToFile(NULL_STRW, FALSE);
          }
        }*/

        return ret;
    }

    void AppMgr::OnViewDestroy(BaseApp* editorApp)
    {
        //if (_curAppView == editorApp)
        //{
        //  _curAppView = NULL;
        //}

        ////ZwEditorLanguageMgr::SingleInstance()._tokenSync.OnViewClose(editorApp);
        //for (auto it =_appViewList.begin(); it != _appViewList.end(); it++)
        //{
        //  if (it->second == editorApp)
        //  {
        //    _appViewList.erase(it);
        //    break;
        //  }
        //}
    }

    BOOL AppMgr::SetCurrentViewByFilePath(const wchar_t* lpszPath, int gotoOccurPos)
    {
        BOOL bRet = FALSE;

        /* for (auto it:_appViewList)
         {
           ZwStringW filePath(it.second->_pModel->GetFilePath());
           if (filePath.CompareNoCase(lpszPath) == 0)
           {
             if (_curAppView != it.second)
             {
               ZwEditorImpl::SingleInstance()._editorClient->SetActiveTab(0,it.second->_pModel->_pApplication->GetTableId());
               SetCurAppView(it.second);
             }

             if (gotoOccurPos >= 0)
             {
               ZwPoint pt;
               if (ZwEditorSearchServiceImpl::GetViewSearch().GetPosInfoByOccurIndex(it.second, gotoOccurPos, pt))
               {
                 it.second->_selection.SetSingleLineSelecteRegion(pt,
                  it.second->_pModel->_searViewItem->_stringChLen, TRUE);
               }
             }

             bRet = TRUE;
             break;
           }
         }*/

        return bRet;
    }

    BOOL AppMgr::CloseViewByFilePath(const wchar_t* lpszPath)
    {
        BOOL bRet = FALSE;

        /*for (auto it:_appViewList)
        {
            ZwStringW filePath(it.second->_pModel->GetFilePath());
            if (filePath.CompareNoCase(lpszPath) == 0)
            {
                wchar_t buffer[1024];
                HWND hwnd = ::GetParent(*it.second);

                while (hwnd)
                {
                    GetWindowText(hwnd, buffer, 1024);
                    if (wcslen(buffer) > 0)
                    {
                        PostMessage(hwnd, WM_CLOSE, 0, 0);
                        break;
                    }
                    hwnd = ::GetParent(hwnd);
                }

                bRet = TRUE;
                break;
            }
        }*/

        return bRet;
    }

    BaseApp* AppMgr::FindApp(const std::string& uri)
    {
        for (auto it : _appViewList)
        {
            auto p = it.second->GetCmd(EditorAppGetCmd_URI);
            if (p.type() == typeid(std::string) && uri == std::any_cast<std::string>(p))
            {
                return it.second;
            }
        }

        return nullptr;
    }

    BaseApp* AppMgr::FindApp(int64_t id)
    {
        if (auto it = _appViewList.find(id); it != _appViewList.end())
        {
            return it->second;
        }

        return nullptr;
    }

    void AppMgr::CheckFileSaveOnExit(const std::function<void()>& exitClosure)
    {
        bool needCancel = false;
        bool allYes = false;
        bool allNo = false;
        
        for (auto it : _appViewList)
        {
            auto p = dynamic_cast<EditorApp*>(it.second);
            if (p && p->GetEditModel()->IsModified())
            {
                // Read the path from the model instead of GetCmd(): output/console/
                // search apps return no std::wstring for the file path, so any_cast
                // would throw and abort the whole save pass before text files run.
                std::wstring tilte = p->GetEditModel()->GetFilePath();
                if (tilte.empty())
                {
                    continue;
                }

                if (IsEditorTmpFilePath(tilte))
                {
                    p->GetEditModel()->SaveToFile(L"", FALSE);
                    continue;
                }

                if (allYes)
                {
                    p->GetEditModel()->SaveToFile(L"", FALSE);
                    continue;
                }

                if (allNo)
                {
                    continue;
                }

                std::string ss = PrettyRes_Format(PR_STR_DLG_UNSAVED_MODIFIED, { ZW_W2UTF(tilte) });
                basic_dialog::show_msg_box(*p->GetView(), button_yes | button_all_yes| button_no| button_all_no| button_cancel,
                  PR_STR(PR_STR_DLG_TITLE_SAVE), ss, [this, p, exitClosure,&needCancel,&allYes,&allNo](int64_t btn_id, std::string& text) {
                        if (btn_id == common_control_yes)
                        {
                           p->GetEditModel()->SaveToFile(L"", FALSE);
                        }
                        else if (btn_id == common_control_all_yes) {
                            p->GetEditModel()->SaveToFile(L"", FALSE);
                            allYes = true;
                        }
                        else if (btn_id == common_control_all_no) {
                            allNo = true;
                        }
                        else if (btn_id == common_control_no) {
                           
                        }
                        else /*if (btn_id == common_control_cancel)*/
                        {
                            needCancel = true;
                        }
                        TaskManager::Singleton().EndWaitMessageState();
                    });
                TaskManager::Singleton().WaitMessageHandled();
                if (needCancel)
                {
                    break;
                }
            }
        }

        if (!needCancel)
        {
          
            WINDOWPLACEMENT wp;
            wp.length = sizeof(WINDOWPLACEMENT);

            if (GetWindowPlacement(AppImpl::Singleton().GetMainWin(), &wp)) {
                std::string data(reinterpret_cast<const char*>(&wp), sizeof(WINDOWPLACEMENT));
                EditorAppDb::Singleton().AddProperty("window_place", data);
            }
            exitClosure();
        }
    }

    bool AppMgr::GetLastWindowPlacement(WINDOWPLACEMENT& wp)
    {
        std::string data = EditorAppDb::Singleton().GetProperty("window_place");
        if (data.length() == sizeof(WINDOWPLACEMENT)) {
            memcpy(&wp, data.data(), sizeof(WINDOWPLACEMENT));
            return true;
        }
        return false;
    }

    void AppMgr::CheckDeleteApp(int64_t id, const std::function<void(bool)>& cb)
    {
        EditorApp *editApp = FindEditorApp(id);
        if (editApp && editApp->GetEditModel()->IsModified()) {
            std::wstring tilte = editApp->GetEditModel()->GetFilePath();
            if (tilte.empty()) {
                // Output/console/search apps have no backing file to save.
                cb(true);
                return;
            }
            // Untitled documents (noname*.txt in the scratch folder) save
            // silently: the user never named the file, so there is nothing to
            // confirm.
            if (IsNoNameFilePath(tilte)) {
                editApp->GetEditModel()->SaveToFile(L"", FALSE);
                cb(true);
                return;
            }
            std::string ss = PrettyRes_Format(PR_STR_DLG_UNSAVED_MODIFIED, { ZW_W2UTF(tilte) });
            basic_dialog::show_msg_box(*editApp->GetView(), button_yes | button_no | button_cancel, PR_STR(PR_STR_DLG_TITLE_WARNING),
                ss,
                [editApp, cb](int64_t btn_id, std::string &text) {
                    if (btn_id == common_control_yes) {
                        editApp->GetEditModel()->SaveToFile(L"", FALSE);
                    }
                    cb(btn_id != common_control_cancel);
                    TaskManager::Singleton().EndWaitMessageState();
                });
            TaskManager::Singleton().WaitMessageHandled();
        }
        else {
            cb(true);
        }
    }

    bool AppMgr::DeleteApp(int64_t id)
    {
        if (auto it = _appViewList.find(id); it != _appViewList.end())
        {
            delete it->second;
            _appViewList.erase(it);
            return true;
        }
        return false;
    }

    EditorApp* AppMgr::FindEditorApp(int64_t id)
    {
        auto p = FindApp(id);
        return dynamic_cast<EditorApp*>(p);
    }

    void AppMgr::OnIdle(int64_t idleCnt)
    {
        for (auto it : _appViewList)
        {
            it.second->OnIdle(idleCnt);
        }
        CheckFileModify();
    }

    std::vector<std::string> AppMgr::GetAllAppURI()
    {
        std::vector<BaseApp*> apps;
        for (auto it : _appViewList) {
            auto uri = it.second->GetCmd(EditorAppGetCmd_URI);
            if (uri.type() == typeid(std::string)) {
                auto strUri = std::any_cast<std::string>(uri);
                if (!strUri.empty())
                {
                    apps.push_back(it.second);
                }
            }
        }

        std::sort(apps.begin(), apps.end(), [](BaseApp* a, BaseApp* b) {
            return a->GetLastActiveTime() > b->GetLastActiveTime();
        });

        std::vector<std::string> ret;
        for (auto app : apps) {
            ret.push_back(std::any_cast<std::string>(app->GetCmd(EditorAppGetCmd_URI)));
        }
        return ret;
    }

    BaseApp* AppMgr::GetSpecialEditApp(int appType)
    {
        BaseApp* ret = nullptr;

        IterateALlEditorApp([appType, &ret](BaseApp* app) {
            if (app->GetAppType() == appType)
            {
                ret = app;
                return false;
            }
            return true;
            });

        return ret;
    }

    int AppMgr::OnFileModify(EditorModel* pModel, int reloadOption)
    {
        BOOL bNeedReload = FALSE;
        int  ret = reloadOption;

        /*if (!pModel->IsModified()) {
          bNeedReload = TRUE;
        }
        if ( ZwEditor_SaveType_SaveAll == ret) {
          bNeedReload = TRUE;
        }

        if (!bNeedReload && ZwEditor_SaveType_NoSaveAll != ret) {
          ExeClientCmdPara uData;
          uData.editApp = pModel->_pApplication;
          int ret = ZwEditorImpl::SingleInstance()._editorClient->ExecuteClientCommand(EDITOR_CB_TYPE_FILE_MODIFY_CHECK, uData);
          if (ZwEditor_SaveType_Save == ret || ZwEditor_SaveType_SaveAll == ret) {
            bNeedReload = TRUE;
          }
        }

        if (bNeedReload) {
          pModel->ReloadFile();
        } else {
          pModel->GetStatus().SetStatus(ZwModel_Attri_IgnoreExternalModify);
        }*/

        return ret;
    }


    int AppMgr::CheckSaveOnExitApp()
    {
        int  ret = 0;

        /*for (auto it:_appViewList)
        {
          ZwEditorModel *pModel = it.second->_pModel;
          if (pModel->IsModified() && !pModel->GetStatus().GetStatus(ZwModel_Attri_NEW_TMPFILE) )
          {
            if (ZwEditor_SaveType_SaveAll != ret) {
              ExeClientCmdPara uData;
              uData.editApp = pModel->_pApplication;
              ret = ZwEditorImpl::SingleInstance()._editorClient->ExecuteClientCommand(EDITOR_CB_TYPE_FILE_SAVE_CHECK, uData);
            }

            if(ZwEditor_SaveType_NoSaveAll == ret || ZwEditor_SaveType_Cancel == ret)
              break;
          }

          if (ZwEditor_SaveType_SaveAll == ret || ZwEditor_SaveType_Save == ret)
          {
            pModel->SaveToFile(L"", FALSE);
          }
        }*/

        return ret;
    }

    int AppMgr::CheckFileModify()
    {
        if (GetTickCount64() - _lastCheckModfyTime < 5000)
        {
            return -1;
        }
        if (ZwBaseGetGlobalData()->GetAppActiveKeelTime() > 3000)
        {
            InvokeParas notifyParas;
            for (auto it : _appViewList) {
                if (ZwBaseGetGlobalData()->IsShowPopWindow())
                {
                    break;
                }
                notifyParas.iv = it.second->Invoke(EditorAppCmd_CheckFileModify, notifyParas);
            }
            _lastCheckModfyTime = GetTickCount64();
        }
        return 0;
    }

    void AppMgr::OnChangeTheme()
    {
        // ThemeManager rebuilt its Styles, so every view must re-resolve its
        // cached Style* (and repaint) before the old one dangles.
        for (auto& it : _appViewList) {
            if (it.second != nullptr) {
                it.second->OnThemeChanged();
            }
        }
    }

    void AppMgr::ClearSearchInfo(int searchIndex)
    {
        if (searchIndex < 0) return;
        /* for (auto it:_appViewList) {
           ZwSearchViewItem* searViewItem = it.second->_pModel->_searViewItem.get();
           if (searViewItem != nullptr && searViewItem->_searchIndex == searchIndex) {
             if (it.second == GetCurView())
             {
               it.second->InvalidFull(FALSE);
             }
             it.second->_pModel->_searViewItem.reset();
           }
         }*/
    }

    void AppMgr::SaveAll()
    {
        /* for (auto it:_appViewList)  {
           it.second->_pModel->SaveToFile(nullptr);
         }*/
    }

    void AppMgr::IterateALlEditorApp(const std::function<bool(BaseApp*)>& cb)
    {
        for (auto it : _appViewList) {
            if (!cb(it.second))
            {
                break;
            }
        }
    }
}
