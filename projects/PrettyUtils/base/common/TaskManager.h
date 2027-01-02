#pragma once
#include <atomic>
#include "PrettyUtils/helper/TaskSyncWindow.h"


class PRETTYTEXT_CLASS TaskManager
{
public:
  static TaskManager& Singleton()
  {
    static TaskManager s_instance;
    return s_instance;
  }
  void Init();
  void PostUITask(const std::function<void()> &task);
  void PostDiffStackTask(const std::function<void()> &task);
  void ProcessDiffStackTasks();
  void SendUITask(const std::function<void()>& task);
  void PostDelayUITask(int delay,const std::function<void()>& task);
  int64_t UpdateOrCreateDelayUITask(int64_t taskId, int delay, const std::function<void()>& task);
  void CancelDelayTask(int64_t taskId);
  int64_t RegistIdleTask(const std::function<void(int64_t)>& task);
  void  UnRegistIdleTask(int64_t taskId);

  // Worker tasks. Parallel pool by default: a task may run at the same time as another pool
  // task, and its start order is not the submission order. A task that touches state which is
  // not synchronized (shell/COM statics, cloud clients, the app database, ...) must use
  // PostSerialWorkerTask instead: those run FIFO on one thread and never overlap.
  void PostWorkerTask(const std::function<void()>& task);
  void PostSerialWorkerTask(const std::function<void()>& task);
  void WaitMessageHandled();
  void EndWaitMessageState();
  bool GetExitApp() const { return _exitApp; }
  void SetExitApp(bool val) { _exitApp = val; }
  void SetAfterMsgLoopTask(const std::function<void()>& val);
  void RunAfterMsgLoopTask();
private:
  TaskSyncWindow _taskSyncWin;
  std::atomic<bool> _exitApp{ false };
  wil::unique_handle _msgSyncEvent;
  struct DiffStackTaskItem {
      int64_t msgloopDepth;
      std::function<void()> task;
  };
  std::vector<DiffStackTaskItem> _diffStackTasks;
};
