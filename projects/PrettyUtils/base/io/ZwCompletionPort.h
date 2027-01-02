#pragma once
#include "PrettyUtils\base\memory\ZwEditMemPool.h"


class PRETTYTEXT_CLASS CompletionObject
{
public:
  virtual void OnIoComplete(OVERLAPPED *, intptr_t) = 0;
};

class ZwCompletionPort;

// Defined in PrettyUtils.dll. A DLL-exported free function is the only form that reliably
// gives one instance across modules: template bases and class static members were emitted
// per-DLL here, which made watches and the IOCP worker use different ports. The instance is
// intentionally never destroyed, so a watch or pipe that cancels its reads from its own
// destructor at shutdown never touches a torn-down port.
PRETTYTEXT_API ZwCompletionPort& ZwGetCompletionPort();

class PRETTYTEXT_CLASS ZwCompletionPort
{
public:
  static ZwCompletionPort& SingleInstance() { return ZwGetCompletionPort(); }
  ZwCompletionPort();
  ~ZwCompletionPort();
  bool AddHandleObject(HANDLE, CompletionObject *completionObject);
  OVERLAPPED* MallocOverlappedObject(int ovLen);
  void FreeOverlappedObject(OVERLAPPED* overlapped);
  void Close();
  void Run(int timeout = INFINITE, std::function<void()>cbWaitimeout = nullptr);
  void RunAsyn();
  // True while ThreadProc() is running, i.e. while a completion posted to the port will
  // still be delivered. Turns false once the worker returned (app exit), so a waiter such
  // as ZwIocpPipeManager::DeletePipe() can give up immediately instead of timing out.
  bool IsWorkerRunning() const { return _workerRunning.load(); }
 

private:
  int ThreadProc(int timeout = INFINITE, std::function<void()>cbWaitimeout = nullptr);
  HANDLE _port = nullptr;
  std::unique_ptr<std::thread> _thread;
  std::atomic<bool> _workerRunning{ false };
  // OVERLAPPED is 8-byte aligned on x64.
  ZwEditMemPool<8> _memPool;
  std::mutex _memPoolMutex;
};
