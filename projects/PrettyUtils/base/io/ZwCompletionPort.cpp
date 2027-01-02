#include "stdafx.h"
#include "ZwCompletionPort.h"

PRETTYTEXT_API ZwCompletionPort& ZwGetCompletionPort()
{
  // Intentionally leaked. Watches and pipes cancel their pending reads on this port from their
  // own destructors, and those objects may outlive a static instance here (destruction order
  // across DLLs is unspecified). A port that is never torn down keeps every such destructor
  // valid; the process exit closes the handle and ends the worker thread.
  static ZwCompletionPort* port = [] {
    return new ZwCompletionPort();
  }();
  return *port;
}

ZwCompletionPort::ZwCompletionPort()
    : _port(CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1))
    ,_memPool(1024*16)
{
   
}

ZwCompletionPort::~ZwCompletionPort()
{
    Close();
}

bool ZwCompletionPort::AddHandleObject(HANDLE fileHandle, CompletionObject *completionObject)
{
  if (fileHandle == INVALID_HANDLE_VALUE || nullptr == completionObject)
    return false;

  if (CreateIoCompletionPort(fileHandle, _port, reinterpret_cast<ULONG_PTR>(completionObject), 0) ==
      INVALID_HANDLE_VALUE) {
    return false;
  }

  return true;
}

void ZwCompletionPort::Close()
{
  if (nullptr != _port) {
    ::CloseHandle(_port);
    _port = nullptr;
  }
  if (nullptr != _thread) {
    if (_thread->joinable()) _thread->join();
    _thread.reset();
  }
}

void ZwCompletionPort::Run(int timeout, std::function<void()>cbWaitimeout) 
{
  ThreadProc(timeout,cbWaitimeout);
}

void ZwCompletionPort::RunAsyn() 
{
  _thread.reset(new std::thread(
    [this] {
    ZwCompletionPort::ThreadProc();
    }));
}

int ZwCompletionPort::ThreadProc(int timeout, std::function<void()>cbWaitimeout)
{
  SetThreadName(L"io_completion_port");
  _workerRunning.store(true);
  static const ULONG maxRemoveEntries = 256;
  ULONG removedEntries                = 0;
  OVERLAPPED_ENTRY overlappedEntries[maxRemoveEntries];

  while (!base::App::exitApp) 
  {
    if (GetQueuedCompletionStatusEx(_port, overlappedEntries, maxRemoveEntries, &removedEntries, timeout, FALSE))
    {
      for (ULONG i = 0; i < removedEntries; ++i) {
        OVERLAPPED_ENTRY &entry         = overlappedEntries[i];
        CompletionObject *completionKey = reinterpret_cast<CompletionObject *>(entry.lpCompletionKey);
        if (!completionKey)
          continue;

        completionKey->OnIoComplete(entry.lpOverlapped, entry.dwNumberOfBytesTransferred);
      }
    } else if (GetLastError() == WAIT_TIMEOUT){
      if (cbWaitimeout) 
      {
        cbWaitimeout();
      }
    }
    else {
      // Any other error (the port was closed, ERROR_ABANDONED_WAIT_0, an invalid handle) ends
      // the worker for good: every consumer - pipes, directory watches - goes silent with it.
      const DWORD error = ::GetLastError();
      LOG(ERROR) << "[iocp] worker stopping: GetQueuedCompletionStatusEx failed, error " << error;
      break;
    }
  }

  _workerRunning.store(false);
  return 0;
}

OVERLAPPED* ZwCompletionPort::MallocOverlappedObject(int ovLen)
{
  std::lock_guard<std::mutex> guard(_memPoolMutex);
  return (OVERLAPPED*)_memPool.malloc_buffer(ovLen);
}

void ZwCompletionPort::FreeOverlappedObject(OVERLAPPED* overlapped)
{
  std::lock_guard<std::mutex> guard(_memPoolMutex);
  _memPool.free_buffer(overlapped);
}


