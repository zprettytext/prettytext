#include "stdafx.h"
#include "FileSearchApp.h"
#include <elements/element/loading_animation.hpp>
#include "chromium/base/strings/string_util.h"
#include "FileContentSearchApp.h"

namespace editor_app
{

FileSearchApp::FileSearchApp(view *_view) : BaseApp(_view)
{
    _searchView = std::make_unique<FileSearchView>();
    _listData   = std::make_unique<element_ui::ListData>();
    _listView   =  new element_ui::ListView(_listData.get());
    _listData->SetListView(_listView);
    _listView->SetListData(_listData.get());

    std::vector<element_ui::ListHeaderItem> heads;
    heads.push_back({45.f, PR_STR(PR_STR_LIST_NAME), true, 1000.f});
    heads.push_back({20.f, PR_STR(PR_STR_LIST_SIZE), true, 120.f});
    heads.push_back({35.f, PR_STR(PR_STR_LIST_MODIFY_TIME), true, 125.f});
    _listData->SetHeads(heads);
    _fileFinder._findCallback = std::bind(&FileSearchApp::FindFileCallBack, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3);
    _listView->SetListViewClient(this);
}

FileSearchApp::~FileSearchApp()
{
    _fileFinder.SetExitFlag(TRUE);
}

void FileSearchApp::InitView(element &parent)
{
  _searchView->make_controls(parent, *GetView(), _listView);


  GetView()->RegisterEventHandler(element_click, _searchView->_fileTypeSelectBtnId,
      [this](const event_para &p, event_out_para &, bool &h) mutable {
          std::map<std::string, std::string> fileTypes;

          auto ele = GetView()->FindControl(_searchView->_fileTypeSelectBtnId);
          if (EditorApp_GetAllFileTypes(fileTypes)) {
            std::vector<std::string> items;
            for (auto &it : fileTypes) {
              items.push_back(it.second);
            }
            basic_menu::show_text_menu(*GetView(), common_control_menulist, items, ele->get_region().bottom_left(), EditorAppControlId_SearchFileTypeFilter,false,250.f);
          }
          h = true;
      });

  GetView()->RegisterEventHandler(element_click, EditorAppBtn_FileSearch,
      [this](const event_para &p, event_out_para &, bool &h) mutable {
         
          OnClickSearch(p);
         
          h = true;
      });

  GetView()->RegisterEventHandler(element_click, EditorAppBtn_OpenFolder,
      [this](const event_para &p, event_out_para &, bool &h) mutable {
          std::string path;
          GetView()->GetControlValue(EditorAppControlId_SearchPath, path);

          std::wstring newPath = ZW_UTF2W(path);
          if (ZwSelectFolder(newPath))
          {
              GetView()->SetControlValue(EditorAppControlId_SearchPath, ZW_W2UTF(newPath));
          }
          h = true;
      });
}



void FileSearchApp::OnIdle(int64_t idleCnt)
{
    PullSearchCacheBuffer();
}

void FileSearchApp::PullSearchCacheBuffer()
{
    if (!_isInSearch) {
        return;
    }

    if (_filePathCache != nullptr && !_filePathCache->IsEmpty()) {
        char *buffer  = nullptr;
        int bufferLen = 0;
        while (_filePathCache->GetBlock(&buffer, &bufferLen)) {
            _listData->AddItem((search_file_info_item *)buffer, bufferLen);
            _filePathCache->FreeBlock(bufferLen);
        }
        GetView()->refresh();
    }
}

void FileSearchApp::OnViewReady()
{
    GetView()->SetControlValue(EditorAppControlId_SearchFileNameFilter,
        EditorAppDb::Singleton().GetPropertyNewestValue(PRETTYCACHE_SEARCHAPP_FILE_FILTER));
    GetView()->SetControlValue(EditorAppControlId_SearchPath,
        EditorAppDb::Singleton().GetPropertyNewestValue(PRETTYCACHE_SEARCHAPP_PATH));

    GetView()->SetControlValue(EditorAppControlId_SearchFileTypeFilter,
        EditorAppDb::Singleton().GetPropertyNewestValue(PRETTYCACHE_SEARCHAPP_FILE_TYPE));
    GetView()->SetControlValue(EditorAppControlId_SearchFileContent,
        EditorAppDb::Singleton().GetPropertyNewestValue(PRETTYCACHE_SEARCHAPP_FILE_CONTENT));

    GetView()->SetControlName(EditorAppControlId_SearchFileNameFilter, "editNameFilter");
    GetView()->SetControlName(EditorAppControlId_SearchPath, "editFolder");
    GetView()->SetControlName(EditorAppControlId_SearchFileTypeFilter, "editTypeFilter");
    GetView()->SetControlName(EditorAppControlId_SearchFileContent, "contentFilter");

    GetView()->RegisterEventHandler(get_menu_items, 0,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            std::vector<std::string> vect;
            if (p.event_src_id == EditorAppControlId_SearchFileTypeFilter) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_SEARCHAPP_FILE_TYPE);
            } else if (p.event_src_id == EditorAppControlId_SearchFileNameFilter) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_SEARCHAPP_FILE_FILTER);
            } else if (p.event_src_id == EditorAppControlId_SearchPath) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_SEARCHAPP_PATH);
            } else if (p.event_src_id == EditorAppControlId_SearchFileContent) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_SEARCHAPP_FILE_CONTENT);
            } else if (p.event_src_id == EditorAppControlId_ViewSearch) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_VIEW_SEARCH_TEXT);
            }
            else if (p.event_src_id == EditorAppControlId_NoteSearch) {
                vect = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_NOTEAPP_CONTENT_FILTER);
            }

            if (!vect.empty()) {
                o.custom_out_paras.emplace_back(vect);
                h = true;
            }
        });
}

intptr_t FileSearchApp::FindFileCallBack(std::wstring &path, WIN32_FIND_DATA *pData, int curFileNumber)
{
    int len = 0;

    if (pData) {
        int count = 0;
        BOOL find = TRUE;
        if (_isFileContentSearch) {
            if (!_filterPaths.empty()) {
                ZwStringW strFullPath(path);
                strFullPath.append(pData->cFileName);
                find = FALSE;
                for (auto &var : _filterPaths) {
                    if (strFullPath.find(var.c_str()) != std::wstring::npos) {
                        find = TRUE;
                        break;
                    }
                }
            }

            if (find && _isFileContentSearch) {
                auto app = dynamic_cast<editor_app::FileContentSearchApp *>(
                    editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
                if (nullptr != app) {
                    count = app->OnFindFile(path, *pData);
                }
                if (count <= 0) {
                    find = FALSE;
                }
            }
        }
        if (find) {
            _searchFileCount++;
            _searchResultCount += count;
            ZwStringW strFullPath(path);
            strFullPath.append(pData->cFileName);
            // OnFindFile(pData, count, &strFullPath);

            char buffer[8192];
            int itemLen = sizeof(search_file_info_item) + sizeof(wchar_t) * (strFullPath.GetLength() + 1);
            if (itemLen < sizeof(buffer)) {
                auto *searchItem = (search_file_info_item *)buffer;
                wcsncpy_s(searchItem->_path, 8192, strFullPath.GetBuffer(), strFullPath.GetLength() + 1);
                searchItem->_find_count  = count;
                searchItem->_file_size   = pData->nFileSizeLow;
                searchItem->_fileNameOffset = (int)(PathFindFileName(searchItem->_path) - searchItem->_path);
                FileTimeToLocalFileTime(&pData->ftLastWriteTime, &searchItem->_modify_time);
                while (!_filePathCache->WriteBlock((char *)searchItem, itemLen) /*&& !base::App::exitApp*/) {
                    Sleep(15);
                }
            }
        }

        static unsigned lastTick = 0;
        unsigned now             = GetTickCount();

        if (now - lastTick > 50) {
            static TCHAR _lpszCurSearchPath[4096] = {0};
            wcscpy_s(_lpszCurSearchPath, 4096, path.c_str());
            wcscat_s(_lpszCurSearchPath, 4096, pData->cFileName);

            /* base::App::GetInstance()->PostTaskToUIThread([this]() {
               CMainFrame* pMainFrame = (CMainFrame*)AfxGetMainWnd();
               if (pMainFrame)
               {
                 pMainFrame->SetStatusBarText(EDITOR_STATUS_SHOWINFO, _lpszCurSearchPath +
               _fileSeachListAppView._curSearchPath.length() + 1);
               }
               });*/

            lastTick = now;
        }
    }

    return 0;
}

bool FileSearchApp::Create(const EditorAppInitParas &paras)
{
    SetAppType(paras._appType);
    return true;
}

bool FileSearchApp::OnClickSearch(const event_para &p)
{
    if (_isInSearch) {
        _fileFinder.SetExitFlag(TRUE);
        return true;
    }
    FileSearchParas paras;
    _listData->Reset();
    _searchView->GetSearchParas(*GetView(), paras);
    _isFileContentSearch   = false;
    _searchFileCount   = 0;
    _searchResultCount = 0;

    ZwStringW _fileNameFilter       = ZW_UTF2W(paras.fileNameFilter);
    ZwStringW _strFileContentFilter = ZW_UTF2W(paras.contentFilter);
    ZwStringW _searchPath           = ZW_UTF2W(paras.folder);
    ZwStringW _strFileTypeFilter    = ZW_UTF2W(paras.fileTypeFilter);

    _fileNameFilter.Trim();
    _strFileContentFilter.Trim();
    _searchPath.Trim();
    _strFileTypeFilter.Trim();

    if (!PathIsDirectory(_searchPath.GetBuffer())) {
        // GetPrettyEditorService()->ShowToolTip(L"Invalid Search Path", GetHWND(), 1000);
        infotip::show(*_view, _searchView->RootElement()->get_region().center(), PR_STR(PR_STR_MSG_INVALID_PATH));
        return false;
    }

    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_SEARCHAPP_FILE_TYPE, paras.fileTypeFilter.empty()?" ": paras.fileTypeFilter);
    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_SEARCHAPP_FILE_FILTER, paras.fileNameFilter.empty() ? " " : paras.fileNameFilter);
    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_SEARCHAPP_FILE_CONTENT, paras.contentFilter.empty() ? " " : paras.contentFilter);
    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_SEARCHAPP_PATH, paras.folder.empty() ? " " : paras.folder);

    if (!paras.isNameSearch && paras.contentFilter.empty()) {
        // GetPrettyEditorService()->ShowToolTip(L"Please input search content", GetHWND(), 2000);
        infotip::show(*_view, _searchView->RootElement()->get_region().center(), PR_STR(PR_STR_MSG_SEARCH_CONTENT_NULL));
        return false;
    }

    _fileFinder.Reset();
    if (paras.isSkipGit) {
        _fileFinder._statusSearch.SetStatus(FILE_FIND_STATUS_IGNORE_SVNGITHG);
    }

    _filterPaths.clear();

    /* _fileSeachListAppView._curSearchPath = fileFindPara.path;
     _fileSeachListAppView.Reset();*/

    /* _LastOutTextTime = GetTickCount();
     gifLoading->SetVisible();
     btSearch->SetText(L"Stopֹ");*/

    _isInSearch = true;

    _fileFinder._fileTypeFilter.SetFileTypeFilter(_strFileTypeFilter.c_str());
    _fileFinder.AddDir(_searchPath.c_str());
    _fileFinder.SetFileNameFilter(_fileNameFilter.c_str());
    _isFileContentSearch = false;

   
    auto app = dynamic_cast<editor_app::FileContentSearchApp *>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
    if (nullptr != app) {
        app->Clear(); //clear prev search result
    }
    if (!paras.isNameSearch) {
        event_para ep(EditorAppNotify_SetBottomTabViewSelectItem, 0,  0, 0);
        GetView()->notify(ep);

        _isFileContentSearch = true;
        if (nullptr != app) {
            app->SetSearchParas(paras);
        }
        // GetZwEditorSearchService()->StartFileContentSearch(fileFindPara);
        // pMainFrame->m_wndOutput.SetActiveTab(0);
    }

    _searchView->StartSearch();

    _filePathCache  = std::make_unique<ZwBlockBuffer>(ZWSIZE_MB * 2);
    _fileSearchTask = std::async(std::launch::async, [this]() {
        _fileFinder.DoFind();
        TaskManager::Singleton().PostUITask([this] { OnSearchEnd(); });
        return 0;
    });
    _view->refresh();
    return true;
}

void FileSearchApp::DrawListItem(context const &ctx, int column, rect rc, const element_ui::ListItemBase *item)
{
    auto searchItem = (search_file_info_item *)item;
    ctx.canvas.SetColor(rgba(190, 190, 190, 255));
    if (0 == column) {
        rc.left += 2.f;
        std::string text = ZW_W2UTF(searchItem->_path + searchItem->_fileNameOffset);
        if (_isFileContentSearch)
        {
            text += "(";
            text += std::to_string(searchItem->_find_count);
            text += ")";
        }
        ctx.canvas.FillText(text.c_str(), rc,align::middle | align::left | align::shorter);
    } else if (1 == column) {
        rc.left += 3.f;
        auto bytes = base::FormatBytesUnlocalized(searchItem->_file_size);
        ctx.canvas.FillText(ZW_W2UTF(bytes).c_str(), rc, align::middle | align::left | align::shorter);
    }
    else if (2 == column) {
        SYSTEMTIME st = {0};
        FileTimeToSystemTime(&searchItem->_modify_time, &st);
        char buffer[128] = {};
        sprintf(buffer, "%4d/%02d/%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour,
            st.wMinute);
        rc.left += 3.f;
        ctx.canvas.FillText(buffer, rc, align::middle | align::left | align::shorter);
    }
}

void FileSearchApp::OnNotify(const event_para& p, element_ui::ListItemBase *item)
{
    auto searchItem = (search_file_info_item *)item;
    std::string path = ZW_W2UTF(searchItem->_path);

    if (p.event_code == EuiListViewNotify_LButtonDoubleClick)
    {
        GetView()->PostTask([this, path]() {
            event_para ep(EditorAppNotify_OpenFile, 0, _isFileContentSearch ? 0 : -1);
            ep.text = path;
            GetView()->notify(ep);
        });
    } 
    else if (p.event_code == EuiListViewNotify_RButtonClick) {
        /*auto popMenu = element_ui::CommonUI::GetInstance().InitPopContextMenu();
        popMenu->add_menu_item(share(menu_item(0, PR_STR(PR_STR_COMMON_OPEN))));
        popMenu->add_menu_item(share(menu_item(1, PR_STR(PR_STR_COMMON_OPEN_IN_EXPLORER))));
        popMenu->add_menu_item(share(menu_item(2, PR_STR(PR_STR_COMMON_COPY_PATH))));
        popMenu->show_menu(*p.ctx, p.pt, 0.f, [this, path](const event_para &p) {
            switch (p.event_code) {
            case 0: {
                GetView()->PostTask([this, path]() {
                    event_para ep(EditorAppNotify_OpenFile, 0, _isFileContentSearch ? 0 : -1);
                    ep.text = path;
                    GetView()->notify(ep);
                });
                break;
            }
            case 1:
            {
                auto filePath = ZW_UTF2W(path);
                filePath      = FormatPathW(filePath, '\\');
                OpenFolderAndSelectFile(filePath.c_str());
            }
            case 2: {
                auto filePath = ZW_UTF2W(path);
                ZwClipBoard clipBoard(_view->GetHostWindow());
                clipBoard.CopyToClipBoard(filePath.c_str(), filePath.length());
            }
            }
        });*/
    }
}

std::string FileSearchApp::GetToottipText(int column, const element_ui::ListItemBase *item)
{
    if (nullptr == item)
    {
        return {};
    }

    auto searchItem = (search_file_info_item *)item;
    if (0 == column) {
        return  ZW_W2UTF(searchItem->_path);
    }
    return {};
}

void FileSearchApp::OnSearchEnd()
{
    _searchView->StopSearch();
    PullSearchCacheBuffer();
    _isInSearch = false;
    ZwStringA text;
    text.Format("find %d files", _searchFileCount);
    if (_isFileContentSearch)
    {
        ZwStringA textC;
        textC.Format(" with %d occurs", _searchResultCount);
        text += textC;
    }

    auto app = dynamic_cast<editor_app::FileContentSearchApp*>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
    if (nullptr != app) {
        app->EndInputFilePath();
    }
    infotip::show(*_view, _searchView->RootElement()->get_region().center(), text);
    element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info, "Ready");
}

int FileSearchApp::CompareItem(int column, const element_ui::ListItemBase* item1, const element_ui::ListItemBase* item2)
{
    auto p1 = (search_file_info_item*)item1;
    auto p2 = (search_file_info_item*)item2;

    if (column == 0)
    {
        return _wcsicmp(p1->_path + p1->_fileNameOffset, p2->_path + p2->_fileNameOffset);
    }
    else if (column == 1)
    {
        if (p1->_file_size > p2->_file_size) return 1;
        else if (p1->_file_size < p2->_file_size) return -1;
        else
            return 0;
    }
    else if (column == 2)
    {
        return CompareFileTime(&p1->_modify_time, &p2->_modify_time);
    }
    return 0;
}

} // namespace editor_app
