#include "pch.h"
#include "PrettyTextContainer.h"
#include "AccountOverlay.h"
#include "ui/MenuBar.h"
#include <elements/element/loading_animation.hpp>
#include "PrettyUtils/PrettyVersion.h"
#include "PrettyUtils/helper/ZwMonitorPower.h"
#include "PrettyUtils/base/webservice/HttpRequestMgr.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"

// Built-in webapp pages are bundled and served from prettytext.localhost. During
// development PRETTYTEXT_WEBAPP_DEV=http://localhost:5173 redirects them to the
// Vite dev server, so a page can be iterated without rebuilding the webapp bundle.
static std::wstring WebAppPageUrl(const wchar_t *page)
{
    wchar_t devRoot[512] = {0};
    const DWORD len = ::GetEnvironmentVariableW(L"PRETTYTEXT_WEBAPP_DEV", devRoot,
                                                ARRAYSIZE(devRoot));
    if (len > 0 && len < ARRAYSIZE(devRoot))
    {
        std::wstring url(devRoot, len);
        while (!url.empty() && (url.back() == L'/' || url.back() == L'\\'))
        {
            url.pop_back();
        }
        url += L"/";
        url += page;
        url += L"/";
        return url;
    }
    return std::wstring(L"https://prettytext.localhost/") + page;
}


namespace
{
    template<typename T>
    void move_element(std::vector<T>& v, size_t from, size_t to) {
        if (from >= v.size() || to > v.size()) return;
        T val = std::move(v[from]);
        v.erase(v.begin() + from);
        v.insert(v.begin() + to, std::move(val));
    }

    // Left rail display order: Explorer first, FileDirTree last.
    // Tab order (SideTabIndex) and _sideBarItems stay unchanged, so only the
    // visual position of the rail items changes.
    constexpr int kRailDisplayOrder[] = {
        SideTab_Explorer,
        SideTab_FileSearch,
        SideTab_NoteBook,
        SideTab_Apps,
        SideTab_FileDirTree
    };

    int rail_display_index_to_tab(int displayIndex)
    {
        if (displayIndex < 0 ||
            displayIndex >= (int)(sizeof(kRailDisplayOrder) / sizeof(kRailDisplayOrder[0])))
        {
            return -1;
        }
        return kRailDisplayOrder[displayIndex];
    }

    // Keep the main window reachable before its monitor is turned off, otherwise
    // the app would be left with no way to switch the secondary displays back on.
    void move_window_to_primary_monitor(HWND hwnd)
    {
        if (!::IsWindow(hwnd)) {
            return;
        }

        HMONITOR hPrimary = ::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        if (hPrimary == ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)) {
            return;
        }

        MONITORINFO mi = {sizeof(MONITORINFO)};
        if (!::GetMonitorInfoW(hPrimary, &mi)) {
            return;
        }

        WINDOWPLACEMENT wp = {sizeof(WINDOWPLACEMENT)};
        if (!::GetWindowPlacement(hwnd, &wp)) {
            return;
        }

        RECT rc          = wp.rcNormalPosition;
        int  width       = rc.right - rc.left;
        int  height      = rc.bottom - rc.top;
        int  workWidth   = mi.rcWork.right - mi.rcWork.left;
        int  workHeight  = mi.rcWork.bottom - mi.rcWork.top;

        rc.left             = mi.rcWork.left;
        rc.top              = mi.rcWork.top;
        rc.right            = rc.left + (width < workWidth ? width : workWidth);
        rc.bottom           = rc.top + (height < workHeight ? height : workHeight);
        wp.rcNormalPosition = rc;
        ::SetWindowPlacement(hwnd, &wp);
    }

}

namespace cycfi::elements
{
PrettyTextContainer::PrettyTextContainer(std::string name, view* view_) : app(name),_view(view_)
{
    // Server-side helpers (the updater) ask the host to exit through this sink.
    EditorApp_SetHostSink(this);
}

PrettyTextContainer::~PrettyTextContainer()
{
    // A pending release timer must not reach a half-destroyed container.
    if (_alive) {
        *_alive = false;
    }
    CancelRightPaneRelease();
}

void PrettyTextContainer::make_title_bar(const std::string& title, view& view_)
{
  auto hHayout = new h_layout;
  hHayout->set_color(rgba(60, 61, 62, 255));
  hHayout->alignItems(YGAlignCenter).justifyContent(YGJustifySpaceBetween);
  hHayout->height(35.f);
  auto leftLay   = new h_layout;
  auto leftTitle = new basic_icon_label_base<default_icon_label>(title);
  HICON hIconLarge = nullptr;
  HICON hIconSmall = nullptr;

  wchar_t exePath[MAX_PATH];
  GetModuleFileNameW(nullptr, exePath, MAX_PATH);
  UINT count = ExtractIconExW(exePath,
      0,          
      &hIconLarge, // large icon
      &hIconSmall, // small icon
      1);
  leftTitle->load_icon(hIconSmall);

  leftTitle->marginLeft(5.f);
  auto searchBar = new h_layout;
  auto cmdBar    = new h_layout;

  auto mbutton1 = new title_bar_button(title_bar_button::close);
  mbutton1->set_id(common_control_titlebar_close);
  auto mbutton2 = new title_bar_button(title_bar_button::restore);
  mbutton2->set_id(common_control_titlebar_restore);
  auto mbutton3 = new title_bar_button(title_bar_button::minisize);
  mbutton3->set_id(common_control_titlebar_minisize);
  cmdBar->flexDirection(YGFlexDirectionRowReverse);
  cmdBar->addChild(mbutton1).addChild(mbutton2).addChild(mbutton3);

  auto menuBar = make_menu_bar({
      {PR_STR(PR_STR_MENU_FILE), PrettyText_MainMenuFile},
      {PR_STR(PR_STR_MENU_APPS), PrettyText_MainMenuApp},
      {PR_STR(PR_STR_MENU_TOOLS),PrettyText_MainMenuTool},
      {PR_STR(PR_STR_MENU_HELP), PrettyText_MainMenuHelp}
  });

  leftLay->addChild(leftTitle).addChild(menuBar);

  hHayout->addChild(leftLay).addChild(cmdBar);
  view_.main_layer()->addChild(hHayout);

  auto layright_button = element_ui::new_tagger_tibutton(common_control_right_layout);
  layright_button->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_TOGGLE_SIDE_BAR)));
  layright_button->set_cmd(set_cmd_id::value, false);

  const auto& layoutSetting = editor_model::EditorSetting::SingleInstance();

  auto laybuttom_bottom = element_ui::new_tagger_tibutton(common_control_bottom_layout);
  laybuttom_bottom->set_cmd(set_cmd_id::value, !layoutSetting.BottombarCollapsed());
  laybuttom_bottom->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_TOGGLE_BOTTOM_BAR)));


  auto layleft_button = element_ui::new_tagger_tibutton(common_control_left_layout);
  layleft_button->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_TOGGLE_SIDE_BAR)));
  layleft_button->set_cmd(set_cmd_id::value, !layoutSetting.SidebarCollapsed());

  

  auto report_issue = element_ui::new_tagger_tibutton(common_control_report_issue);
  report_issue->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_REPORT_ISSUE)));

  auto account_button = element_ui::new_tibutton(element_ui::common_control_account);
  account_button->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_APP_ACCOUNT)));
  _accountButton = account_button;

  /*auto setting = element_ui::new_tibutton(common_control_setting);
  setting->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_SETTING)));*/

  // cmdBar is RowReverse: the last child renders leftmost, i.e. just left of report issue.
  cmdBar->addChild(layright_button).addChild(laybuttom_bottom).addChild(layleft_button).addChild(report_issue)
        .addChild(account_button);

  // The signed-in badge asks this on every paint, so it can never show a stale state; the
  // query itself is only a locked field read.
  element_ui::SetAccountSignedInProvider([]() {
      auto& syncDb = PrettyUtil::RemoteSyncDb::Singleton();
      return syncDb.IsReady() && syncDb.HasSession();
  });

  element_ui::SetAccountTooltipProvider([]() {
      auto& syncDb = PrettyUtil::RemoteSyncDb::Singleton();
      if (!syncDb.IsReady() || !syncDb.HasSession()) return std::string();
      const auto session = syncDb.Session();
      std::string text = PR_STR(PR_STR_APP_ACCOUNT);
      text += ": ";
      if (!session.displayName.empty()) {
          text += session.displayName;
          if (!session.email.empty() && session.email != session.displayName) {
              text += "\n";
              text += session.email;
          }
      } else if (!session.email.empty()) {
          text += session.email;
      } else {
          text += session.accountId;
      }
      return text;
  });

  // Opening the store touches the disk (session file + SQLite database), so it runs on the
  // serial worker lane instead of the startup path, and the button is repainted once the store
  // is readable. The title bar owns the button and outlives the task, like the other callbacks
  // this container posts.
  element* badgeButton = account_button;
  view*    badgeView   = &view_;
  TaskManager::Singleton().PostSerialWorkerTask([badgeButton, badgeView] {
      auto& syncDb = PrettyUtil::RemoteSyncDb::Singleton();
      if (!syncDb.IsReady()) {
          std::string error;
          if (!syncDb.Init(&error)) {
              LOG(WARNING) << "[account] cannot open the sync store: " << error;
              return;
          }
      }
      TaskManager::Singleton().PostUITask([badgeButton, badgeView] {
          badgeView->refresh(badgeButton->get_region());
      });
  });
}

void PrettyTextContainer::RegisterMenu(view& view_)
{

  std::vector<menu_item_info> items
      = {
          {PR_STR(PR_STR_COMMON_CLOSE), "", EuiNotify_Yoga_CloseTab, {}}, 
          {PR_STR(PR_STR_COMMON_CLOSE_OTHERS), "", EuiNotify_Yoga_CloseOtherTab, {}},
          {PR_STR(PR_STR_COMMON_COPY_PATH), "", EuiNotify_Yoga_CopyFilePath, {}} ,
          {PR_STR(PR_STR_COMMON_OPEN_IN_EXPLORER), "", EuiNotify_Yoga_OpenFolderAndSeclectFile, {}},
          {PR_STR(PR_STR_COMMON_SAVE), "", PrettyText_CmdSaveFile, {}}, 
          {PR_STR(PR_STR_COMMON_SAVE_AS), "", PrettyText_CmdSaveAsFile, {}}
       };
  basic_menu::register_menu(ElementUIId_DocTabFileMenu, items);


  std::vector<menu_item_info> itemsApp
      = {{PR_STR(PR_STR_COMMON_CLOSE), "", EuiNotify_Yoga_CloseTab, {}}, {PR_STR(PR_STR_COMMON_CLOSE_OTHERS), "", EuiNotify_Yoga_CloseOtherTab, {}}
        };
  basic_menu::register_menu(ElementUIId_DocTabAppMenu, itemsApp);

  std::vector<menu_item_info> itemsCmd
      = {{PR_STR(PR_STR_COMMON_CLONE), "", PrettyText_CmdCloneConsole, {}},
         {PR_STR(PR_STR_COMMON_COPY_TERMINAL_PATH), "", PrettyText_CmdCopyTerminalPath, {}},
         {PR_STR(PR_STR_COMMON_CLOSE), "", EuiNotify_Yoga_CloseTab, {}},
         {PR_STR(PR_STR_COMMON_CLOSE_OTHERS), "", EuiNotify_Yoga_CloseOtherTab, {}}};
  basic_menu::register_menu(ElementUIId_DocTabCmdMenu, itemsCmd);

  // Web pages additionally offer adding the page to Apps and copying its URL.
  std::vector<menu_item_info> itemsWeb
      = {{PR_STR(PR_STR_COMMON_CLOSE), "", EuiNotify_Yoga_CloseTab, {}},
         {PR_STR(PR_STR_COMMON_CLOSE_OTHERS), "", EuiNotify_Yoga_CloseOtherTab, {}},
         {PR_STR(PR_STR_APPS_ADD_TO_APPS), "", EuiNotify_Yoga_AddToApps, {}},
         {PR_STR(PR_STR_COMMON_COPY_URL), "", EuiNotify_Yoga_CopyUrl, {}}};
  basic_menu::register_menu(ElementUIId_DocTabWebMenu, itemsWeb);

  std::vector<menu_item_info> items2
      = {{PR_STR(PR_STR_COMMON_NEW), "Ctrl+N", PrettyText_CmdNewFile, {}}, {PR_STR(PR_STR_COMMON_OPEN), "Ctrl+O", PrettyText_CmdOpenFile, {}}
        ,{PR_STR(PR_STR_COMMON_OPEN_URL), "", PrettyText_CmdOpenUrl, {}}
        ,{ PR_STR(PR_STR_APP_CONSOLE), "", PrettyText_CmdConsole, {} },
          {"", "", 0, {}},
         {PR_STR(PR_STR_COMMON_RECENT), "", EditorAppId_CmdRecentFile, {}},
         };
  const auto &settingAppCmd          = editor_model::EditorSetting::SingleInstance()._cmd;
  items2[3].is_text_menu    = true; 
  for (auto i = 0; i < settingAppCmd.items.size(); i++) {
      menu_item_info dd = {settingAppCmd.items[i].name, "", i, {}};
      items2[3].childs.emplace_back(dd);
  }

  basic_menu::register_menu(ElementUIId_DocTabAddMenu, items2,true,true);


  std::vector<menu_item_info> bottomTabMenu;
  for (auto i = 0; i < settingAppCmd.items.size(); i++) {
      menu_item_info dd = { settingAppCmd.items[i].name, "", i, {} };
      bottomTabMenu.emplace_back(dd);
  }
  basic_menu::register_menu(ElementUIId_BottomTabMenu, bottomTabMenu, true, true);

   std::vector<menu_item_info> menuFile = {
     {PR_STR(PR_STR_COMMON_NEW), "Ctrl+N", PrettyText_CmdNewFile, {},icons::doc}
    ,{PR_STR(PR_STR_COMMON_OPEN), "Ctrl+O", PrettyText_CmdOpenFile, {},icons::folder_open_empty}
    ,{PR_STR(PR_STR_COMMON_OPEN_URL), "", PrettyText_CmdOpenUrl, {}}
    ,{PR_STR(PR_STR_COMMON_SAVE), "Ctrl+S", PrettyText_CmdSaveFile, {}}
    ,{PR_STR(PR_STR_COMMON_SAVE_AS), "Ctrl+Shift+S", PrettyText_CmdSaveAsFile, {}}
    ,{PR_STR(PR_STR_COMMON_RECENT), "", EditorAppId_CmdRecentFile, {}}
    ,{PR_STR(PR_STR_MENU_HOME), "Ctrl+Alt+H", PrettyText_CmdHome, {}}
    ,{"", "", 0, {}},
     {PR_STR(PR_STR_MENU_FILE_EXIT), "Alt+Q", PrettyText_CmdExit, {},icons::exit}
    };
  basic_menu::register_menu(PrettyText_MainMenuFile, menuFile, true, false, 250.f);
  view_.RegisterEventHandler(update_menu, 0, [this](const event_para &p, event_out_para &, bool &h) {
       UpdateMenu((basic_menu*)p.point);
       h = true;
   });

  std::vector<menu_item_info> menuApps = {
     {PR_STR(PR_STR_APP_CONSOLE), "", PrettyText_CmdConsole, {},icons::console}
    ,{PR_STR(PR_STR_APP_READER), "", PrettyText_CmdReaderApp, {}, icons::reader}
    ,{PR_STR(PR_STR_APP_TASK_MANAGER), "", PrettyText_CmdTaskManager, {}, icons::web_taskMgr}
    ,{PR_STR(PR_STR_APP_GIF_RECORDER), "", PrettyText_CmdGifRecorder, {}, icons::gif_recorder}
    ,{PR_STR(PR_STR_APP_FILE_UNLOCK), "", PrettyText_CmdFileUnlock, {}, icons::lock_open}
    ,{PR_STR(PR_STR_APP_DISK_CLEANUP), "", PrettyText_CmdDiskCleanup, {}, icons::trash}
    ,{PR_STR(PR_STR_APP_CALENDAR), "", PrettyText_CmdCalendar, {}, icons::calender}
    ,{PR_STR(PR_STR_APP_IMAGE_VIEWER), "", PrettyText_CmdImageViewer, {}, icons::picture}
    ,{PR_STR(PR_STR_APP_EXPLORER), "Ctrl+Alt+E", PrettyText_CmdExplorer, {}, icons::my_computer}
  };
  menuApps[0].is_text_menu             = true;
  for (auto i = 0; i < settingAppCmd.items.size(); i++) {
      menu_item_info dd = {settingAppCmd.items[i].name, "", i, {}};
      menuApps[0].childs.emplace_back(dd);
  }

  basic_menu::register_menu(PrettyText_MainMenuApp, menuApps, false, false, 250.f);
  
  std::vector<menu_item_info> menuTools = {
      {PR_STR(PR_STR_TOOL_SCREEN_LOCK), "", PrettyText_CmdLockScreen, {}, 0, _disableScreenLock},
      {PR_STR(PR_STR_TOOL_SECONDARY_DISPLAYS), "", PrettyText_SubMenuSecondaryDisplay, {
          {PR_STR(PR_STR_TOOL_SECONDARY_DDC_CI), "", PrettyText_CmdSecondaryDisplayDdcCi, {}},
          {PR_STR(PR_STR_TOOL_SECONDARY_DETACH), "", PrettyText_CmdSecondaryDisplayDetach, {}},
      }},
      {PR_STR(PR_STR_TOOL_REPAIR_CLIPBOARD), "", PrettyText_CmdRepairClipboard, {}},
      {PR_STR(PR_STR_TOOL_COLOR_PICKER), "Ctrl+Alt+S", PrettyText_CmdColorPicker, {}},
      {PR_STR(PR_STR_TOOL_SCREEN_CAPTURE), "Ctrl+Alt+A", PrettyText_CmdScreenCapture, {}}

      //,{"Custom Commands", "", PrettyText_CmdCustom, {}}
  };
  basic_menu::register_menu(PrettyText_MainMenuTool, menuTools, true, true, 250.f);

  std::vector<menu_item_info> menuHelp = {
     {PR_STR(PR_STR_HELP_SETTING), "", PrettyText_CmdSetting, {},icons::cog}
    ,{PR_STR(PR_STR_HELP_VERSION), "", PrettyText_CmdVersion, {}}
    ,{PR_STR(PR_STR_HELP_LOG_FILE), "", PrettyText_CmdOpenLogFile, {}}
    ,{PR_STR(PR_STR_HELP_EXIT_INDEX_SERVICE), "", PrettyText_CmdExitIndexService, {}}
  };
#if 0
  const auto &settingAppCmd = editor_model::EditorSetting::SingleInstance()._editor.app_cmd;
  for (auto i = 0; i < settingAppCmd.items.size(); i++) {
    menu_item_info dd = { settingAppCmd.items[i].name, "", EuiNotify_CmdStart + i, {}};
    menuHelp.emplace_back(dd);
  }
#endif
  basic_menu::register_menu(PrettyText_MainMenuHelp, menuHelp, false, false, 250.f);

}

void PrettyTextContainer::make_controls(view& view_)
{
  auto mainLayer = view_.add_layer(nullptr);
  make_title_bar("PrettyText", view_);

  //tab
  _editorTabTitleBar = new element_ui::yoga_tab(_view, ElementUIId_DocTabBar);
  _editorTabTitleBar->height(33.f);
  mainLayer->addChild(_editorTabTitleBar);

  //content
  auto lContent = new h_layout;
  YGNodeStyleSetFlexShrink(lContent->node(), 1.0f);
  mainLayer->addChild(lContent);
 
    //Content Left
   
    auto lContentLeftB1 = new SideBarItem(SideBarItem::FileDirTree);
    (*lContentLeftB1).set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_FOLD_VIEW)));
    auto lContentLeftB2 = new SideBarItem(SideBarItem::FileSearch);
    (*lContentLeftB2).set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_FILE_SEARCH)));
    auto lContentLeftB3 = new SideBarItem(SideBarItem::NoteBook);
    (*lContentLeftB3).set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_NOTEBOOK)));
    lContentLeftB3->set_cmd(set_cmd_id::value, true);

    auto lContentLeftB4 = new SideBarItem(SideBarItem::Apps);
    (*lContentLeftB4).set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_APPS)));
    lContentLeftB4->set_id(common_control_sidebar_apps);

    auto lContentLeftB5 = new SideBarItem(SideBarItem::SideTab_Explorer);
    (*lContentLeftB5).set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_EXPLORER)));

    // Vector order must match the sidebar tab order (SideTabIndex);
    // the visual rail order is applied separately below.
    _sideBarItems = { lContentLeftB1, lContentLeftB2, lContentLeftB3, lContentLeftB4, lContentLeftB5 };
    
    auto lContentLeft = new v_layout();
    lContentLeft->set_color(rgba(60, 61, 62, 255));
    //lContentLeft->set_color(rgba(65, 66, 67, 255));
    lContentLeft->width(40.f);
    for (int tabIndex : kRailDisplayOrder) {
        lContentLeft->addChild(_sideBarItems[tabIndex]);
    }
    lContentLeft->addChild(new v_layout);
    lContent->addChild(lContentLeft);


    //Content mid
    _sideBarTabView = new card_view;
    YGNodeStyleSetFlexShrink(_sideBarTabView->node(), 1.0f);
    auto hdrag = hdrag_right(_sideBarTabView);
    hdrag->set_cmd(set_cmd_id::min_size, 150.f);
    hdrag->set_cmd(set_cmd_id::max_size, 90.f);
    
    hdrag->set_id(common_control_left_tabview);
    hdrag->width(300.f);
    hdrag->set_visible(!editor_model::EditorSetting::SingleInstance().SidebarCollapsed());

    auto fileDirTree = EditorApp_GetSpecialApp(EditorAppType_FileDirTree);
    auto fileSearchTree = EditorApp_GetSpecialApp(EditorAppType_FileSearch);
    auto noteBook       = EditorApp_GetSpecialApp(EditorAppType_Notebook);
    auto apps       = EditorApp_GetSpecialApp(EditorAppType_Apps);
    auto explorerSideBar = EditorApp_GetSpecialApp(EditorAppType_ExplorerSideBar);
    fileDirTree->InitView(*_sideBarTabView->add_tab());
    fileSearchTree->InitView(*_sideBarTabView->add_tab());
    noteBook->InitView(*_sideBarTabView->add_tab());
    apps->InitView(*_sideBarTabView->add_tab());
    if (nullptr != explorerSideBar) {
        explorerSideBar->InitView(*_sideBarTabView->add_tab());
    } else {
        // Keep the tab indices aligned with the rail item order.
        LOG(ERROR) << "PrettyText: Explorer side bar app is unavailable";
        _sideBarTabView->add_tab();
    }
    _sideBarTabView->select(SideTab_NoteBook);

    lContent->addChild(hdrag);

    //Content Right
    auto lConentRight = new v_layout;
   
    lConentRight->flexDirection(YGFlexDirectionColumnReverse);
    YGNodeStyleSetFlexShrink(lConentRight->node(), 1.0f);
    lContent->addChild(lConentRight);

    EditorAppInitParas initParas(EditorAppType_WebApp, AppOpenFlags_SetFocus);
    _sidebarWebApp = EditorApp_Create(_view, initParas);
    _sidebarWebApp->SetSink(this);


    auto webview = _sidebarWebApp->GetEditorView();
    webview->set_id(common_control_right_webview);
 
    YGNodeStyleSetFlexShrink(webview->node(), 1.0f);
    auto hdraglf = hdrag_left(webview);
    hdraglf->set_id(common_control_right_view);
    hdraglf->width(300.f);
    hdraglf->set_visible(false);
    lContent->addChild(hdraglf); 

    {
      // Content Right top
      _editorCardView = new card_view;

      YGNodeStyleSetFlexShrink(_editorCardView->node(), 1.0f);
      // lConentRight is column-reverse, so any height the card does NOT claim
      // ends up ABOVE it. With a content-sized card (an app whose content is
      // shorter than the pane) that leftover showed up as an empty band over
      // the app. Let the card take the whole remaining area instead.
      YGNodeStyleSetFlexGrow(_editorCardView->node(), 1.0f);

      // Content Right Buttom
      _buttom_tab_view = new element_ui::bottom_tab_vew(&view_);
      _buttom_tab_view->set_color(rgba(60, 61, 62, 255));
     
      //_buttom_tab_view->set_header_id(PrettyText_IdBottomTabHeader);
      YGNodeStyleSetFlexShrink(_buttom_tab_view->node(), 1.0f);
      auto vdrag = vdrag_top(_buttom_tab_view);
      vdrag->set_id(common_control_bottom_tabview);
      vdrag->set_cmd(set_cmd_id::min_size, 100.f);
      vdrag->set_cmd(set_cmd_id::max_size, 60.f);
      vdrag->set_color(rgba(65, 66, 67, 255));
      vdrag->height(200.f);
      vdrag->set_visible(!editor_model::EditorSetting::SingleInstance().BottombarCollapsed());

      auto viewSearch = EditorApp_GetSpecialApp(EditorAppType_ViewSearch);
      auto fileContentSearch = EditorApp_GetSpecialApp(EditorAppType_FileContentSearch);

      _buttom_tab_view->add_item(fileContentSearch->GetEditorView(), false, true);
      // The output tab is a permanent fixture of the bottom bar: it has no
      // close button and cannot be closed.
      _buttom_tab_view->add_item(viewSearch->GetEditorView(), false, false, false);
     
      lConentRight->addChild(vdrag).addChild(_editorCardView);
    }


  //status bar
  auto lStatusBar = element_ui::StatusBar::Create(&view_);
  mainLayer->addChild(lStatusBar);

  view_.RegisterEventHandler(element_select, lContentLeft->GetId(),
    [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
      const int tabIndex = rail_display_index_to_tab((int)p.lp);
      if (tabIndex >= 0) {
        SelectSideTab(tabIndex, true);
      }
      h = true;
    });
}

void PrettyTextContainer::OpenFile(const std::wstring& path)
{
    if (path.empty())
    {
        return;
    }
    EditorAppInitParas initParas(EditorAppType_FileEditor);
    initParas._filePath = path;
    OpenFile(initParas);
}

void PrettyTextContainer::OpenFile(const EditorAppInitParas& initParas)
{
    if (initParas._filePath.empty()) {
        if (initParas._flags& AppOpenFlags_NewFile)
        {
            CreateApp(initParas);
        }
        return;
    }

    if (L"apps" == EditorApp_GetPathScheme(initParas._filePath))
    {
        auto apps = EditorApp_GetSpecialApp(EditorAppType_Apps);
        if (nullptr != apps)
        {
            InvokeParas notifyParas;
            notifyParas.strv = ZW_W2UTF(initParas._filePath);
            apps->Invoke(EditorAppCmd_LoadFile, notifyParas);
        }
        return;
    }

    // App selection (image viewer / markdown / text) is shared with the Explorer's
    // floating preview, so both always open a file the same way.
    EditorAppInitParas paras = initParas;
    EditorApp_ResolveFileOpenParas(paras);
    CreateApp(paras);
}

void PrettyTextContainer::OpenApp(int appType)
{
    EditorAppInitParas initParas(appType,AppOpenFlags_SetFocus);
    CreateApp(initParas);
}

void PrettyTextContainer::CloseAppId(int64_t appId)
{
  int index = GetAppIndex(appId);
  if (index >= 0) 
  {
    _view->PostTask([this, index] { CloseApp((int)index); });
  }
}

int PrettyTextContainer::GetAppIndex(int64_t appId)
{
  for (auto &it : _editorApps) {
    if (it->GetId() == appId) {
      return ((int)(&it - _editorApps.data()));
    }
  }
  return -1;
}

int get_new_index(int size, int delete_index, int sel)
{
    if (size - 1 <= 0)
    {
      return -1;
    }

    if (delete_index < sel) {
         sel--;
    }
    
    size--;
    if (sel >= size) {
      sel = size -1;
    }
    else if (sel < 0)
    {
      sel = 0;
    }

    return sel;
}

void PrettyTextContainer::ShowBottomBar()
{
    auto ele = _view->FindControl(common_control_bottom_tabview);
    if (nullptr == ele || ele->isVisible()) {
        return;
    }
    ele->set_visible(true);
    auto toggle = _view->FindControl(common_control_bottom_layout);
    if (nullptr != toggle) {
        toggle->set_cmd(set_cmd_id::value, true);
    }
    _view->layout(ele->get_layer(), true);
}

namespace
{
    // The elements view keeps the focused element as a raw pointer
    // (view::get_context().focus_id) and never clears it when that element is
    // destroyed. A tab that goes away must therefore hand the focus to a
    // surviving element first, otherwise the next set_focus() calls
    // end_focus() on a freed element.
    void HandOverFocus(view* v, element* target, const std::vector<element*>& owners)
    {
        if (nullptr == v || nullptr == target)
        {
            return;
        }
        const auto focusId = v->get_context().focus_id;
        for (element* owner : owners)
        {
            if (nullptr != owner && owner->GetId() == focusId)
            {
                if (owner != target)
                {
                    v->set_focus(target, element::focus_request::from_click);
                }
                return;
            }
        }
    }
    
    // The tab list is only shifted once the closed entry is removed, so a tab's
    // index before the close differs from its index after it.
    int index_before_erase(int indexAfter, int deleteIndex)
    {
        return (indexAfter >= deleteIndex) ? indexAfter + 1 : indexAfter;
    }
}

void PrettyTextContainer::CloseBottomApp(int index)
{
    if (index < 2)
    {
        _buttom_tab_view->hide_item(index);  
        _view->layout(_buttom_tab_view,false);
        return;
    }

    int select    = _buttom_tab_view->selected();
    int newSelect = get_new_index(_buttom_tab_view->child_tab_count(), index, select);
    auto vi = _buttom_tab_view->get_tab_item_relview(index);
    

    auto appId = std::any_cast<std::int64_t>(vi->get_cmd(get_cmd_id::app_id));
    // Move the focus out of the closing console tab while it still exists.
    if (newSelect >= 0)
    {
        element* closingView = vi;
        // Closing the last console tab selects a built-in one that stays hidden,
        // so the active document is the better focus target there.
        element* nextView = (newSelect >= 2)
                          ? _buttom_tab_view->get_tab_item_relview(index_before_erase(newSelect, index))
                          : nullptr;
        if (nullptr == nextView)
        {
            BaseApp* active = ActiveApp();
            nextView = (nullptr != active) ? active->GetEditorView() : nullptr;
        }
        if (nullptr == nextView)
        {
            nextView = _editorTabTitleBar;
        }
        HandOverFocus(_view, nextView, { closingView });
    }
    // Delete the app first: delete_tab_item() erases (and destroys) the tab's
    // view element, while the app's terminal reader thread may still deliver
    // OSC title updates to it. ~CmdApp -> DestroyTerminal joins that thread.
    EditorApp_Delete(appId);

    _buttom_tab_view->delete_tab_item(index, newSelect);
}

void PrettyTextContainer::CloseApp(int index)
{
  if (_editorApps.empty())
  {
    return;
  }
    auto it = _editorApps.begin() + index;
    if (it != _editorApps.end())
    {
        // An app can hold unsaved state outside its own model (the Explorer's floating
        // preview): it cancels this close and requests it again once the user settled it.
        if (!(*it)->CanCloseNow())
        {
            return;
        }
        EditorApp_CheckDelete((*it)->GetId(), [this, index](bool allowDelete) {
            if (!allowDelete)
            {
                return;
            }

            int newSelect = get_new_index(_editorCardView->childCount(), index, _editorCardView->selected()) ;
            auto it = _editorApps.begin() + index;
            BaseApp* closingApp = *it;
            auto id = closingApp->GetId();
            // Tab that takes over after the erase; with no tab left only the tab
            // bar survives this call.
            const int nextIndex = index_before_erase(newSelect, index);
            BaseApp* nextApp    = (newSelect >= 0 && nextIndex < (int)_editorApps.size())
                                ? _editorApps[nextIndex] : nullptr;
            // Hand the shared status bar slot back before the view goes away, exactly
            // like a tab switch does; otherwise the deleted tab's text stays behind
            // (Explorer in particular publishes its counts/errors there).
            closingApp->Invoke(EditorAppCmd_SwitchForeground, { 0 });
            // Move the focus off the closing tab while its app is still alive,
            // otherwise the following set_focus() would call end_focus() on a
            // view whose app was already deleted (see HandOverFocus).
            {
                std::vector<element*> focusables;
                closingApp->CollectFocusableViews(focusables);
                element* focusTarget = (nullptr != nextApp) ? nextApp->GetEditorView() : nullptr;
                if (nullptr == focusTarget)
                {
                    focusTarget = _editorTabTitleBar;
                }
                HandOverFocus(_view, focusTarget, focusables);
            }
            _editorApps.erase(it);
            // Delete the app before the tab's view is erased: erase() destroys the
            // view element, while the app's terminal reader thread may still
            // deliver OSC title updates to it. ~CmdApp -> DestroyTerminal joins
            // that thread, so no app callback can reach the dying view.
            EditorApp_Delete(id);
            if (newSelect >= 0)
            {
                _editorApps[newSelect]->Invoke(EditorAppCmd_SwitchForeground, { 1 });
            }

            _editorTabTitleBar->delete_item(index);
            _editorCardView->erase(index);

            _editorCardView->select(newSelect,false);
            _editorTabTitleBar->select(newSelect);
            _view->layout(_editorCardView->get_layer(), true);
            SyncSideBarToActiveApp();
         });
    }
}


void PrettyTextContainer::InitView(view &view_)
{
  //_quickOpenPlane = new editor_app::QuickOpenPlane(&view_);
  make_controls(view_);
  RegisterMenu(view_);
  InitEventHander(view_);
  view_.layout_all(layout_resion::resize);
  //OpenFile(L"d:/123456.txt");
  auto searchApp = EditorApp_GetSpecialApp(EditorAppType_FileSearch);
  searchApp->OnViewReady();
}

void PrettyTextContainer::HandleBottomTabNotify(const event_para &p, event_out_para &, bool &h)
{
    auto index = p.lp;
    h          = true;
    switch (p.event_code) {
    case EuiNotify_Yoga_Tab_Drag:
        _buttom_tab_view->move_tab((int)p.lp, (int)p.wp);
        _view->layout_all(layout_resion::reorder);
        break;
    case EuiNotify_Yoga_Normal_Tab_Click:
        _buttom_tab_view->select(index);
        _view->set_focus(_buttom_tab_view->get_tab_item_relview(index), element::focus_request::from_click);
        break;
    case EuiNotify_Yoga_CloseTab: {
        if (!_buttom_tab_view->is_item_closable(index)) {
            break;
        }
        _view->PostDiffStackTask([this, index] { CloseBottomApp(index); });
    } break;
    case EuiNotify_Yoga_CloseOtherTab: {
        // Keep the right-clicked tab and the two built-in tabs (indices 0 and 1).
        int itemCount = _buttom_tab_view->child_tab_count();
        for (int i = itemCount - 1; i >= 2; i--) {
            if (i != index) {
                _view->PostDiffStackTask([this, i] { CloseBottomApp(i); });
            }
        }
    } break;
    case ElementUIId_BottomTabMenu: {
        CreateBottomConsoleCmdApp(p.lp);
        h = true;
    } break;

    default: h = false; break;
    }
}

void PrettyTextContainer::HandleYogaTabNotify(const event_para& p, event_out_para&, bool& h)
{
    auto index = p.lp;
    h = true;
    switch (p.event_code)
    {
    case EuiNotify_Yoga_Tab_Drag:
        move_element(_editorApps, p.lp, p.wp);
        _editorCardView->moveChild(p.lp, p.wp);
        _editorTabTitleBar->move_child(p.lp, p.wp);
        _editorCardView->select(p.wp);
        _view->layout_all(layout_resion::reorder);
        SyncSideBarToActiveApp();
        break;
    case EuiNotify_Yoga_Normal_Tab_Click:
      SetForegroundTab(index);

        break;
    case EuiNotify_Yoga_CloseTab:
    {
      _view->PostDiffStackTask([this, index] { CloseApp(index); });
    }
        break;
    case EuiNotify_Yoga_CloseOtherTab: {
        // Keep the right-clicked tab, not the active one.
        int itemCount = _editorCardView->size();
        for (int i = itemCount - 1; i >= 0; i--)
        {
            if (i != index)
            {
                _view->PostDiffStackTask([this, i] { CloseApp(i); });
            }
        }
    } break;
    case EuiNotify_Yoga_OpenFolderAndSeclectFile: {
        auto p = _editorApps[_editorCardView->selected()]->GetCmd(EditorAppGetCmd_GetFilePath);
        if (p.type() == typeid(std::wstring)) {
            auto filePath = std::any_cast<std::wstring>(p);
            TaskManager::Singleton().PostDiffStackTask([filePath = FormatPathW(filePath, '\\')]{
                OpenFolderAndSelectFile(filePath.c_str());
             });
        }
    } break;
    case EuiNotify_Yoga_AddToApps: {
        // Use the right-clicked tab, not the active one: the menu does not switch tabs.
        if (index < 0 || index >= (int64_t)_editorApps.size()) {
            break;
        }
        auto value = _editorApps[index]->GetCmd(EditorAppGetCmd_CurrentUrl);
        if (value.type() != typeid(std::string)) {
            break;
        }
        const std::string url = std::any_cast<std::string>(value);
        if (url.empty()) {
            break;
        }
        std::wstring title;
        auto titleValue = _editorApps[index]->GetCmd(EditorAppGetCmd_GetTitle);
        if (titleValue.type() == typeid(std::wstring)) {
            title = std::any_cast<std::wstring>(titleValue);
        }
        BaseApp *apps = EditorApp_GetSpecialApp(EditorAppType_Apps);
        if (nullptr == apps) {
            LOG(WARNING) << "[PrettyText] cannot add app, Apps app unavailable, url='" << url << "'";
            break;
        }
        InvokeParas paras;
        paras.strv  = url;
        paras.wstrv = title;
        const intptr_t result = apps->Invoke(EditorAppCmd_AddApp, paras);
        if (result == 0) {
            basic_dialog::show_msg_box(*_view, button_ok, PR_STR(PR_STR_APPS_ADD_TO_APPS),
                PR_STR(PR_STR_APPS_ALREADY_EXISTS), [](int64_t, std::string&) {});
        }
        else if (result < 0) {
            LOG(WARNING) << "[PrettyText] failed to add app, url='" << url << "'";
            basic_dialog::show_msg_box(*_view, button_ok, PR_STR(PR_STR_APPS_ADD_TO_APPS),
                PR_STR(PR_STR_APPS_ADD_FAILED), [](int64_t, std::string&) {});
        }
    } break;
    case EuiNotify_Yoga_CopyUrl: {
        // Use the right-clicked tab, not the active one: the menu does not switch tabs.
        if (index >= 0 && index < (int64_t)_editorApps.size()) {
            auto value = _editorApps[index]->GetCmd(EditorAppGetCmd_CurrentUrl);
            if (value.type() == typeid(std::string)) {
                const std::string url = std::any_cast<std::string>(value);
                if (!url.empty()) {
                    const std::wstring wurl = ZW_UTF2W(url);
                    ZwClipBoard clipBoard(_view->GetHostWindow());
                    clipBoard.CopyToClipBoard(wurl.c_str(), wurl.length());
                }
            }
        }
    } break;
    case EuiNotify_Yoga_CopyFilePath: {
        auto p = _editorApps[_editorCardView->selected()]->GetCmd(EditorAppGetCmd_GetFilePath);
        if (p.type() == typeid(std::wstring)) {
            auto filePath = std::any_cast<std::wstring>(p);
            filePath = FormatPathW(filePath, '\\');
            ZwClipBoard clipBoard(_view->GetHostWindow());
            clipBoard.CopyToClipBoard(filePath.c_str(), filePath.length());
        }
    } break;
    case PrettyText_CmdCopyTerminalPath: {
        if (index < 0 || index >= (int64_t)_editorApps.size()) {
            break;
        }
        BaseApp* source = _editorApps[index];
        if (nullptr == source || EditorAppType_Cmd != source->GetAppType()) {
            break;
        }
        const std::any value = source->GetCmd(EditorAppGetCmd_ConsoleSessionState);
        if (value.type() != typeid(ConsoleSessionSnapshot)) {
            break;
        }
        std::wstring cwd = ZW_UTF2W(std::any_cast<ConsoleSessionSnapshot>(value).cwd);
        if (cwd.empty()) {
            break;
        }
        cwd = FormatPathW(cwd, '\\');
        ZwClipBoard clipBoard(_view->GetHostWindow());
        clipBoard.CopyToClipBoard(cwd.c_str(), cwd.length());
    } break;
    case PrettyText_CmdCloneConsole: {
        // Clone the right-clicked console tab: same shell, same working
        // directory, and the same foreground command when one is running.
        if (index < 0 || index >= (int64_t)_editorApps.size()) {
            break;
        }
        BaseApp* source = _editorApps[index];
        if (nullptr == source || EditorAppType_Cmd != source->GetAppType()) {
            break;
        }
        const std::any value = source->GetCmd(EditorAppGetCmd_ConsoleSessionState);
        if (value.type() != typeid(ConsoleSessionSnapshot)) {
            break;
        }
        const auto snapshot = std::any_cast<ConsoleSessionSnapshot>(value);
        EditorAppInitParas initParas(EditorAppType_Cmd, AppOpenFlags_SetFocus);
        initParas._msgPara = snapshot.shell_index;
        initParas._filePath = ZW_UTF2W(snapshot.cwd);
        if (snapshot.running_command) {
            initParas._initialCommand = snapshot.command;
        }
        CreateApp(initParas);
    } break;
    default: 
        h = false;
        break;
    }
}

void PrettyTextContainer::HandleYogaTabNewNotify(const event_para &p, event_out_para &, bool &h)
{
    auto index = p.lp;
}

int PrettyTextContainer::OnIdle(int64_t idleCnt)
{
    EditorApp_OnIdle(idleCnt);
    PrettyUtil::HttpRequestMgr::Singleton().OnIdle();
    return TRUE;
}

void PrettyTextContainer::OnActive(bool active)
{
    ZwBaseGetGlobalData()->SetIsAppActive(active);
    if (active) {
        _idleTaskId = TaskManager::Singleton().RegistIdleTask([this](int64_t idleCnt) { OnIdle(idleCnt); });
        // Coming back from the account overlay is the one moment the badge can have changed
        // while no paint happened here, so repaint the button once.
        if (nullptr != _accountButton && nullptr != GetView()) {
            GetView()->refresh(_accountButton->get_region());
        }
    } else {
        TaskManager::Singleton().UnRegistIdleTask(_idleTaskId);
    }

    // The active app must follow the window state as well: tab switches already tell the
    // apps which one is in front, but activation changes of the whole application did not,
    // so e.g. the Explorer index refresh stayed in the foreground policy while the
    // window was minimized or another program was in front.
    if (BaseApp* app = ActiveApp()) {
        app->Invoke(EditorAppCmd_SwitchForeground, { active ? 1 : 0 });
    }
}

void PrettyTextContainer::OnEditorAppNotify(EditorAppNotifySinkCmd cmd, const InvokeParas &notifyParas)
{
    switch (cmd) {
    case EditorAppNotifySinkCmd_FileModifyStatusChanged: {
        GetView()->refresh(_editorTabTitleBar->get_region());
    } break;

    case EditorAppNotifySinkCmd_SavedToFile: {
       
    } break;

    case EditorAppNotifySinkCmd_CloseApp: {
        CloseAppId(notifyParas.iv);
    } break;

    case EditorAppNotifySinkCmd_RequestExit: {
        RequestExit();
    } break;

    case EditorAppNotifySinkCmd_SwitchForground: {
       SetForegroundTab(GetAppIndex(notifyParas.iv));
    } break;
    case EditorAppNotifySinkCmd_ShowContenSearchOutput: {
        _buttom_tab_view->select(0);
        ShowBottomBar();
    } break;
    case EditorAppNotifySinkCmd_ShowViewSearchOutput: {
        _buttom_tab_view->select(1);
        ShowBottomBar();
    } break;

    case EditorAppNotifySinkCmd_FallbackToWebViewer: {
        // The native image viewer could not render the file (broken file, a ".svg" that
        // is not an SVG document, ...): reopen it with the web viewer in a new tab and
        // drop the failing one. The web viewer's path is a URL, so the duplicate-file
        // check does not match the failing tab.
        const std::wstring path = notifyParas.wstrv;
        const int64_t failedApp = notifyParas.iv;
        if (path.empty()) {
            break;
        }
        _view->PostTask([this, path, failedApp] {
            EditorAppInitParas web(EditorAppType_Setting);
            web._filePath = path;
            EditorApp_MakeWebViewerParas(web);
            if (nullptr != CreateApp(web)) {
                CloseAppId(failedApp);
            }
        });
    } break;

    default: break;
    }
}

BaseApp* PrettyTextContainer::CreateApp(const EditorAppInitParas &initParas)
{
    // The app that owns the foreground right now: it has to be told that it is being
    // replaced, otherwise its status-bar items stay behind for the incoming app.
    const int64_t prevIndex = (nullptr != _editorCardView) ? _editorCardView->selected() : -1;

    if (!initParas._filePath.empty()) {
        bool isURI    = initParas._filePath.find(L"://") != std::wstring::npos;
        std::string strFilePath = ZW_W2UTF(initParas._filePath);
        for (size_t i = 0; i < _editorApps.size(); i++) {
            bool findApp = false;
            if (!isURI)
            {
                auto p = _editorApps[i]->GetCmd(EditorAppGetCmd_GetFilePath);
                if (p.type() == typeid(std::wstring) && initParas._filePath == FormatPathW(std::any_cast<std::wstring>(p))) {
                    findApp = true;
                }
            }
            else
            {
                auto p = _editorApps[i]->GetCmd(EditorAppGetCmd_URI);
                if (p.type() == typeid(std::string)
                    && strFilePath == std::any_cast<std::string>(p)) {
                    findApp = true;
                }
            }
            
            if (findApp) {
                if (prevIndex != (int64_t)i) {
                    DeactivateApp(prevIndex);
                }
                _editorTabTitleBar->select(i);
                _editorCardView->select(i);
                _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_SwitchForeground, {1});

                if (initParas._gotoSearchOccur >= 0) {
                    auto searchApp = EditorApp_GetSpecialApp(EditorAppType_FileContentSearch);
                    if (nullptr != searchApp) {
                        InvokeParas notifyParas;
                        notifyParas.iv = initParas._gotoSearchOccur;
                        notifyParas.paras.push_back(_editorApps[_editorCardView->selected()]);
                        searchApp->Invoke(EditorAppCmd_GotoSearchOccurPos, notifyParas);
                    }
                }
                GetView()->refresh();
                SyncSideBarToActiveApp();
                return _editorApps[i];
            }
        }
    }

    BaseApp *p = EditorApp_Create(_view, initParas);
    if (nullptr == p) {
        return nullptr;
    }

    p->SetSink(this);
    element *ele    = p->GetEditorView();
    element *tabView = p->GetTabView();
    _editorTabTitleBar->AddTabView(true, tabView);
    _editorCardView->addChild(ele);
    _editorCardView->select(_editorCardView->size() - 1, false);
    _editorApps.push_back(p);
    if (prevIndex >= 0 && prevIndex < (int64_t)_editorApps.size() && _editorApps[prevIndex] != p)
    {
        DeactivateApp(prevIndex);
    }
    p->Invoke(EditorAppCmd_SwitchForeground, {1});
    if (initParas._flags & AppOpenFlags_SetFocus) {
        _view->set_focus(ele, element::focus_request::from_click);
    }
   
   
    if (!initParas._filePath.empty() &&
        (EditorAppType_FileEditor == initParas._appType ||
         EditorAppType_Markdown == initParas._appType))
    {
        std::filesystem::path filePath(initParas._filePath);
        std::wstring text = filePath.filename().wstring();

        event_out_para o;
        event_para ep(update_title, tabView->GetId());
        ep.text = ZW_W2UTF(text);
        _editorTabTitleBar->notify(ep, o);

        // Text editors (file + markdown) defer loading through the LoadFile
        // command so large files do not block view creation.
        if (IsTextEditorApp(initParas._appType))
        {
            if (GetFileLength(initParas._filePath) > 50 * 1024 * 1024)
            {
                 loading_animation::show(*_view, _editorCardView->get_region().center());
            }

            InvokeParas notifyParas;
            notifyParas.paras.push_back(initParas);
            TaskManager::Singleton().PostUITask([this, p, notifyParas]{
                p->Invoke(EditorAppCmd_LoadFile, notifyParas);
                loading_animation::hide(*_view);
            });
        }
    }
    _view->layout(_editorCardView->get_layer(), true);
    p->OnViewReady();
    SyncSideBarToActiveApp();
    return p;
}

bool PrettyTextContainer::QueryHostApp(EditorAppQueryHostCmd cmd,InvokeParas& notifyParas)
{
    switch (cmd)
    {
    case EditorAppQueryHostCmd_GetCurentEditorApp:
        if (!_editorApps.empty())
        {
            notifyParas.pv = _editorApps[_editorCardView->selected()];
            return true;
        }
        break;
    default:
        break;
    }

    return false;
}



intptr_t PrettyTextContainer::InvokeEditorApp(int64_t cmd, const InvokeParas& notifyParas)
{
  if (cmd == EditorAppInvokeCmd_OpenSetting)
  {
    OpenFile(GetAppDataFolderPath() + L"\\setting\\setting_new.json");
    return 0;
  }
  return EditorApp_Invoke(cmd,notifyParas);
}



void PrettyTextContainer::RequestExit()
{
    if (nullptr == _view) {
        LOG(ERROR) << "PrettyText: exit requested before the view exists";
        return;
    }
    ::PostMessageW(_view->GetHostWindow(), PRETTYTEXT_WM_EXIT, 0, 0);
}

void PrettyTextContainer::OnExitApp(const std::function<void()>& exitClocure)
{
    // The save prompt blocks on a nested message loop, so a second WM_CLOSE can
    // arrive while this call is still on the stack. Refuse it instead of running
    // the save prompt (and the exit closure) twice.
    if (_exiting) {
        return;
    }
    _exiting = true;
    _exitClosureRan = false;
    CancelRightPaneRelease();

    EditorApp_OnExitApp([this, exitClocure] {
        try {
            SaveAllConsoleSessions();
        } catch (const std::exception& e) {
            // Losing the snapshot must never block the user's exit.
            LOG(ERROR) << "PrettyText: failed to save console sessions: " << e.what();
        }
        _exitClosureRan = true;
        exitClocure();
    });

    // CheckFileSaveOnExit() is synchronous: by the time it returns either the
    // closure ran (exit continues) or the user cancelled (exit aborted). On the
    // cancel path nothing was persisted yet (session capture lives inside the
    // closure), so only the guard has to be rolled back for a later attempt.
    if (!_exitClosureRan) {
        _exiting = false;
        _exitClosureRan = false;
        // A cancelled restart must not turn a later normal exit into a restart.
        ZwBaseGetGlobalData()->SetIsNeedRestart(false);
        LOG(INFO) << "PrettyText: exit cancelled, exit guard reset";
    }
}

void PrettyTextContainer::SaveAllConsoleSessions()
{
    // Capture + store land here. The exit path is wired first so every later
    // change is exercised through the real shutdown sequence.
    int consoleTabs = 0;
    for (BaseApp* app : _editorApps) {
        if (nullptr == app || EditorAppType_Cmd != app->GetAppType()) {
            continue;
        }
        ++consoleTabs;

        const std::any value = app->GetCmd(EditorAppGetCmd_ConsoleSessionState);
        if (value.type() != typeid(ConsoleSessionSnapshot)) {
            continue;
        }
        const auto snapshot = std::any_cast<ConsoleSessionSnapshot>(value);
        LOG(INFO) << "[SessionRestore] captured: uri=" << snapshot.uri
                  << " session=" << snapshot.session_id
                  << " cwd=" << snapshot.cwd
                  << " running=" << snapshot.running_command
                  << " command=" << snapshot.command;
        if (snapshot.running_command) {
            EditorApp_SaveConsoleSession(snapshot);
        }
        else {
            LOG(INFO) << "[SessionRestore] tab has no running command, scene not saved";
        }
    }
    LOG(INFO) << "PrettyText: exit with " << consoleTabs << " console tab(s)";
}

void PrettyTextContainer::SetForegroundTab(int64_t index)
{
  int64_t oldSelect = _editorCardView->selected();
  if (index < 0 || index >= (int64_t)_editorApps.size())
  {
    return;
  }

  // The document tab strip is selected independently of the card view: a sidebar
  // click (or any other programmatic activation) switches the app without touching
  // it, so keep both in sync here.
  _editorTabTitleBar->select((int)index);

  if (index == oldSelect)
  {
    return;
  }

  _editorCardView->select(index);
  DeactivateApp(oldSelect);
  _editorApps[index]->Invoke(EditorAppCmd_SwitchForeground, {1});
  _view->refresh();
  SyncSideBarToActiveApp();
}

void PrettyTextContainer::DeactivateApp(int64_t index)
{
  if (index < 0 || index >= (int64_t)_editorApps.size())
  {
    return;
  }
  _editorApps[index]->Invoke(EditorAppCmd_SwitchForeground, {0});
}

BaseApp* PrettyTextContainer::ActiveApp()
{
  if (nullptr == _editorCardView || _editorApps.empty())
  {
    return nullptr;
  }
  const int select = _editorCardView->selected();
  if (select < 0 || select >= (int)_editorApps.size())
  {
    return nullptr;
  }
  return _editorApps[select];
}

bool PrettyTextContainer::ActivateAppOfType(int appType)
{
  for (size_t i = 0; i < _editorApps.size(); i++)
  {
    if (_editorApps[i]->GetAppType() == appType)
    {
      SetForegroundTab((int64_t)i);
      return true;
    }
  }
  return false;
}

void PrettyTextContainer::SelectSideTab(int index, bool openBody)
{
  if (nullptr == _sideBarTabView || index < 0 || index >= (int)_sideBarItems.size())
  {
    return;
  }

  if (openBody)
  {
    // Remember the view to return to after the Explorer tab goes away.
    const int current = _sideBarTabView->selected();
    if (SideTab_Explorer == index)
    {
      if (current >= 0 && current != SideTab_Explorer)
      {
        _lastSideTab = current;
      }
    }
    else
    {
      _lastSideTab = index;
    }
  }

  _sideBarTabView->select(index);
  for (size_t i = 0; i < _sideBarItems.size(); i++)
  {
    _sideBarItems[i]->set_cmd(set_cmd_id::value, (int)i == index);
  }

  auto ele = _view->FindControl(common_control_left_tabview);
  if (nullptr != ele && !ele->isVisible())
  {
    ele->set_visible(true);
    _view->layout(ele->get_layer(), true);
    auto leftlayout = _view->FindControl(common_control_left_layout);
    if (nullptr != leftlayout)
    {
      leftlayout->set_cmd(set_cmd_id::value, true);
    }
  }
  _view->refresh();

  if (openBody && SideTab_Explorer == index)
  {
    if (!ActivateAppOfType(EditorAppType_Explorer))
    {
      OpenApp(EditorAppType_Explorer);
    }
  }
}

void PrettyTextContainer::SyncSideBarToActiveApp()
{
  if (_syncingSideBar || nullptr == _sideBarTabView || _sideBarItems.empty())
  {
    return;
  }

  auto* app = ActiveApp();
  const bool isExplorer =
      (nullptr != app) && (EditorAppType_Explorer == app->GetAppType());
  const int current = _sideBarTabView->selected();

  if (isExplorer)
  {
    if (SideTab_Explorer == current)
    {
      return;
    }
    if (current >= 0 && current < (int)_sideBarItems.size())
    {
      _lastSideTab = current;
    }
    _syncingSideBar = true;
    SelectSideTab(SideTab_Explorer, false);
    _syncingSideBar = false;
    return;
  }

  if (SideTab_Explorer != current)
  {
    return;
  }
  _syncingSideBar = true;
  SelectSideTab(SideTab_Explorer == _lastSideTab ? SideTab_NoteBook : _lastSideTab, false);
  _syncingSideBar = false;
}

void PrettyTextContainer::InitMenuHander(view &view_)
{
    view_.RegisterEventHandler(0, PrettyText_CmdNewFile,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            EditorAppInitParas initParas(EditorAppType_FileEditor,AppOpenFlags_NewFile | AppOpenFlags_SetFocus);
            OpenFile(initParas);
            h = true;
        });

    view_.RegisterEventHandler(0, PrettyText_CmdConsole,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            EditorAppInitParas initParas(EditorAppType_Cmd, AppOpenFlags_SetFocus);
            initParas._msgPara = p.lp;
            // A caller that remembers the directory (the Home app's recent
            // terminals) hands it over; otherwise start where the editor is.
            std::string cwd;
            if (!p.custom_paras.empty() && p.custom_paras[0].type() == typeid(std::string)) {
                cwd = std::any_cast<std::string>(p.custom_paras[0]);
            }
            if (!cwd.empty()) {
                initParas._filePath = ZW_UTF2W(cwd);
            }
            else {
                auto apps = EditorApp_GetSpecialApp(EditorAppType_FileDirTree);
                if (nullptr != apps) {
                    initParas._filePath = std::any_cast<std::wstring>(apps->GetCmd(EditorAppGetCmd_GetFilePath));
                }
            }
            // custom_paras[1] carries the long command saved at the previous
            // exit (Home's one-shot scene restore).
            if (p.custom_paras.size() > 1 &&
                p.custom_paras[1].type() == typeid(std::string)) {
                initParas._initialCommand = std::any_cast<std::string>(p.custom_paras[1]);
                LOG(INFO) << "[SessionRestore] host open console: cwd='" << cwd
                          << "' restore cmd='" << initParas._initialCommand << "'";
            }
            CreateApp(initParas);
            h = true;
        });

    // The editor-app layer asks for a console tab without knowing the host's own
    // command ids; forward it to the handler above. A command travels as
    // (event_code 0, event_src_id = command id), the same shape the shortcut
    // manager and the menus use.
    view_.RegisterEventHandler(EditorAppNotify_OpenConsole, 0,
        [&view_](const event_para &p, event_out_para &, bool &h) {
            event_para cmd(0, PrettyText_CmdConsole, p.lp);
            cmd.custom_paras = p.custom_paras;
            view_.notify(cmd);
            h = true;
        });

    view_.RegisterEventHandler(0, PrettyText_CmdOpenFile,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
        _view->PostTask([this] {
            std::map<std::string, std::string> fileTypes;
            EditorApp_GetAllFileTypes(fileTypes);
            const auto files = OpenSelectFileDlgAndSelectFile(L"", fileTypes, false, _view->GetHostWindow());
            std::wstring filePath = files.empty() ? L"" : files.front();
            OpenFile(filePath);
            });
            h = true;
        });

    view_.RegisterEventHandler(0, PrettyText_CmdOpenUrl,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            h = true;
            if (basic_dialog::is_show_dialog()) {
                return;
            }
            auto dialog = new basic_dialog(_view);
            dialog->dialog_item_click([this](int64_t btn_id, std::string& text) {
                if (btn_id != common_control_ok) {
                    return;
                }
                const size_t begin = text.find_first_not_of(" \t\r\n");
                if (begin == std::string::npos) {
                    return;
                }
                const size_t end = text.find_last_not_of(" \t\r\n");
                std::string url = text.substr(begin, end - begin + 1);
                if (url.find("://") == std::string::npos) {
                    url = "https://" + url;
                }
                // Deferred so the dialog is removed before the new tab takes focus;
                // check_hide_dialog() clears the focus right after this callback.
                _view->PostTask([this, url]() {
                    EditorAppInitParas initParas(EditorAppType_WebApp, AppOpenFlags_SetFocus);
                    initParas._filePath = ZW_UTF2W(url);
                    CreateApp(initParas);
                });
            });
            basic_dialog::show_dialog(dialog,
                {button_ok | button_cancel | button_edit, PR_STR(PR_STR_COMMON_OPEN_URL), "",
                 {"", "https://"}});
        });

    view_.RegisterEventHandler(0, PrettyText_CmdQuickOpen,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            if (EditorApp_ShowGlobalSearch(true))
            {
                o.return_code = element_ret_success;
            }
            h = true;
        });

    view_.RegisterEventHandler(0, PrettyText_CmdCloseGlobalSearch,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            if (EditorApp_ShowGlobalSearch(false)) {
                o.return_code = element_ret_success;
            }
            h = true;
        });

    view_.RegisterEventHandler(0, PrettyText_CmdExit,
        [this](const event_para &p, event_out_para &o, bool &h) mutable {
            // Exit must not go through WM_CLOSE: that now only hides the window.
            RequestExit();
            h = true;
        });

        view_.RegisterEventHandler(0, PrettyText_CmdSaveFile,
            [this](const event_para &p, event_out_para &o, bool &h) mutable {
                if (!_editorApps.empty())
                {
                    _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_Savefile, {});
                }
                h = true;
        });

        view_.RegisterEventHandler(0, PrettyText_CmdSetting,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                //initParas._filePath = L"http://localhost:5173/settings/"; 
                initParas._filePath = L"https://prettytext.localhost/settings"; 
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdHome,
            [this](const event_para &p, event_out_para &, bool &h) mutable {
                if (!ActivateAppOfType(EditorAppType_Home))
                {
                    EditorAppInitParas initParas(EditorAppType_Home, AppOpenFlags_SetFocus);
                    CreateApp(initParas);
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdReaderApp,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/reader";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdTaskManager,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/taskmanager";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdExplorer,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                // Reuse the existing tab when one is already open.
                if (!ActivateAppOfType(EditorAppType_Explorer))
                {
                    EditorAppInitParas initParas(EditorAppType_Explorer, AppOpenFlags_SetFocus);
                    CreateApp(initParas);
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdGifRecorder,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/gifrecorder";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdTodoApp,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/todo";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdCalendar,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/calendar";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdImageViewer,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/imageviewer";
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdFileUnlock,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = L"https://prettytext.localhost/fileunlock";
                CreateApp(initParas);
                h = true;
            });
        view_.RegisterEventHandler(0, PrettyText_CmdDiskCleanup,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                EditorAppInitParas initParas(EditorAppType_Setting, AppOpenFlags_SetFocus);
                initParas._filePath = WebAppPageUrl(L"diskcleanup");
                CreateApp(initParas);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdLockScreen,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                _disableScreenLock = !_disableScreenLock;
                if (_disableScreenLock) {
                    ::SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
                }
                else {
                    ::SetThreadExecutionState(ES_CONTINUOUS);
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdSecondaryDisplayDdcCi,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                ToggleSecondaryDisplay(SecondaryDisplayMode::ddcCi);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdSecondaryDisplayDetach,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                ToggleSecondaryDisplay(SecondaryDisplayMode::detach);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdRepairClipboard,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                HWND hwnd = ::GetOpenClipboardWindow();
                if (hwnd != NULL) {
                    DWORD pid = 0;
                    ::GetWindowThreadProcessId(hwnd, &pid);
                    if (pid != 0 && pid != ::GetCurrentProcessId()) {
                        HANDLE hProcess = ::OpenProcess(PROCESS_TERMINATE, FALSE, pid);
                        if (hProcess != NULL) {
                            ::TerminateProcess(hProcess, 0);
                            ::CloseHandle(hProcess);
                        }
                    }
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdColorPicker,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                LaunchExternalTool(L"PrettyColorPicker.exe");
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdScreenCapture,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                LaunchExternalTool(L"PrettyScreenShot.exe");
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdToTraditional,
            [this](const event_para &p, event_out_para &, bool &h) mutable {
                if (BaseApp *app = ActiveApp()) {
                    app->Invoke(EditorAppCmd_ConvertToTraditional, {});
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdToSimplified,
            [this](const event_para &p, event_out_para &, bool &h) mutable {
                if (BaseApp *app = ActiveApp()) {
                    app->Invoke(EditorAppCmd_ConvertToSimplified, {});
                }
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdOpenLogFile,
            [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
                OpenFile(logging::GetLogFileFullPath());
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdExitIndexService,
            [this](const event_para &p, event_out_para &, bool &h) mutable {
                // Async: the handshake runs through UI-thread callbacks and never blocks
                // the message pump; the failure box is shown from the completion callback.
                EditorApp_RequestIndexServiceShutdown([this](bool ok, const std::string& err) {
                    if (!ok) {
                        LOG(WARNING) << "index service shutdown request failed: " << err;
                        basic_dialog::show_msg_box(*_view, button_ok,
                            PR_STR(PR_STR_HELP_EXIT_INDEX_SERVICE),
                            PrettyRes_Format(PR_STR_EXPLORER_SERVICE_ERROR, { err }),
                            [](int64_t, std::string&) {}, 400.f);
                    }
                });
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdVersion,
            [&view_](const event_para &p, event_out_para &, bool &h) mutable {
                std::string msg = PrettyRes_Format(PR_STR_VERSION_INFO, { CLIENT_VERSION, GIT_COMMIT_HASH, BUILD_TIME });

                basic_dialog::show_msg_box(view_, button_ok, PR_STR(PR_STR_HELP_VERSION),
                   msg, [](int64_t, std::string&) {}, 400.f);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdCustom,
            [&view_](const event_para &p, event_out_para &, bool &h) mutable {
                std::string msg = PrettyRes_Format(PR_STR_VERSION_INFO, { CLIENT_VERSION, GIT_COMMIT_HASH, BUILD_TIME });

                basic_dialog::show_msg_box(
                    view_, button_ok, PR_STR(PR_STR_HELP_VERSION), msg, [](int64_t, std::string &) {}, 400.f);
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdSaveAsFile,
            [this](const event_para &p, event_out_para &o, bool &h) mutable {
                _view->PostTask([this] {
                    auto p = _editorApps[_editorCardView->selected()]->GetCmd(EditorAppGetCmd_GetFilePath);
                    std::wstring path;
                    if (p.type() == typeid(std::wstring)) {
                        path = std::any_cast<std::wstring>(p);
                        path = FormatPathW(path, '\\');
                        std::map<std::string, std::string> fileTypes;
                        EditorApp_GetAllFileTypes(fileTypes);

                        SaveFileEncodingChoice encoding;
                        BuildSaveEncodingChoice(encoding);

                        std::wstring filePath = ShowSaveFileDialog(path, fileTypes, _view->GetHostWindow(), &encoding);
                        if (filePath.empty()) {
                            return;
                        }

                        InvokeParas notifyParas;
                        notifyParas.wstrv = FormatPathW(filePath);
                        notifyParas.paras.push_back(encoding.codePage);
                        notifyParas.paras.push_back(encoding.hasBom);
                        _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_SaveAsfile, notifyParas);
                    }
                });
                h = true;
            });

        view_.RegisterEventHandler(0, PrettyText_CmdHideSearch,
            [this](const event_para &p, event_out_para &o, bool &h) mutable {
                auto viewSearch = EditorApp_GetSpecialApp(EditorAppType_ViewSearch);
                viewSearch->Invoke(EditorAppCmd_HidePlane, {});
                h = true;
            });

}

void PrettyTextContainer::BuildSaveEncodingChoice(SaveFileEncodingChoice& choice)
{
    BaseApp* app = _editorApps[_editorCardView->selected()];
    if (nullptr == app) {
        return;
    }

    int          currentCodePage = editor_model::FILE_ENCODE_NONE;
    std::wstring currentName;
    auto info = app->GetCmd(EditorAppGetCmd_GetFileInfo);
    if (info.type() == typeid(editor_model::FileInfo)) {
        const auto& fileInfo = std::any_cast<const editor_model::FileInfo&>(info);
        currentCodePage      = fileInfo.codePage;
        currentName          = fileInfo.encodeName;
        choice.hasBom        = fileInfo.bHasBom;
    }

    auto codePages = app->GetCmd(EditorAppGetCmd_GetCodepageInfos);
    if (codePages.type() == typeid(std::vector<editor_model::CodepageInfo>)) {
        const auto& list = std::any_cast<const std::vector<editor_model::CodepageInfo>&>(codePages);
        for (const auto& entry : list) {
            choice.encodings.push_back({entry.codePage, entry.name, false});
            if (editor_model::FILE_ENCODE_UTF8 == entry.codePage) {
                // UTF-8 is the only list entry whose BOM is optional, and the
                // dialog cannot grey a control out once it is open, so the BOM
                // variant gets its own item.
                choice.encodings.push_back({entry.codePage, entry.name + L" + BOM", true});
            }
        }
    }

    // A document may well be in an encoding the list does not carry (GB18030,
    // UTF-16 ...): keep it selectable so an untouched dialog saves as before.
    if (editor_model::FILE_ENCODE_NONE != currentCodePage && !currentName.empty()) {
        const auto it = std::find_if(choice.encodings.begin(), choice.encodings.end(),
            [&](const SaveFileEncoding& e) {
                return e.codePage == currentCodePage && e.hasBom == choice.hasBom;
            });
        if (it == choice.encodings.end()) {
            choice.encodings.insert(choice.encodings.begin(),
                                    {currentCodePage, currentName, choice.hasBom});
        }
    }

    choice.codePage = currentCodePage;
    choice.title    = ZW_UTF2W(PR_STR(PR_STR_COMMON_ENCODING));
}

void PrettyTextContainer::LaunchExternalTool(const std::wstring& exeName)
{
    wchar_t exePath[MAX_PATH] = { 0 };
    if (::GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) {
        return;
    }
    std::wstring dir(exePath);
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        dir = dir.substr(0, pos + 1);
    }
    std::wstring toolPath = dir + exeName;
    ::ShellExecuteW(nullptr, L"open", toolPath.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
}

void PrettyTextContainer::ToggleSecondaryDisplay(SecondaryDisplayMode mode)
{
    auto method_of = [](SecondaryDisplayMode value) {
        return value == SecondaryDisplayMode::ddcCi ? ZwMonitorPowerMethod_DdcCi
                                                    : ZwMonitorPowerMethod_DisplayConfig;
    };

    ZwMonitorPowerResult result{};
    if (_secondaryDisplayMode == mode) {
        result = ZwMonitorPower::TurnOnSecondaryDisplays(method_of(mode));
        if (result.success) {
            _secondaryDisplayMode = SecondaryDisplayMode::none;
        }
    }
    else {
        // Only one route can be active at a time. Reattach the displays first,
        // otherwise the new route has nothing to reach.
        if (_secondaryDisplayMode != SecondaryDisplayMode::none) {
            const ZwMonitorPowerResult restored =
                ZwMonitorPower::TurnOnSecondaryDisplays(method_of(_secondaryDisplayMode));
            if (!restored.success) {
                LOG(ERROR) << "PrettyText: cannot restore the secondary displays: " << restored.message;
                return;
            }
            _secondaryDisplayMode = SecondaryDisplayMode::none;
        }

        move_window_to_primary_monitor(_view->GetHostWindow());
        result = ZwMonitorPower::TurnOffSecondaryDisplays(method_of(mode));
        if (result.success) {
            _secondaryDisplayMode = mode;
        }
    }

    if (!result.success) {
        LOG(ERROR) << "PrettyText: secondary display switch failed: " << result.message;
    }
}

void PrettyTextContainer::UpdateMenu(basic_menu *menu)
{
    if (nullptr == menu) {
        return;
    }
    if (menu->menu_id() == ElementUIId_DocTabAddMenu) {
        std::vector<std::string> items = EditorApp_GetRecentOpenFiles();
        if (items.empty()) {
            return;
        }
        auto recentFiles = menu->get_item(5);
        recentFiles->child_menu(
            basic_menu::make_text_menu(*GetView(), EditorAppId_CmdRecentFile, items, false, 700.f));
     }
    if (menu->menu_id() == PrettyText_MainMenuFile) {
        auto saveItem   = menu->get_item(3);
        auto saveAsItem = menu->get_item(4);
        if (!_editorApps.empty()) {
            auto canSave      = _editorApps[_editorCardView->selected()]->GetCmd(EditorAppGetCmd_CanSave);
            bool canSaveValue = canSave.type() == typeid(bool) && std::any_cast<bool>(canSave);
            saveItem->enabled(canSaveValue);
        }
        else {
            saveItem->enabled(false);
            saveAsItem->enabled(false);
        }

        std::vector<std::string> items = EditorApp_GetRecentOpenFiles();
        if (items.empty()) {
            return;
        }
        auto recentFiles = menu->get_item(5);
        recentFiles->child_menu(basic_menu::make_text_menu(*GetView(), EditorAppId_CmdRecentFile, items,false, 700.f));
    }
    if (menu->menu_id() == PrettyText_MainMenuTool) {
        auto lockScreen = menu->get_item(0);
        lockScreen->checked(_disableScreenLock); 
        auto secondaryDisplay = menu->get_item(1);
        secondaryDisplay->checked(_secondaryDisplayMode != SecondaryDisplayMode::none);
        if (auto* childMenu = secondaryDisplay->child_menu()) {
            if (auto* ddcItem = childMenu->get_item(0))
                ddcItem->checked(_secondaryDisplayMode == SecondaryDisplayMode::ddcCi);
            if (auto* detachItem = childMenu->get_item(1))
                detachItem->checked(_secondaryDisplayMode == SecondaryDisplayMode::detach);
        }
    }
}


void PrettyTextContainer::ShowAccountOverlay()
{
    if (nullptr == _view || nullptr != _accountOverlay) {
        return;
    }

    _accountOverlay = new account_overlay(
        _view,
        [this]() { CloseAccountOverlay(); },
        [this]() {
            // Signing in or out repaints the title bar badge right away.
            if (nullptr != _accountButton && nullptr != _view) {
                _view->refresh(_accountButton->get_region());
            }
        });
    _accountOverlay->present();
}

void PrettyTextContainer::CloseAccountOverlay()
{
    account_overlay* overlay = _accountOverlay;
    if (nullptr == overlay || nullptr == _view) {
        return;
    }
    _accountOverlay = nullptr;

    // The modal shell already dropped the keyboard focus that pointed into it.
    auto* view_ = _view;
    view_->remove(overlay);
    view_->PostDiffStackTask([overlay]() { delete overlay; });

    if (nullptr != _accountButton) {
        view_->refresh(_accountButton->get_region());
    }
    view_->refresh();
}

void PrettyTextContainer::SetRightPaneVisible(bool visible)
{
    auto ele = _view->FindControl(common_control_right_view);
    if (nullptr == ele) {
        return;
    }
    ele->set_visible(visible);

    if (visible) {
        auto webview = _view->FindControl(common_control_right_webview);
        if (nullptr != webview) {
            const bool isCreated =
                std::any_cast<bool>(webview->get_cmd(get_cmd_id::webview_created));
            if (!isCreated) {
                // The AI assistant page is this pane's content; it is loaded once and
                // then kept alive with the webview.
                webview->set_cmd(set_cmd_id::url, std::string("https://prettytext.localhost/ai"));
                //webview->set_cmd(set_cmd_id::url, std::string("http://localhost:5173/ai/"));
            }
        }
    }

    _view->layout(ele->get_layer(), true);

    if (visible) {
        CancelRightPaneRelease();
    } else {
        ScheduleRightPaneRelease();
    }
}

// Releasing the webview drops its renderer, which is the bulk of what a hidden page still
// holds. The delay keeps a pane the user only toggles off for a moment from reloading.
void PrettyTextContainer::ScheduleRightPaneRelease()
{
    constexpr int kReleaseDelayMs = 5 * 60 * 1000;
    if (_rightPaneReleaseTask >= 0) {
        return;
    }
    const std::shared_ptr<bool> alive = _alive;
    _rightPaneReleaseTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        -1, kReleaseDelayMs, [this, alive] {
            if (nullptr == alive || !*alive) {
                return;
            }
            _rightPaneReleaseTask = -1;
            ReleaseRightPaneWebView();
        });
}

void PrettyTextContainer::CancelRightPaneRelease()
{
    if (_rightPaneReleaseTask < 0) {
        return;
    }
    TaskManager::Singleton().CancelDelayTask(_rightPaneReleaseTask);
    _rightPaneReleaseTask = -1;
}

void PrettyTextContainer::ReleaseRightPaneWebView()
{
    auto pane = _view->FindControl(common_control_right_view);
    if (nullptr == pane || pane->is_visible()) {
        return;
    }

    auto control = dynamic_cast<element_ui::webview*>(
        _view->FindControl(common_control_right_webview));
    if (nullptr == control) {
        return;
    }

    control->ReleaseWebView();
    LOG(INFO) << "AI pane: released the idle webview";
}

void PrettyTextContainer::InitEventHander(view &view_)
{
    shortcut_mgr::instance().Register("ctrl+o", PrettyText_CmdOpenFile);
    shortcut_mgr::instance().Register("ctrl+p", PrettyText_CmdQuickOpen);
    shortcut_mgr::instance().Register("esc", PrettyText_CmdCloseGlobalSearch);
    shortcut_mgr::instance().Register("ctrl+n", PrettyText_CmdNewFile);
    shortcut_mgr::instance().Register("ctrl+s", PrettyText_CmdSaveFile);
    shortcut_mgr::instance().Register("ctrl+shift+s", PrettyText_CmdSaveAsFile);
    shortcut_mgr::instance().Register("ctrl+shift+f", PrettyText_CmdHideSearch);
    shortcut_mgr::instance().Register("ctrl+alt+e", PrettyText_CmdExplorer);
    shortcut_mgr::instance().Register("ctrl+alt+h", PrettyText_CmdHome);
    shortcut_mgr::instance().Register("alt+q", PrettyText_CmdExit);

    InitMenuHander(view_);
    view_.RegisterEventHandler(EditorAppNotify_OpenFile, 0,
        [this](const event_para &p, event_out_para &, bool &h) {
            EditorAppInitParas initParas(EditorAppType_FileEditor, AppOpenFlags_SetFocus);
            initParas._filePath        = ZW_UTF2W(p.text);
            initParas._gotoSearchOccur = (int)p.lp;
            OpenFile(initParas);
            h = true;
        });

  view_.RegisterEventHandler(EditorAppNotify_OpenApp, 0,
      [this](const event_para &p, event_out_para &, bool &h) {
          const int appType = (int)p.lp;
          // Reuse an already-open tab instead of stacking duplicates.
          if (!ActivateAppOfType(appType)) {
              EditorAppInitParas initParas(appType, AppOpenFlags_SetFocus);
              CreateApp(initParas);
          }
          h = true;
      });

  view_.RegisterEventHandler(EditorAppNotify_OpenWebApp, 0,
      [this](const event_para &p, event_out_para &, bool &h) {
          EditorAppInitParas initParas(EditorAppType_WebApp, AppOpenFlags_SetFocus);
          initParas._filePath = ZW_UTF2W(p.text);
          initParas._title = std::any_cast<std::string>(p.custom_paras[0]);
          CreateApp(initParas);
          h = true;
      });

  view_.RegisterEventHandler(EditorAppNotify_SetBottomTabViewSelectItem, 0,
    [this](const event_para& p, event_out_para&, bool& h) {
      _buttom_tab_view->select((int)p.lp);
      ShowBottomBar();
      h = true;
    });

  view_.RegisterEventHandler(0, ElementUIId_DocTabFileMenu,
    [this](const event_para& p, event_out_para& o, bool& h) mutable {
      HandleYogaTabNotify(p, o, h);
    });

  view_.RegisterEventHandler(0, ElementUIId_DocTabAddMenu,
    [this](const event_para &p, event_out_para &o, bool &h) mutable { HandleYogaTabNewNotify(p, o, h); });

  view_.RegisterEventHandler(0, ElementUIId_DocTabBar,
    [this](const event_para &p, event_out_para &o, bool &h) mutable { HandleYogaTabNotify(p, o, h); });

  view_.RegisterEventHandler(0, ElementUIId_BottomTabBar,
      [this](const event_para &p, event_out_para &o, bool &h) mutable { HandleBottomTabNotify(p, o, h); });
  view_.RegisterEventHandler(0, ElementUIId_BottomTabMenu,
      [this](const event_para& p, event_out_para& o, bool& h) mutable { HandleBottomTabNotify(p, o, h); });

  view_.RegisterEventHandler(win_dropfiles, 0,
    [this](const event_para& p, event_out_para& o, bool& h) mutable {

      auto filePaths = std::any_cast<std::vector<std::wstring>>(p.custom_paras[0]);

      // Apps dropped out of the Apps tree carry apps:// pseudo-paths; open them as
      // apps no matter which tab is active.
      if (!filePaths.empty()) {
        bool hasAppLink = false;
        for (const auto& filePath : filePaths) {
          if (0 == filePath.rfind(L"apps://", 0)) {
            hasAppLink = true;
            OpenFile(filePath);
          }
        }
        if (hasAppLink) {
          return;
        }
      }

      if (!_editorApps.empty())
      {
        InvokeParas notifyParas;
        notifyParas.paras.push_back(p.custom_paras[0]);
        notifyParas.pt = p.pt;
        if (0 < _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_DropFiles, notifyParas))
        {
          return;
        }
      }

      for (auto& filePath : filePaths)
      {
        if (!PathIsDirectory(filePath.c_str())) {
          OpenFile(filePath);
        }
      }
    });


  view_.RegisterEventHandler(element_value_change, common_control_left_layout,
    [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
      auto ele = _view->FindControl(common_control_left_tabview);
      if (nullptr != ele) {
        ele->set_visible(p.lp);
       
        _view->layout(ele->get_layer(), true);
      }
      h = true;
    });

  view_.RegisterEventHandler(element_select, PrettyText_IdBottomTabHeader,
      [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
          if (p.lp != 2)
          {
              return ;
          }
          view_.PostTask([this]{
              CreateBottomConsoleCmdApp(0); 
           });
     
          h = true;
      });

  

  view_.RegisterEventHandler(element_value_change, common_control_right_layout,
      [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
          SetRightPaneVisible(p.lp != 0);
          h = true;
      });

  // The home page's AI button opens the same pane as the title-bar toggle.
  view_.RegisterEventHandler(EditorAppNotify_OpenAIPane, 0,
      [this](const event_para &p, event_out_para &, bool &h) {
          SetRightPaneVisible(true);
          // Keep the toggle's own state (and the filled bar it draws) in sync.
          auto toggle = _view->FindControl(common_control_right_layout);
          if (nullptr != toggle) {
              toggle->set_cmd(set_cmd_id::value, true);
          }
          // A question came with the notification: ping the page so it pulls it now. A
          // page that is still loading ignores the ping and pulls on mount instead.
          if (!p.text.empty()) {
              auto* control = dynamic_cast<element_ui::webview*>(
                  _view->FindControl(common_control_right_webview));
              if (nullptr != control && nullptr != control->get_webview()) {
                  control->get_webview()->ExecuteJavascript(
                      L"window.dispatchEvent(new Event('nova-ping'))");
              }
          }
          h = true;
      });

  view_.RegisterEventHandler(element_value_change, common_control_bottom_layout,
    [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
      auto ele = _view->FindControl(common_control_bottom_tabview);
      if (nullptr != ele) {
        ele->set_visible(p.lp);
        _view->layout(ele->get_layer(), true);
      }
      h = true;
    });



  

  // view_.RegisterEventHandler(select_menu_item, _searchBar->GetId(),
  //     [&view_, this](const event_para& p, event_out_para& o, bool& h) mutable {
  //
  //         if (_editorApps.empty())
  //         {
  //             return;
  //         }
  //         editor_model::SearchInputPara searchPara;
  //         searchPara.searchText = ZW_UTF2W(p.text);
  //         InvokeParas notifyParas;
  //         notifyParas.paras.push_back(searchPara);
  //         notifyParas.pt = p.ctx->bounds.top_left();
  //         _editorApps[_editorTabView->selected()]->Invoke(EditorAppCmd_Search, notifyParas);
  //         h = true;
  //     });

  // view_.RegisterEventHandler(click_edit_dropdown, _searchBar->GetId(),
  //     [&view_, this](const event_para &p, event_out_para &o, bool &h) mutable {
  //         o.return_code = element_ret_success;
  //         if (_editorApps.empty())
  //         {
  //             return;
  //         }
  //         editor_model::SearchInputPara searchPara;
  //         std::string text;

  //        view_.GetControlValue(_searchBar->GetId(), text);
  //        searchPara.searchText = ZW_UTF2W(text);
  //        InvokeParas notifyParas;
  //        notifyParas.paras.push_back(searchPara);
  //        notifyParas.pt = p.ctx->bounds.top_left();
  //        _editorApps[_editorTabView->selected()]->Invoke(EditorAppCmd_Search, notifyParas);
  //    });

  view_.RegisterEventHandler(element_click, common_control_report_issue,
      [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
          ::ShellExecuteW(nullptr, L"open", L"https://github.com/zprettytext/zprettyui/issues",
              nullptr, nullptr, SW_SHOWNORMAL);
          h = true;
      });

  view_.RegisterEventHandler(element_click, element_ui::common_control_account,
      [this](const event_para &p, event_out_para &, bool &h) mutable {
          ShowAccountOverlay();
          h = true;
      });

  view_.RegisterEventHandler(element_click, common_control_search_next,
    [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
      if (_editorApps.empty()) {
        return;
      }
      editor_model::SearchInputPara searchPara;
      std::string text;

      view_.GetControlValue(EditorAppControlId_ViewSearch, text);
      searchPara.searchText = text;
      InvokeParas notifyParas;
      notifyParas.paras.push_back(searchPara);
      _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_SearchNext, notifyParas);
      h = true;
    });

  view_.RegisterEventHandler(element_click, common_control_search_prev,
    [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
      if (_editorApps.empty()) {
        return;
      }
      editor_model::SearchInputPara searchPara;
      std::string text;

      view_.GetControlValue(EditorAppControlId_ViewSearch, text);
      searchPara.searchText = text;
      InvokeParas notifyParas;
      notifyParas.paras.push_back(searchPara);
      _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_SearchPrev, notifyParas);
      h = true;
    });

  view_.RegisterEventHandler(element_click, common_control_show_replace,
      [&view_, this](const event_para &p, event_out_para &, bool &h) mutable {
          
          auto app = EditorApp_GetSpecialApp(EditorAppType_ViewSearch);
          app->Invoke(EditorAppCmd_TaggleReplace, {}); // Pass an empty InvokeParas
          h = true;
      });
}

void PrettyTextContainer::CreateBottomConsoleCmdApp(int index)
{
    EditorAppInitParas initParas(EditorAppType_Cmd, AppOpenFlags_DisableUri | AppOpenFlags_ShowBottom);
    initParas._msgPara = index;

    int selected = _editorCardView->selected();
    if (selected >= 0 && selected < _editorApps.size()) {
        auto pp = _editorApps[selected]->GetCmd(EditorAppGetCmd_GetFilePath);
        if (pp.type() == typeid(std::wstring)) {
            auto filePath       = std::any_cast<std::wstring>(pp);
            initParas._filePath = FormatPathW(std::filesystem::path(filePath).parent_path().wstring(), '\\');
        }
    }
    else
    {
        auto apps = EditorApp_GetSpecialApp(EditorAppType_FileDirTree);
        if (nullptr != apps) {
            InvokeParas notifyParas;
            initParas._filePath = std::any_cast<std::wstring>(apps->GetCmd(EditorAppGetCmd_GetFilePath));
        }
    }

    BaseApp *p = EditorApp_Create(_view, initParas);
    if (nullptr == p) {
        return;
    }
    auto appView = p->GetEditorView();
    p->SetSink(this);
    _view->set_focus(appView, element::focus_request::from_click);
   
    _buttom_tab_view->add_item(appView, true, false);
    _view->layout(_buttom_tab_view, true);
    p->OnViewReady();
}

//bool PrettyTextContainer::OnGetWebViewCreatePara(HWND &parent, IDCompositionVisual *&rootVisual)
//{
//  parent = _view->GetHostWindow();
//  rootVisual = (IDCompositionVisual*)_view->GetRootVisual();
//  return true;
//}
//
//void PrettyTextContainer::OnNavigateFinish(int errorCode, int httpStatus)
//{
//    TaskManager::Singleton().PostUITask([this]() { loading_animation::hide(*_view); });
//}
//
//void PrettyTextContainer::OnUnifyWebViewInstanceCreated(bool success)
//{
//    TaskManager::Singleton().PostUITask(
//        [this]() { loading_animation::show(*_view, _sidebarWebView->get_region().center(), false); });
//}

} // namespace cycfi::elements
