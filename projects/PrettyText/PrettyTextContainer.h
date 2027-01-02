#pragma once
#include <elements/elementui.hpp>
#include <elements/support/resource_paths.hpp>
#include "ElementUI/include/ElementUI.h"
#include "editor/model/EditorModel.h"
#include "ui/SideBar.h"
#include "PrettyUtils/ui/webview/MsEdgeWebView2.h"

namespace editor_app { class QuickOpenPlane; }

// Encoding controls of the save dialog (PrettyUtils/helper/ZwWinApiHelp.h).
struct SaveFileEncodingChoice;

namespace cycfi::elements
{
class account_overlay;

struct ELEMENT_CLASS yoga_bar_button : button_styler_base
{
  enum tyoga_bar_button_type { none, close, restore, minisize };
  yoga_bar_button(tyoga_bar_button_type type) : _type(type)
  {
    switch (type) {
    case cycfi::elements::title_bar_button::close: set_id(common_control_titlebar_close); break;
    case cycfi::elements::title_bar_button::restore: set_id(common_control_titlebar_restore); break;
    case cycfi::elements::title_bar_button::minisize: set_id(common_control_titlebar_minisize); break;
    default: break;
    }
  }
  view_limits limits(context const& ctx) const override
  {
    if (_type == minisize) {
      return { {44, 35}, {1144, 1135} };
    }
    else if (_type == close) {
      return {{200, 35}, {200, 35}};
    }
    else {
      return { {44, 35}, {44, 35} };
    }
    
  }
  void draw(context const& ctx)
  {
    if (_type == minisize)
    {
      ctx.canvas.SetColor(rgba(65, 66, 0, 255));
    }
    else if (_type == close) {
      ctx.canvas.SetColor(rgba(255, 255, 255, 255));
    }
    else
    {
      ctx.canvas.SetColor(rgba(0, 0, 67, 255));
    }
    
    ctx.canvas.FillRect(_region);
  }
  tyoga_bar_button_type _type = none;
};

  class PrettyTextContainer:public app,public BaseAppSink
  {
  public:
    PrettyTextContainer(std::string name, view* view_);
    // Cancels the pending AI-pane release timer; app's destructor is not virtual.
    ~PrettyTextContainer();
   
    void make_title_bar(const std::string& title,view& view_);
    void make_controls(view& view_);
    void InitEventHander(view& view_);

    void CreateBottomConsoleCmdApp(int index);


    void InitView(view& view_);
    void OpenFile(const EditorAppInitParas& initParas);
    void OpenFile(const std::wstring& path);
    BaseApp* CreateApp(const EditorAppInitParas& initParas);
    void CloseApp(int index);
    view* GetView() { return _view; }
    int  OnIdle(int64_t idleCnt);

    void SendTelemetry();

    void OnActive(bool active);
    void OnExitApp(const std::function<void()>& exitClocure);
    // Asks the main window to run the exit path. Posted, not executed inline, so
    // the dialog that raised the request can close before the save prompt opens.
    void RequestExit();
    // Captures every console tab's scene for the next launch. Called from the
    // exit closure before stop(); the user-cancel path never reaches it.
    void SaveAllConsoleSessions();
    void OpenApp(int appType);
    void HandleYogaTabNotify(const event_para& p, event_out_para&, bool& h);

    void SetForegroundTab(int64_t index);
    // Tells the app at `index` that it is losing the foreground: apps clear the shared
    // status-bar items on switch-away and republish their own when they become foreground.
    void DeactivateApp(int64_t index);
    // Selects a sidebar tab; `openBody` also opens/activates the Explorer app.
    void SelectSideTab(int index, bool openBody);
    // Shows/hides the right-hand AI pane; the title-bar toggle and the home page's
    // AI button both end up here.
    void SetRightPaneVisible(bool visible);
    // Frees the AI pane's webview after it has stayed hidden for a while.
    void ScheduleRightPaneRelease();
    void CancelRightPaneRelease();
    void ReleaseRightPaneWebView();
    // Keeps the left rail in sync with the active document tab.
    void SyncSideBarToActiveApp();
    BaseApp* ActiveApp();
    bool ActivateAppOfType(int appType);

    //BaseAppSink
    void OnEditorAppNotify(EditorAppNotifySinkCmd cmd, const InvokeParas& notifyParas) override;
    bool QueryHostApp(EditorAppQueryHostCmd cmd, InvokeParas& notifyParas) override;
    void CloseAppId(int64_t appId);
    int GetAppIndex(int64_t appId);
    intptr_t InvokeEditorApp(int64_t cmd, const InvokeParas& notifyParas);
    void RegisterMenu(view& view_);
    // The account page opens as an in-app overlay layer instead of its own window.
    void ShowAccountOverlay();
    void CloseAccountOverlay();
    // Which route switched the secondary displays off; only one can be active.
    enum class SecondaryDisplayMode { none, ddcCi, detach };
    void ToggleSecondaryDisplay(SecondaryDisplayMode mode);
    void HandleYogaTabNewNotify(const event_para& p, event_out_para&, bool& h);
    void InitMenuHander(view& view_);
    void LaunchExternalTool(const std::wstring& exeName);
    // Fills the save dialog's encoding list from the current document and app
    // settings. Requires SaveFileEncodingChoice from PrettyUtils/helper/ZwWinApiHelp.h.
    void BuildSaveEncodingChoice(SaveFileEncodingChoice& choice);
    void UpdateMenu(basic_menu* menu);
    void HandleBottomTabNotify(const event_para& p, event_out_para&, bool& h);
    void CloseBottomApp(int index);
    void ShowBottomBar();
  private:
    std::vector<SideBarItem*> _sideBarItems;   // left rail, index == SideTabIndex
    int  _lastSideTab = SideTab_NoteBook;        // restored after Explorer
    bool _syncingSideBar = false;
    card_view*_editorCardView = nullptr;
    card_view* _sideBarTabView = nullptr;
    element_ui::bottom_tab_vew*  _buttom_tab_view;
    element_ui::yoga_tab *_editorTabTitleBar = nullptr;
    // Account button of the title bar: refreshed on activation and after the account overlay
    // closes, because the signed-in badge is drawn from live state and the overlay never
    // repaints it.
    element* _accountButton = nullptr;
    account_overlay* _accountOverlay = nullptr;
    BaseApp*_sidebarWebApp = nullptr;
    std::vector<BaseApp *> _editorApps;
    view* _view = nullptr;
    int64_t _idleTaskId = 0;
    bool _disableScreenLock = false;
    SecondaryDisplayMode _secondaryDisplayMode = SecondaryDisplayMode::none;
    // Guards re-entrant close requests (Alt+Q while the save prompt is open, a
    // second WM_CLOSE, ...). Cleared again when the user cancels the exit.
    bool _exiting = false;
    bool _exitClosureRan = false;
    // Delayed task that releases the hidden AI pane's webview; -1 when not scheduled.
    int64_t _rightPaneReleaseTask = -1;
    // Cleared with the container so a pending delayed task never touches a dead object.
    std::shared_ptr<bool> _alive = std::make_shared<bool>(true);
  };
}
