#include "stdafx.h"
#include "TaskManager.h"
#include "PrettyUtils/base/algorithm/BackendTask.h"

void TaskManager::Init()
{
    _msgSyncEvent.reset(CreateEventW(nullptr, false, false, nullptr));
    _taskSyncWin.Create();
    _diffStackTasks.reserve(16);
}

void TaskManager::PostUITask(const std::function<void()>& task)
{
    _taskSyncWin.PostTask(task);
}

void TaskManager::PostDiffStackTask(const std::function<void()> &task) 
{
  int64_t currentDepth = 0;
  auto& stack = ZwBaseGetGlobalData()->GetMsgLooplStack();
  if (!stack.empty()) {
      currentDepth = stack.top();
  }
  _diffStackTasks.push_back({currentDepth, task});
}

void TaskManager::ProcessDiffStackTasks()
{
  int64_t currentDepth = 0;
  auto& stack = ZwBaseGetGlobalData()->GetMsgLooplStack();
  if (!stack.empty()) {
      currentDepth = stack.top();
  }

  auto tasks = std::move(_diffStackTasks);
  _diffStackTasks.clear();
  for (auto& taskItem: tasks)
  {
    if (taskItem.msgloopDepth == currentDepth) {
        taskItem.task();
    } else {
        _diffStackTasks.push_back(std::move(taskItem));
    }
  }
}

void TaskManager::SendUITask(const std::function<void()>& task)
{
    _taskSyncWin.SendTask(task);
}

void TaskManager::PostDelayUITask(int delay, const std::function<void()>& task)
{
    _taskSyncWin.PostDelayTask(delay, task);
}

int64_t TaskManager::UpdateOrCreateDelayUITask(int64_t taskId, int delay, const std::function<void()>& task)
{
    return _taskSyncWin.UpdateOrCreateDelayTask(taskId, delay, task);
}

void TaskManager::CancelDelayTask(int64_t taskId)
{
  _taskSyncWin.CancelDelayTask(taskId);
}

int64_t TaskManager::RegistIdleTask(const std::function<void(int64_t)>& task)
{
    return _taskSyncWin.RegistIdleTask(task);
}

void TaskManager::UnRegistIdleTask(int64_t taskId)
{
    _taskSyncWin.UnRegistIdleTask(taskId);
}

void TaskManager::PostWorkerTask(const std::function<void()>& task)
{
    BackendTaskPool::Instance().PostTask(task);
}

void TaskManager::PostSerialWorkerTask(const std::function<void()>& task)
{
    BackendTaskPool::Instance().PostSerialTask(task);
}

void TaskManager::WaitMessageHandled()
{
    ::ResetEvent(_msgSyncEvent.get());
    _taskSyncWin.FallMessageLoopUntilMsgHandled(_msgSyncEvent.get());
}

void TaskManager::EndWaitMessageState()
{
    ::SetEvent(_msgSyncEvent.get());
}

void TaskManager::SetAfterMsgLoopTask(const std::function<void()> &val)
{
   _taskSyncWin.AfterMsgLoopTask(val);
}

void TaskManager::RunAfterMsgLoopTask()
{
    _taskSyncWin.RunAfterMsgLoopTask();
}
