#pragma once
#include <windows.h>
#include "wil/resource.h"

class PRETTYTEXT_CLASS TaskSyncWindow 
{
public:
  ~TaskSyncWindow();
  TaskSyncWindow();
  static LRESULT CALLBACK WinProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
  LRESULT ProcessMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
  bool PostTask(const std::function<void()>& task);
  void SendTask(const std::function<void()> &task);
  int64_t PostDelayTask(int delay,const std::function<void()>& task);
  int64_t UpdateOrCreateDelayTask(int64_t taskId, int delay, const std::function<void()>& task);
  void CancelDelayTask(int64_t taskId);
  int  FallMessageLoopUntilMsgHandled(HANDLE hEvent);
  bool Create();
  void Destroy();
  bool IsValid() const  {return ::IsWindow(hWnd_);}
  HWND GetWindow() const { return hWnd_; }
  int64_t RegistIdleTask(const std::function<void(int64_t)>& task);
  void  UnRegistIdleTask(int64_t taskId);
  std::function<void()> AfterMsgLoopTask() const { return _afterMsgLoopTask; }
  void AfterMsgLoopTask(const std::function<void()> &val) { _afterMsgLoopTask = val; }
  void RunAfterMsgLoopTask();
private:
  HWND hWnd_ = nullptr;
  std::map<int64_t, std::function<void()>> _delayTasks;
  std::map<int64_t, std::function<void(int64_t)>> _idleTasks;
  int64_t _timerIdStart = 100;
  int64_t _idleCnt = 0;
  std::function<void()> _afterMsgLoopTask;
};
