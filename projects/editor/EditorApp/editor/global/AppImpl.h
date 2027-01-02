#pragma  once
#include "editor/global/AppMgr.h"
#include "editor/global/CmdHandler.h"
#include "editor/global/ServerHandler.h"
#include "editor/app/search/QuickOpenPlane.h"
#include "editor/app/cmd/AIPluginServer.h"

#define  EditorSI AppImpl::Singleton()
namespace editor_app {
  class AppImpl
  {
  public:
    static AppImpl& Singleton()
    {
      static AppImpl s_instance;
      return s_instance;
    }
    void Init(view* _view);
    void InitView(view* _view);
    bool InstallNewPackage();
    BaseApp* GetSpecialApp(int appType);
    BaseApp* CreateEditorApp(view* view_, const EditorAppInitParas& paras);
    CmdHandler& GetCmdHandler() { return _editCmd; }
    AppMgr& GetAppMgr() { return _editAppMgr; }
    BaseApp* FindApp(int64_t id);
    void CheckDeleteApp(int64_t id, const std::function<void(bool)>& cb);
    bool DeleteApp(int64_t id);
    intptr_t Invoke(int64_t cmd, const InvokeParas& notifyParas);
    EditorApp* FindEditApp(int64_t id);
    BaseApp* FindApp(const std::string& uri);
    HWND GetMainWin() const { return _mainWin; }
    void SetMainWin(HWND val) { _mainWin = val; }
    void OnIdle(int64_t idleCnt);
    void OnExitApp(const std::function<void()>& exitClocure);
    // The host registers itself once; helpers without a window of their own (the
    // updater) ask the host for an exit through this sink.
    void SetHostSink(BaseAppSink* sink) { _hostSink = sink; }
    BaseAppSink* GetHostSink() const { return _hostSink; }
    void HandleContextCmd(EditorApp* editorApp, int cmd);
    std::vector<std::string> GetRecentOpenFiles();
    bool GetAllFileTypes(std::map<std::string, std::string>& fileTypes);
    bool GetLastWindowPlacement(WINDOWPLACEMENT& wp);
    int  GetAllCustomCmds(std::vector<std::string>& customCommands);
    void RunCustomCmd(int cmdIndex);
    view* GetView() { return _view; }
    bool ShowGlobalSearch(bool show);
    std::wstring FullPathToAlias(const std::wstring &fullPath);
    std::wstring GetPathScheme(const std::wstring &fullPath);
    std::wstring AliasToFullPath(const std::wstring& aliasPath);
  private:
    BaseApp* CreateSpecialApp(int appType);
    bool IsShowGlobalSearch();
    void ReplaceFromPlane(bool replaceAll);
    // App the search/replace commands from the search plane apply to: the plane's owner
    // when it is open (it may be a floating preview, which never becomes the foreground
    // document tab), otherwise the foreground document.
    EditorApp* SearchTargetApp();
    std::unique_ptr<QuickOpenPlane> _quickOpenPlane;
    // Pi plugin named-pipe server (started once in Init, stopped in dtor).
    AIPluginServer                   _aiPluginServer;
  private:
    bool _init = false;
    AppMgr      _editAppMgr;
    CmdHandler  _editCmd;
    HWND       _mainWin;
    BaseAppSink* _hostSink = nullptr;
    view* _view = nullptr;
    ServerHandler _updater;
  };
}