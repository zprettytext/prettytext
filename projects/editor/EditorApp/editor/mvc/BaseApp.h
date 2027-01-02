#pragma  once

#include <string>
#include <vector>

class BaseApp;
class BaseAppSink
{
public:
    virtual void OnEditorAppNotify(EditorAppNotifySinkCmd cmd, const InvokeParas& notifyParas) {}
    virtual bool QueryHostApp(EditorAppQueryHostCmd cmd, InvokeParas& notifyParas) { return false; }
};

class EDITOR_APP_CLASS BaseApp:public ZwWeakPtr
{
public:
  BaseApp(view* view_);
  virtual ~BaseApp() {}
  view* GetView() { return _view; }
  int64_t GetLastActiveTime() { return _lastActiveTime; }
  virtual void InitView(element &parent) {}
  virtual void LoadSetting() {}
  virtual std::string GetName() { return {}; }
  virtual element* GetEditorView() { return nullptr; }
  // View that supplies the document-tab commands (title / tooltip / icon /
  // tab menu). Defaults to the editor view; composite apps override it when
  // the tab should reflect a child view instead of the whole layout.
  virtual element* GetTabView() { return GetEditorView(); }
  // Views of this app that may hold the window focus. The host asks for them
  // before it destroys the app's view subtree: the elements view keeps the
  // focused element as a raw pointer and never clears it, so the focus has to
  // be moved away while the elements are still alive.
  virtual void CollectFocusableViews(std::vector<element*>& views)
  {
      for (element* v : { GetEditorView(), GetTabView() }) {
          if (nullptr != v) {
              views.push_back(v);
          }
      }
  }
  virtual void  OnIdle(int64_t idleCnt) {}
  // Invoked when the active theme changes at runtime (ThemeManager::SetActive).
  // Re-resolve any cached theme state and invalidate; the default does nothing.
  virtual void  OnThemeChanged() {}
  virtual void  OnViewReady() {}
  virtual bool  HandleCommand(int cmd) { return false; }
  // Lets an app hold back a close while it has unsaved state outside its own model (the
  // Explorer's floating preview). Returning false cancels this close; the app asks again
  // through EditorAppNotifySinkCmd_CloseApp once the state is settled.
  virtual bool  CanCloseNow() { return true; }
  virtual bool  Create(const EditorAppInitParas& paras) { return false; }
  // Called by EditorModel::ReloadFile after the text has been reloaded, on the
  // SAME app instance. Only refresh the app's cached state; never re-run the
  // one-time setup (Create would SetAppType() and rebuild the view hierarchy).
  virtual void  OnFileReloaded(const EditorAppInitParas& paras) {}
  virtual std::any GetCmd(EditorAppGetCmd cmd) { return {}; }
  virtual intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas);

  int64_t GetId()
  {
    return _id;
  }

  int GetAppType()
  {
    return _appType;
  }

  void SetAppType(int  appType)
  {
     _appType = appType;
  }
  
  void SetSink(BaseAppSink* sink)
  {
    _sink = sink;
  }
  BaseAppSink* GetSink() { return _sink; }

protected:
   view* _view = nullptr;
   int   _appType = 0;
   BaseAppSink* _sink = nullptr;
   int64_t _id        = 0;
   int64_t _lastActiveTime        = 0;
};