#include "stdafx.h"
#include "AppImpl.h"
#include "EditorApp/editor/app/file_tree/FileDirTreeApp.h"
#include "EditorApp/editor/app/file_search/FileSearchApp.h"
#include "EditorApp/editor/app/file_search/FileContentSearchApp.h"
#include "EditorApp/editor/app/search/ViewSearchApp.h"
#include "EditorApp/editor/app/cmd/CmdApp.h"
#include "EditorApp/editor/app/notebook/NotebookApp.h"
#include "EditorApp/editor/app/apps/AppsApp.h"
#include "EditorApp/editor/app/apps/web/WebApp.h"
#include "EditorApp/editor/app/setting/SettingApp.h"
#include "EditorApp/editor/app/common/CloudStorageFactory.h"
#include "EditorApp/editor/app/markdown/MarkdownApp.h"
#include "EditorApp/editor/app/explorer/ExplorerApp.h"
#include "EditorApp/editor/app/explorer/ExplorerSideBarApp.h"
#include "EditorApp/editor/app/image/ImageApp.h"
#include "EditorApp/editor/app/home/HomeApp.h"
#include "EditorApp/editor/global/EditorStatusBar.h"
#include "EditorApp/editor/global/TaskbarBadge.h"
#include "EditorApp/editor/global/EditorHelper.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include "PrettyUtils/base/common/ZwMiniDump.h"
#include "EditorApp/editor/draw/ChromeTheme.h"

namespace editor_app {
  namespace {
    void Init_File()
    {
      auto path = GetAppDataFolderPath() + L"\\setting\\setting_new.json";
      if (PathFileExists(path.c_str())) {
        return;
      }
      GetAppDataFolderSubPath(L"notebook",true);
      GetAppDataFolderSubPath(L"db", true);
      auto js_path = GetAppDataFolderSubPath(L"js", true);
      ExtractRes_ExtractRes(IDR_JS_TAURI_BRIDGE, L"JS", js_path + L"\\tauri_bridge.js");


      GetAppDataFolderSubPath(L"setting", true);
      GetAppDataFolderSubPath(L"setting\\language", true);
      GetAppDataFolderSubPath(L"TmpFiles", true);
      ExtractRes_ExtractRes(IDR_JSON_SETTING, L"JSON", path);
      auto language_path = GetAppDataFolderPath() + L"\\setting\\language\\";
     
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_CPP, L"JSON", language_path+L"cpp.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_CPP_TEMPLATE, L"JSON", language_path + L"cpp.template");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_BASH, L"JSON", language_path + L"bash.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_CSS, L"JSON", language_path + L"css.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_GN, L"JSON", language_path + L"gn.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_HTML, L"JSON", language_path + L"html.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_HTML_TEMPLATE, L"JSON", language_path + L"HTML.template");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_JAVASCRIPT, L"JSON", language_path + L"javascript.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_JSON, L"JSON", language_path + L"json.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_PHP, L"JSON", language_path + L"php.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_PYTHON, L"JSON", language_path + L"python.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_SQL, L"JSON", language_path + L"sql.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_XML, L"JSON", language_path + L"xml.json");
      ExtractRes_ExtractRes(IDR_JSON_LANGUAGE_HTML_PLAINTTEXT, L"JSON", language_path + L"htmlplaintext.json");
    }

    bool DirectoryHasJson(const std::wstring& dir)
    {
      WIN32_FIND_DATAW fd;
      HANDLE find = ::FindFirstFileW((dir + L"\\*.json").c_str(), &fd);
      if (find == INVALID_HANDLE_VALUE) {
        return false;
      }
      ::FindClose(find);
      return true;
    }

    // Seeds the theme directory from the shipped resources. Existing themes are
    // never overwritten.
    void Init_Themes()
    {
      const std::wstring dir = GetAppDataFolderSubPath(L"setting\\themes", true);
      if (dir.empty() || DirectoryHasJson(dir)) {
        return;
      }
      ExtractRes_ExtractRes(IDR_JSON_THEME_DARK, L"JSON", dir + L"\\dark.json");
    }

    // Parse shortcut string like "Ctrl+Alt+A" into RegisterHotKey parameters.
    bool ParseHotKey(const std::string& shortcut, UINT& fsModifiers, UINT& vk)
    {
      fsModifiers = 0;
      vk = 0;
      if (shortcut.empty()) {
        return false;
      }
      std::vector<std::string> parts;
      size_t start = 0;
      while (start <= shortcut.size()) {
        size_t pos = shortcut.find('+', start);
        if (pos == std::string::npos) {
          parts.push_back(shortcut.substr(start));
          break;
        }
        parts.push_back(shortcut.substr(start, pos - start));
        start = pos + 1;
      }
      if (parts.empty()) {
        return false;
      }
      for (size_t i = 0; i + 1 < parts.size(); ++i) {
        const std::string& name = parts[i];
        if (name == "Ctrl" || name == "CTRL" || name == "ctrl") {
          fsModifiers |= MOD_CONTROL;
        } else if (name == "Alt" || name == "ALT" || name == "alt") {
          fsModifiers |= MOD_ALT;
        } else if (name == "Shift" || name == "SHIFT" || name == "shift") {
          fsModifiers |= MOD_SHIFT;
        } else if (name == "Win" || name == "WIN" || name == "win") {
          fsModifiers |= MOD_WIN;
        } else {
          return false;
        }
      }
      const std::string& key = parts.back();
      if (key.size() == 1) {
        SHORT scan = ::VkKeyScanA(static_cast<char>(key[0]));
        if (scan == -1) {
          return false;
        }
        vk = LOBYTE(scan);
      } else if (key.size() >= 2 && key[0] == 'F') {
        int num = 0;
        for (size_t i = 1; i < key.size(); ++i) {
          if (key[i] < '0' || key[i] > '9') {
            return false;
          }
          num = num * 10 + (key[i] - '0');
        }
        if (num < 1 || num > 24) {
          return false;
        }
        vk = VK_F1 + num - 1;
      } else {
        return false;
      }
      return true;
    }

    void RegisterAppHotKeys(view* view_)
    {
      auto& setting = editor_model::EditorSetting::SingleInstance();
      UINT mods = 0;
      UINT vk = 0;
      if (ParseHotKey(setting._screenshotColorShortcut, mods, vk)) {
        RegisterHotKey(view_->GetHostWindow(), IDR_HOTKEY_SCREEN_SHOT, mods, vk);
      } else {
        RegisterHotKey(view_->GetHostWindow(), IDR_HOTKEY_SCREEN_SHOT, MOD_CONTROL | MOD_ALT, L'A');
      }
      if (ParseHotKey(setting._pickColorShortcut, mods, vk)) {
        RegisterHotKey(view_->GetHostWindow(), IDR_HOTKEY_COLOR_PICKER, mods, vk);
      } else {
        RegisterHotKey(view_->GetHostWindow(), IDR_HOTKEY_COLOR_PICKER, MOD_CONTROL | MOD_ALT, L'S');
      }
    }
    void ApplyLanguage()
    {
      auto& setting = editor_model::EditorSetting::SingleInstance();
      std::string language = setting.GetLanguage();
      if (language != "zh" && language != "en") {
        // Missing value (older settings file): follow the Windows UI language.
        language = (PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE) ? "zh" : "en";
      }
      PrettyRes_SetLanguage(language == "zh" ? PRETTYRES_LANG_ZH : PRETTYRES_LANG_EN);
    }

    // Localized labels for the built-in text box context menu (edit commands).
    void InitTextBoxContextMenuTexts()
    {
      basic_text_box::set_context_menu_text([](text_box_menu_cmd cmd) -> std::string {
        switch (cmd) {
        case text_box_menu_cmd::undo:             return PR_STR(PR_STR_CMD_UNDO);
        case text_box_menu_cmd::redo:             return PR_STR(PR_STR_CMD_REDO);
        case text_box_menu_cmd::cut:              return PR_STR(PR_STR_CMD_CUT);
        case text_box_menu_cmd::copy:             return PR_STR(PR_STR_CMD_COPY);
        case text_box_menu_cmd::paste:            return PR_STR(PR_STR_CMD_PASTE);
        case text_box_menu_cmd::delete_selection: return PR_STR(PR_STR_COMMON_DELETE);
        case text_box_menu_cmd::select_all:       return PR_STR(PR_STR_CMD_SELECT_ALL);
        }
        return {};
      });
    }
  }

  void AppImpl::Init(view* view_)
  {
    _view = view_;
    Init_File();
    Init_Themes();
    editor_model::Init();
    
    auto path = GetAppDataFolderPath() + L"\\setting\\setting_new.json";
    if (!editor_model::EditorSetting::SingleInstance().LoadSettingFromJson(path))
    {
        ExtractRes_ExtractRes(IDR_JSON_SETTING, L"JSON", path);
        editor_model::EditorSetting::SingleInstance().LoadSettingFromJson(path);
    }
    // Must be set before the first crash so the raw dump survives locally.
    ZwMiniDump::SetKeepRawDump(editor_model::EditorSetting::SingleInstance().KeepRawDump());

    // Must run before any UI string is built (e.g. EditorStatusBar below).
    ApplyLanguage();
    EditorStatusBar::Set(new EditorStatusBar(view_));

    // The native chrome and every open view mirror the theme, so keep them in
    // sync across runtime switches (themeMgr.SetActive from the settings app).
    auto& themeMgr = pretty_theme::ThemeManager::Instance();
    themeMgr.SetChangeFn([this]() {
        ApplyChromeTheme();
        _editAppMgr.OnChangeTheme();
    });
    themeMgr.InitializeFromResources(
        editor_model::EditorSetting::SingleInstance().GetThemeName());
    
    // Syntax highlighting is single-process (PrettyUtils::syntax::SyntaxService);
    // the PrettyTextSrv syntax agent is no longer started.
    // editor_model::PrettyTextAgentClient::SingleInstance().Init();
    ZwCompletionPort::SingleInstance().RunAsyn();

    // Pi plugin pipe server: plugins connect to \\.\pipe\PrettyTextPi and
    // push status messages addressed to a terminal's WT_SESSION.
    _aiPluginServer.Start();
   
    _view->RegisterEventHandler(0, EditorAppId_CmdRecentFile,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            event_para ep(EditorAppNotify_OpenFile, 0, -1);
            ep.text = p.text;
            _view->notify(ep);
        });

    _view->RegisterEventHandler(EuiNotify_Yoga_Start_Tab_Click, 0,
        [this](const event_para& p, event_out_para& o, bool& h) mutable {

            std::vector<std::string> items = _editAppMgr.GetAllAppURI();
            if (items.empty()) {
                return;
            }
            auto ele = p.ctx->view.FindControl(p.event_src_id);
            basic_menu::show_text_menu(*GetView(), EditorAppId_CmdRecentFile, items, ele->get_region().bottom_left(), 0,true,700.f);
        });
    editor_model::EditorSetting::SingleInstance().SetSettingChangeFn([this]{
        _editAppMgr.UpdateSetting();
     });

   
  }

  EditorApp* AppImpl::SearchTargetApp()
  {
    if (auto* searchApp = dynamic_cast<ViewSearchApp*>(
            _editAppMgr.GetSpecialEditApp(EditorAppType_ViewSearch))) {
      if (EditorApp* owner = searchApp->GetPlaneOwnerApp()) {
        return owner;
      }
    }
    return _editAppMgr.FindEditorApp(_editAppMgr.GetForegroundApp());
  }

  void AppImpl::InitView(view* _view)
  {
      InitTextBoxContextMenuTexts();
      RegisterAppHotKeys(_view);
    _view->RegisterEventHandler(0, EditorAppControlId_ViewSearch,
      [this](const event_para& p, event_out_para& o, bool& h) mutable {

        if (p.text.empty() || p.event_code == element_text_change)
        {
          return;
        }

        
        auto editApp = SearchTargetApp();
        if (nullptr != editApp)
        {
          editor_model::SearchInputPara searchPara;
          searchPara.searchText = p.text;
          if(p.lp)
          {
              searchPara.flags |= STR_SEARCH_FLAG_CASE;
          }
          if (p.wp)
          {
              searchPara.flags |= STR_SEARCH_FLAG_WORDBOUND;
          }
          InvokeParas notifyParas;
          notifyParas.paras.push_back(searchPara);
          editApp->Invoke(EditorAppCmd_Search, notifyParas);
        }
      });

    _view->RegisterEventHandler(element_click, EditorAppControlId_ViewReplaceButton,
        [this](const event_para& p, event_out_para& o, bool& h) mutable {
            ReplaceFromPlane(false);
            h = true;
        });

    _view->RegisterEventHandler(element_click, EditorAppControlId_ViewReplaceAllButton,
        [this](const event_para& p, event_out_para& o, bool& h) mutable {
            ReplaceFromPlane(true);
            h = true;
        });

    _view->RegisterEventHandler(key_press, EditorAppControlId_ViewReplace,
        [this](const event_para& p, event_out_para& o, bool& h) mutable {
            if (p.lp == (int64_t)key_code::enter || p.lp == (int64_t)key_code::kp_enter) {
                ReplaceFromPlane(false);
            }
        });
    _updater.initialize();
  }

bool AppImpl::InstallNewPackage()
{
  return _updater.InstallNewPackage();
}

  BaseApp *AppImpl::GetSpecialApp(int appType)
  {
     BaseApp* ret = _editAppMgr.GetSpecialEditApp(appType);
     if (ret == nullptr)
     {
       ret = CreateSpecialApp(appType);
     }
     return  ret;
  }

  BaseApp* AppImpl::CreateSpecialApp(int appType)
  {
    BaseApp* app = nullptr;
    EditorAppInitParas initParas(appType);

    if (appType < EditorAppType_EditAppMax)
    {
      app = new EditorApp(_view);
    }
    else
    {
      switch (appType)
      {
      case EditorAppType_FileDirTree:
      {
          app = new FileDirTreeApp(_view);
      }
        break;
      case EditorAppType_ViewSearch:
      {
          app = new ViewSearchApp(_view);
      }
      break;
      case EditorAppType_FileContentSearch:
      {
          app = new FileContentSearchApp(_view);
      }
      break;
      case EditorAppType_FileSearch:
      {
          app = new FileSearchApp(_view);
      }
      break;
      case EditorAppType_Notebook:
      {
          app = new NotebookApp(_view);
      }
      break;
      case EditorAppType_Apps: {
          app = new AppsApp(_view);
      } break;
      case EditorAppType_ExplorerSideBar: {
          app = new ExplorerSideBarApp(_view);
      } break;
      default:
        break;
      }
    }

    if (app)
    {
      app->Create(initParas);
      _editAppMgr.AddApp(app);
    }
    
    return app;
  }

  

  BaseApp* AppImpl::CreateEditorApp(view* view_, const EditorAppInitParas& paras)
  {
    BaseApp* ret = nullptr;

    switch (paras._appType)
    {
    case EditorAppType_FileEditor:
    {
      if (!paras._filePath.empty() && !IsFileExists(paras._filePath))
      {
         auto aliasPath = editor_app::AppImpl::Singleton().FullPathToAlias(paras._filePath);
         EditorAppDb::Singleton().DeletePropty(PRETTYCACHE_OPENFILES, ZW_W2UTF(aliasPath));
         return nullptr;
      }
      ret = new EditorApp(view_);
    }
      break;
    case EditorAppType_Cmd:
    {
      ret = new CmdApp(_view);
    }
      break;
    case EditorAppType_WebApp: {
        ret = new WebApp(_view);
    } break;
    case EditorAppType_Setting: {
        ret = new SettingApp(_view);
    } break;
    case EditorAppType_Markdown: {
        ret = new MarkdownApp(_view);
    } break;
    case EditorAppType_Explorer: {
        ret = new ExplorerApp(_view);
    } break;
    case EditorAppType_ImageView: {
        ret = new ImageApp(_view);
    } break;
    case EditorAppType_Home: {
        ret = new HomeApp(_view);
    } break;

    default:
      break;
    }

    if (ret)
    {
      ret->Create(paras);
      _editAppMgr.AddApp(ret);
    }
   
    return ret;
  }

  BaseApp* AppImpl::FindApp(int64_t id)
  {
    return  _editAppMgr.FindEditorApp(id);
  }

  void AppImpl::CheckDeleteApp(int64_t id, const std::function<void(bool)>& cb)
  {
      _editAppMgr.CheckDeleteApp(id, cb);
  }

  bool AppImpl::DeleteApp(int64_t id)
  {
    const bool deleted = _editAppMgr.DeleteApp(id);
    if (deleted)
    {
      // A closed tab must not leave its state on the taskbar.
      TaskbarBadge::Singleton().Refresh();
    }
    return deleted;
  }

  intptr_t AppImpl::Invoke(int64_t cmd, const InvokeParas& notifyParas)
  {
    switch (cmd)
    {
    case EditorAppInvokeCmd_ReportIssue:
      {
        ::ShellExecute(nullptr, L"open", L"https://github.com/zprettytext/prettytext/issues", nullptr, nullptr, SW_SHOWNORMAL);
      }
      break;
    default:
      break;
    }
    return 0;
  }

  EditorApp* AppImpl::FindEditApp(int64_t id)
  {
    return  _editAppMgr.FindEditorApp(id);
  }

  BaseApp* AppImpl::FindApp(const std::string& uri)
  {
      return  _editAppMgr.FindApp(uri);
  }

  void AppImpl::OnIdle(int64_t idleCnt)
  {
     _editAppMgr.OnIdle(idleCnt);
     _updater.OnIdle();
     // The index service state is event driven: the message channel pushes MSG_INDEX_STATE_ACK
     // on accept and on every state change (ExplorerModel::OnServiceState), so there is no
     // status probe on the idle tick any more.
  }

  void AppImpl::OnExitApp(const std::function<void()>& exitClocure)
  {
      _editAppMgr.CheckFileSaveOnExit(exitClocure);
  }

void AppImpl::HandleContextCmd(EditorApp *editorApp, int cmd)
{
    _editCmd.ProcCommand(editorApp, cmd, nullptr);
}


std::vector<std::string> AppImpl::GetRecentOpenFiles()
{
   return EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_OPENFILES);
}

bool AppImpl::GetAllFileTypes(std::map<std::string, std::string> &fileTypes)
{
    fileTypes.clear();

    auto langFileTypes = editor_model::EditorSetting::SingleInstance().GetAllLanguageFileTypes();
    for (auto &it: langFileTypes)
    {
        fileTypes.insert_or_assign(it.name, it.value);
    }
  
    return !langFileTypes.empty();
}

bool AppImpl::GetLastWindowPlacement(WINDOWPLACEMENT &wp)
{
    return _editAppMgr.GetLastWindowPlacement(wp);
}

int AppImpl::GetAllCustomCmds(std::vector<std::string> &customCommands)
{
    return GetAllCustomCommands(customCommands);
}
void AppImpl::RunCustomCmd(int cmdIndex)
{
   
}

bool AppImpl::IsShowGlobalSearch()
{
    return _quickOpenPlane != nullptr && _quickOpenPlane->is_visible();
}

bool AppImpl::ShowGlobalSearch(bool show)
{
    if (show && IsShowGlobalSearch())
    {
       return false;
    }
    if (!show && !IsShowGlobalSearch())
    {
        return false;
    }


    if (nullptr == _quickOpenPlane)
    {
        _quickOpenPlane.reset(new QuickOpenPlane(_view));
    }
    if (show)
    {

        _quickOpenPlane->SetItems(GetRecentOpenFiles());
        _quickOpenPlane->show(*_view);
    }
    else
    {
        _quickOpenPlane->HidePlane();
    }
    return true;
}

std::wstring AppImpl::GetPathScheme(const std::wstring& fullPath)
{
    auto pos = fullPath.find(L"://");
    if (pos != std::wstring::npos)
    {
        return fullPath.substr(0, pos);
    }
    return L"";
}

std::wstring AppImpl::FullPathToAlias(const std::wstring& fullPath)
{
    auto formatPath = FormatPathW(fullPath);
    auto notePath = FormatPathW(GetNotebookRootPath());
    if (0 == formatPath.find(notePath))
    {
        return ReplaceStringW(formatPath, notePath, L"note:/");
    }
    auto appdata = FormatPathW(GetAppDataFolderPath());
    if (0 == formatPath.find(appdata)) {
        return ReplaceStringW(formatPath, appdata, L"appdata:/");
    }
    return formatPath;
}

std::wstring AppImpl::AliasToFullPath(const std::wstring& aliasPath)
{
    auto fullPath = FormatPathW(aliasPath);

    const std::wstring notePrefix = L"note://";
    if (0 == fullPath.find(notePrefix))
    {
        auto notePath = FormatPathW(GetNotebookRootPath());
        return ReplaceStringW(fullPath, L"note:/", notePath);
    }

    const std::wstring appdataPrefix = L"appdata://";
    if (0 == fullPath.find(appdataPrefix)) {
        auto appdataPath = FormatPathW(GetAppDataFolderPath());
        return ReplaceStringW(fullPath, L"appdata:/", appdataPath);
    }
    return fullPath;
}

void AppImpl::ReplaceFromPlane(bool replaceAll)
{
    auto editApp = SearchTargetApp();
    if (nullptr == editApp) {
        return;
    }

    editor_model::SearchInputPara searchPara;
    GetView()->GetControlValue(EditorAppControlId_ViewSearch, searchPara.searchText);
    if (searchPara.searchText.empty()) {
        return;
    }

    bool caseSensitive = false;
    bool wordBound     = false;
    GetView()->GetControlValue(EditorAppControlId_ViewSearchCase, caseSensitive);
    GetView()->GetControlValue(EditorAppControlId_ViewSearchWordBold, wordBound);
    if (caseSensitive) {
        searchPara.flags |= STR_SEARCH_FLAG_CASE;
    }
    if (wordBound) {
        searchPara.flags |= STR_SEARCH_FLAG_WORDBOUND;
    }

    std::string replaceText;
    GetView()->GetControlValue(EditorAppControlId_ViewReplace, replaceText);

    InvokeParas notifyParas;
    notifyParas.paras.push_back(searchPara);
    notifyParas.paras.push_back(replaceText);
    editApp->Invoke(replaceAll ? EditorAppCmd_ReplaceAll : EditorAppCmd_ReplaceCurrent, notifyParas);
}


}