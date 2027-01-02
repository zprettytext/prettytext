#pragma once
namespace editor_app
{
  // Reflects the console tabs' agent state on the taskbar button of the main
  // window (overlay icon + progress state). Windows exposes one taskbar button
  // per window, so the state is aggregated across every CmdApp tab.
  class TaskbarBadge
  {
  public:
    static TaskbarBadge& Singleton();

    // Installs the window subclass and applies the current state. Call once the
    // main window exists (EditorApp_SetMainWin).
    void OnInit(HWND hwnd);

    // Recomputes the aggregate state and updates the taskbar indicator.
    void Refresh();

  private:
    TaskbarBadge();
    ~TaskbarBadge();
    TaskbarBadge(const TaskbarBadge&) = delete;
    TaskbarBadge& operator=(const TaskbarBadge&) = delete;

    static LRESULT CALLBACK SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                         UINT_PTR id, DWORD_PTR refData);

    struct Impl;
    std::unique_ptr<Impl> _impl;
  };
}