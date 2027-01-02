#pragma once
#include "ZwCompletionPort.h"
#include "ZwIocpPipe.h"


class PRETTYTEXT_CLASS ZwIocpPipeManager : public CompletionObject
{
public:
    IMPL_SINGLE_INSTANCE(ZwIocpPipeManager);

public:
  void OnIoComplete(OVERLAPPED *, intptr_t) override;

public:
  ZwIocpPipe *Open(ZwIocpPipeClient *sink, const ZwStringW &pipeName);
  ZwIocpPipe *AsyncOpen(ZwIocpPipeClient *sink, const ZwStringW &pipeName, int timeout = 5000);
  ZwIocpPipe *Create(ZwIocpPipeClient *sink, const ZwStringW &pipeName);
  // Client connection: GENERIC_READ|GENERIC_WRITE + share 0 + FILE_FLAG_OVERLAPPED, with
  // the full pipe name (L"\\\\.\\pipe\\<name>"). `error` receives GetLastError() so the
  // caller can report "pipe open failed (N)" instead of guessing.
  ZwIocpPipe *OpenClient(ZwIocpPipeClient *sink, const std::wstring &fullName, DWORD *error);
  // Server-side byte-mode instance (tests): lets an in-process fake service speak the
  // real protocol without prettytext_srv.exe. Use a private manager instance, not
  // Singleton(), so it cannot collide with the product's connections.
  ZwIocpPipe *CreateByte(ZwIocpPipeClient *sink, const std::wstring &fullName, int inBuf, int outBuf);
  // Cancels pending IO, waits (bounded) until every in-flight completion has been
  // delivered, then closes the handle and returns the overlapped buffers to the pool.
  // Never call it from a ZwIocpPipeClient callback (the wait would deadlock on that very
  // completion). Requires ZwCompletionPort::SingleInstance().RunAsyn(): once the worker has
  // returned (app exit) there is nothing left to wait for, so the buffers are abandoned
  // immediately instead of eating the drain timeout; if it merely stalls, the wait times
  // out, logs a warning and leaks them rather than hanging.
  void DeletePipe(ZwIocpPipe *pipe);
public:
  ZwIocpPipeManager();
  ~ZwIocpPipeManager(){};

private:
  // Registers `pipe` with the completion port and the handle map; deletes it on failure.
  ZwIocpPipe *AddPipe(ZwIocpPipe *pipe);

  std::recursive_mutex  _pipiItemMutex;
  ZwCompletionPort     *_iocpPort = nullptr;
  std::map<HANDLE, ZwIocpPipe *> _pipeItems;
  // Signalled whenever an operation completes, so DeletePipe() can wait for in-flight
  // operations to drain (guarded by _pipiItemMutex).
  std::condition_variable_any _idle;
};
