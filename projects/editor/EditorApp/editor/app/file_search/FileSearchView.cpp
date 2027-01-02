#include "stdafx.h"
#include "FileSearchView.h"
#include <elements/element/loading_animation.hpp>
#include "PrettyUtils/base/common/ProcessHelper.h"

using namespace cycfi::elements;

namespace editor_app {
    int FileSearchViewRoot::get_event_ability()
    {
        return element::get_event_ability() | element::event_drop;
    }

    void FileSearchViewRoot::set_cmd(set_cmd_id cmd, std::any data)
    {
        if (set_cmd_id::visiable == cmd) {
            bool isVisible = std::any_cast<bool>(data);
            if (isVisible) {
                start_loading_animation();
            }
            else {
                stop_loading_animation();
            }
            return;
        }
        return element::set_cmd(cmd, data);
    }

    void FileSearchViewRoot::notify(const event_para &ep, event_out_para &eop)
    {
        if (ep.event_code == drag_enter) {
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == drag_over) {
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == drag_leave) {
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == notify_code::drop) {
            eop.return_code = element_ret_success;

            std::vector<std::wstring> filePaths;
            auto info     = (Win32DragDropParams *)ep.point;
            auto pDataObj = (IDataObject *)info->pDataObj;
            FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
            STGMEDIUM stg;
            if (SUCCEEDED(pDataObj->GetData(&fmt, &stg))) {
                HDROP hDropCode = (HDROP)stg.hGlobal;
                auto fileCount  = DragQueryFile(hDropCode, 0xFFFFFFFF, NULL, 0);

                for (int i = 0; i < fileCount; ++i) {
                    wchar_t filePath[MAX_PATH * 2];
                    DragQueryFile(hDropCode, i, filePath, MAX_PATH * 2);
                    filePaths.push_back(filePath);
                }
            }

            if (filePaths.size() == 1)
            {
                auto _view = get_view();
                std::wstring path = filePaths[0];
                if (DirectoryExistsW(path))
                {
                    std::string text = ZW_W2UTF(path);
                    _view->SetControlValue(EditorAppControlId_SearchPath, text);
                }
                else
                {
                    std::wstring ext = ExtractExtensionsW(path);
                    bool isArchive = false;
                    
                    // Check for common archive formats supported by 7z.exe
                    if (_wcsicmp(ext.c_str(), L".zip") == 0 ||
                        _wcsicmp(ext.c_str(), L".7z") == 0 ||
                        _wcsicmp(ext.c_str(), L".rar") == 0 ||
                        _wcsicmp(ext.c_str(), L".tar") == 0 ||
                        _wcsicmp(ext.c_str(), L".gz") == 0 ||
                        _wcsicmp(ext.c_str(), L".bz2") == 0 ||
                        _wcsicmp(ext.c_str(), L".xz") == 0 ||
                        _wcsicmp(ext.c_str(), L".tgz") == 0 ||
                        _wcsicmp(ext.c_str(), L".tbz2") == 0 ||
                        _wcsicmp(ext.c_str(), L".tar.bz2") == 0 ||
                        _wcsicmp(ext.c_str(), L".tar.xz") == 0)
                    {
                        isArchive = true;
                    }
                    
                    // Special check for .tar.gz (double extension)
                    if (!isArchive && path.length() > 7)
                    {
                        std::wstring lastPart = path.substr(path.length() - 7);
                        if (_wcsicmp(lastPart.c_str(), L".tar.gz") == 0)
                        {
                            isArchive = true;
                        }
                    }

                    if (isArchive)
                    {
                        loading_animation::show(*_view, get_region().center(),false);
                        std::wstring tempPath = IncludeTrailingPathDelimiterW(GetTempsPath()) + L"prettytext-" + GetGuid().substr(0,8) + L"\\";
                        auto v = get_view();

                        TaskManager::Singleton().PostWorkerTask([path, tempPath, v]() {
                            ForceDirectoryW(tempPath);
                            ProcessHelper process;
                            std::wstring cmd = L"\"" + GetExecPath() + L"7z.exe\" x \"";
                            cmd += path;
                            cmd += L"\" -o\"";
                            cmd += tempPath;
                            cmd += L"\" -y";

                            process.SetCommand(cmd.c_str());
                            std::string errorText;
                            std::string outText;
                            int exitCode = process.CreateChildProcessGetStdOutAndStdError(outText, errorText);

                            TaskManager::Singleton().PostUITask([v, tempPath, exitCode] {
                                if (exitCode == 0)
                                {
                                    std::string text = ZW_W2UTF(tempPath);
                                    v->SetControlValue(EditorAppControlId_SearchPath, text);
                                }
                                loading_animation::hide(*v);
                            });
                        });
                    }
                }
            }

            return;
        }
        element::notify(ep, eop);
    }

    element* FileSearchViewRoot::hit_test(context const& ctx, const point& p, int event_type)
    {
        return element::hit_test(ctx, p, event_type);
    }

    int FileSearchViewRoot::mouse_interact() const
    {
       return cycfi::elements::mouse_click;
    }

    void FileSearchViewRoot::start_loading_animation() 
    {
        if (!_loading || nullptr != _loadingAnimation)
        {
            return;
        }

        TaskManager::Singleton().PostUITask([this]() {
            if (_loading) {
                auto view_        = get_view();
                _loadingAnimation = std::make_unique<loading_animation>(view_, false);
                _loadingAnimation->owner_id(GetId());
                _loadingAnimation->show(get_region().center());
            }
        });
    }

    void FileSearchViewRoot::stop_loading_animation() 
    {
        if (nullptr == _loadingAnimation)
        {
            return;
        }

        TaskManager::Singleton().PostUITask([this]() {
            if (_loadingAnimation) {
                _loadingAnimation->remove_layer();
                _loadingAnimation.reset(nullptr);
            }
        });
    }

    void FileSearchViewRoot::set_region(const rect & area)
    {
      v_layout::set_region(area);
      if (_loadingAnimation)
      {
          _loadingAnimation->adjust_offset();
      }
    }

    bool FileSearchView::GetSearchParas(view& view_, FileSearchParas& paras)
    {
      view_.GetControlValue(_checkboxCaseId, paras.isCase);
      view_.GetControlValue(_checkSkipGitId, paras.isSkipGit);
      view_.GetControlValue(_checkWordId, paras.isWordBolder);
      view_.GetControlValue(_checkSkipBinId, paras.isSkipBin);

      view_.GetControlValue(_optionNameSearchId, paras.isNameSearch);

      view_.GetControlValue(EditorAppControlId_SearchFileTypeFilter, paras.fileTypeFilter);
      view_.GetControlValue(EditorAppControlId_SearchFileNameFilter, paras.fileNameFilter);
      view_.GetControlValue(EditorAppControlId_SearchPath, paras.folder);
      view_.GetControlValue(EditorAppControlId_SearchFileContent, paras.contentFilter);

      return true;
    }

    int FileSearchView::make_controls(element& parent,view& view_,element_ui::ListView *listView)
    {
      _rootElement = new FileSearchViewRoot();
      _rootElement->flexShrink(1.0f);
      parent.addChild(RootElement());

      auto radio_button1
        = new  radio_button_styler(PR_STR(PR_STR_SEARCH_NAME_SEARCH));
      auto radio_button2
        = new radio_button_styler(PR_STR(PR_STR_SEARCH_CONTENT_SEARCH));

      _optionNameSearchId = radio_button1->GetId();
      radio_button1->select(true);
      radio_button1->width({50, YGUnitPercent});
      auto vl = new h_layout;
      vl->marginRight(5.f).marginTop(8.f).marginBottom(8.f);
      vl->addChild(radio_button1).addChild(radio_button2);
      RootElement()->addChild(vl);

      auto fileSelectBtn = new icon_button_styler(icons::menu, 1.2f, rgba(0, 0, 0, 0));
      _fileTypeSelectBtnId = fileSelectBtn->GetId();

      auto aa = new element_ui::dropdown_editbox(EditorAppControlId_SearchFileTypeFilter);
      aa->width({ 70, YGUnitPercent });
      auto vl2 = new h_layout;
      vl2->marginLeft(10.f).marginRight(5.f).marginBottom(8.f);
      aa->init_view(vl2, PR_STR(PR_STR_SEARCH_FILE_TYPE_FILTERS));
      vl2->addChild(fileSelectBtn);
      RootElement()->addChild(vl2);

      auto vl3 = new h_layout;
      auto bb = new element_ui::dropdown_editbox(EditorAppControlId_SearchFileNameFilter);
      bb->init_view(vl3, PR_STR(PR_STR_SEARCH_FILE_NAME_FILTER));
      vl3->marginLeft(10.f).marginRight(5.f).marginBottom(8.f);
      RootElement()->addChild(vl3);

      auto searchFolder = new icon_button_styler(icons::folder_open_empty, 1.2f, rgba(0, 0, 0, 0));
      searchFolder->set_id(EditorAppBtn_OpenFolder);
      auto vl4 = new h_layout;
      auto cc = new element_ui::dropdown_editbox(EditorAppControlId_SearchPath);
      cc->init_view(vl4, PR_STR(PR_STR_SEARCH_FOLDER));
      vl4->marginLeft(10.f).marginRight(5.f).marginBottom(8.f);
      vl4->addChild(searchFolder);
      RootElement()->addChild(vl4);

      auto searchBtn = new icon_button_styler(icons::magnifying_glass, 1.2f, rgba(0, 0, 0, 0));
      searchBtn->set_id(EditorAppBtn_FileSearch);

      auto dd = new element_ui::dropdown_editbox(EditorAppControlId_SearchFileContent);
      dd->width({70, YGUnitPercent});
      auto vl5 = new h_layout;
      vl5->marginLeft(10.f).marginRight(5.f).marginBottom(8.f);
      dd->init_view(vl5, PR_STR(PR_STR_SEARCH_CONTENT_FILTER));
      vl5->addChild(searchBtn);
      RootElement()->addChild(vl5);

      auto check_box1 = new check_box_styler(PR_STR(PR_STR_SEARCH_CASE_SENSITIVE));
      auto check_box2 = new check_box_styler(PR_STR(PR_STR_SEARCH_SKIP_GIT));
      auto check_box3 = new check_box_styler(PR_STR(PR_STR_SEARCH_WORD_BORDER));
      auto check_box4 = new check_box_styler(PR_STR(PR_STR_SEARCH_SKIP_BINARY));
     
      _checkboxCaseId = check_box1->GetId();
      _checkSkipGitId = check_box2->GetId();
      _checkWordId    = check_box3->GetId();
      _checkSkipBinId = check_box4->GetId();

      check_box1->select(false);
      check_box2->select(true);
      check_box3->select(false);
      check_box4->select(true);

      check_box1->width({ 50, YGUnitPercent });
      check_box3->width({ 50, YGUnitPercent });

      auto line1             = new h_layout;
      line1->marginRight(5.f).marginBottom(8.f);
      line1->addChild(check_box1).addChild(check_box2);
     
      auto line2             = new h_layout;
      line2->marginRight(5.f).marginBottom(8.f);
      line2->addChild(check_box3).addChild(check_box4);
      
      auto vlx = new v_layout;
      vlx->addChild(line1).addChild(line2);
      RootElement()->addChild(vlx);

      listView->InitView(*RootElement());
      return 0;
    }

    void FileSearchView::StartSearch()
    {
        if (nullptr != _rootElement)
        {
            auto btn = _rootElement->get_view()->FindControl(EditorAppBtn_FileSearch);
            if (nullptr != btn)
            {
                btn->set_cmd(set_cmd_id::icon_id,(uint32_t)icons::stop);
            }

            _rootElement->SetLoading(true);
            _rootElement->start_loading_animation();
        }
        
    }

    void FileSearchView::StopSearch()
    {
        if (nullptr != _rootElement)
        {
            auto btn = _rootElement->get_view()->FindControl(EditorAppBtn_FileSearch);
            if (nullptr != btn) {
                btn->set_cmd(set_cmd_id::icon_id, (uint32_t)icons::magnifying_glass);
            }

            _rootElement->SetLoading(false);
            _rootElement->stop_loading_animation();
        }
    }
}
