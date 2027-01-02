#include "stdafx.h"
#include "TaskSyncWindow.h"

#define WM_NOTIFICATIONCMD (WM_USER + 101)
#define ID_IDLE_TIMER      1

//DWORD WINAPI ThreadFunc(LPVOID lpParam)
//{
//  std::function<void()> *task = static_cast<std::function<void()> *>((void *)lpParam);
//  if (nullptr != task) {
//    (*task)();
//    delete task;
//  }
//  return 0;
//}

TaskSyncWindow::~TaskSyncWindow()
{
    Destroy();
}


TaskSyncWindow::TaskSyncWindow()
{

    Create();
}

LRESULT CALLBACK TaskSyncWindow::WinProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg != WM_NCCREATE) {
        TaskSyncWindow* ptv = (TaskSyncWindow*)GetWindowLongPtr(hwnd, 0);
        if (ptv != NULL) {
            return ptv->ProcessMessage(hwnd, msg, wParam, lParam);
        }
    }
    else {
        TaskSyncWindow* webw = (TaskSyncWindow*)((LPCREATESTRUCT(lParam))->lpCreateParams);
        SetWindowLongPtr(hwnd, 0, (LONG_PTR)webw);
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

LRESULT TaskSyncWindow::ProcessMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    bool runAfterMsgLoopTask = false;
    switch (msg) {
    case WM_NOTIFICATIONCMD: {
        bool isSync = (bool)wParam;
        runAfterMsgLoopTask = !isSync;
        if (lParam) {
            std::function<void()>* task = static_cast<std::function<void()> *>((void*)lParam);
            if (nullptr != task) {
                (*task)();
                if (!isSync) {
                    delete task;
                }
            }
        }
    } break;
    case WM_TIMER: {
        if (wParam == ID_IDLE_TIMER)
        {
            _idleCnt++;
            if (!_idleTasks.empty())
            {
              for (auto &it : _idleTasks) {
                it.second(_idleCnt);
              }
            }
        }
        else
        {
            ::KillTimer(hWnd, wParam);
            auto it = _delayTasks.find(wParam);
            if (it != _delayTasks.end())
            {
                // Erase before invoking: the callback may re-enter and cancel or
                // reschedule timers, which would invalidate `it` and lead to a
                // double free of this node.
                std::function<void()> task = std::move(it->second);
                _delayTasks.erase(it);
                if (task) task();
            }
        }
        runAfterMsgLoopTask = true;
    } break;
    }
    if (runAfterMsgLoopTask && _afterMsgLoopTask)
    {
      _afterMsgLoopTask();
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

//bool TaskSyncWindow::PostThreadTask(const std::function<void()> &task)
//{
//  std::function<void()> *taskRef = new (std::nothrow) std::function<void()>(task);
//  CreateThread(NULL, 0, ThreadFunc, taskRef, 0, NULL);
//  return false;
//}

bool TaskSyncWindow::PostTask(const std::function<void()>& task)
{
    if (::IsWindow(hWnd_)) {
        std::function<void()>* taskRef = new (std::nothrow) std::function<void()>(task);
        if (nullptr != taskRef) {
            return ::PostMessage(hWnd_, WM_NOTIFICATIONCMD, (WPARAM)false, (LPARAM)taskRef);
        }
    }
    return false;
}

void TaskSyncWindow::SendTask(const std::function<void()>& task)
{
    if (::IsWindow(hWnd_)) {
        ::SendMessage(hWnd_, WM_NOTIFICATIONCMD, (WPARAM)true, (LPARAM)&task);
    }
}

bool TaskSyncWindow::Create()
{
    if (IsValid()) {
        return true;
    }
    WNDCLASSEX wce = { 0 };

    auto className = _T("TaskSyncWindow");
    wce.cbSize = sizeof(wce);
    wce.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wce.lpfnWndProc = WinProc;
    wce.lpszClassName = className;
    wce.cbWndExtra = sizeof(TaskSyncWindow*);
    wce.style = CS_HREDRAW | CS_VREDRAW;
    wce.hInstance = GetModuleHandle(nullptr);

    ATOM nAtom = RegisterClassEx(&wce);
    if (0 == nAtom) {
        return false;
    }

    hWnd_ = CreateWindowEx(WS_EX_TOOLWINDOW, className, _T(""), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, NULL, NULL, NULL, this);


    return ::IsWindow(hWnd_);
}

void TaskSyncWindow::Destroy()
{
    if (::IsWindow(hWnd_)) {
        DestroyWindow(hWnd_);
    }
    hWnd_ = NULL;
}


int64_t TaskSyncWindow::RegistIdleTask(const std::function<void(int64_t)>& task)
{
    _timerIdStart++;
    if (_idleTasks.empty())
    {
        SetTimer(hWnd_, ID_IDLE_TIMER, 100, nullptr);
    }
    _idleTasks.insert_or_assign(_timerIdStart, task);
    return _timerIdStart;
}

void TaskSyncWindow::UnRegistIdleTask(int64_t taskId)
{
  PostTask([this, taskId] {
    auto it = _idleTasks.find(taskId);
    if (it != _idleTasks.end()) {
      _idleTasks.erase(it);
      if (_idleTasks.empty()) {
        ::KillTimer(hWnd_, ID_IDLE_TIMER);
      }
    }
  });
}

void TaskSyncWindow::RunAfterMsgLoopTask() 
{
    if (_afterMsgLoopTask) 
    {
      _afterMsgLoopTask();
    }
}

int64_t TaskSyncWindow::PostDelayTask(int delay, const std::function<void()>& task)
{
    _timerIdStart++;
    SetTimer(hWnd_, _timerIdStart, delay, nullptr);
    _delayTasks[_timerIdStart] = task;
    return _timerIdStart;
}

int64_t TaskSyncWindow::UpdateOrCreateDelayTask(int64_t taskId,int delay, const std::function<void()>& task)
{
    auto it = _delayTasks.find(taskId);
    if (it == _delayTasks.end())
    {
        return PostDelayTask(delay, task);
    }
    KillTimer(hWnd_, taskId);
    SetTimer(hWnd_, taskId, delay, nullptr);
    it->second = task;
    return taskId;
}

void TaskSyncWindow::CancelDelayTask(int64_t taskId)
{
  auto it = _delayTasks.find(taskId);
  if (it != _delayTasks.end()) {
    KillTimer(hWnd_, taskId);
    _delayTasks.erase(it);
  }
}

int TaskSyncWindow::FallMessageLoopUntilMsgHandled(HANDLE hEvent)
{
    while (true)
    {
        DWORD result = MsgWaitForMultipleObjects(
            1,        
            &hEvent,    
            FALSE,      
            INFINITE,
            QS_ALLINPUT 
        );

        if (result == WAIT_OBJECT_0)
        {
            return WAIT_OBJECT_0;
        }
        else if (result == WAIT_OBJECT_0 + 1)
        {
            MSG msg;
            while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
        }
        else if (result == WAIT_TIMEOUT)
        {
            return WAIT_TIMEOUT;
        }
        else
        {
            return result;
        }
    }
}

