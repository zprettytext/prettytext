#pragma once
#include <atomic>
#include <cstdint>
#include <future>
#include <string>
#include "ZwCompletionPort.h"
#define  PIPE_BUFSIZE       16*1024

// One in-flight pipe operation. `ov` must stay first: the completion port hands the
// manager an OVERLAPPED* that is cast back to OverlappedPipe*.
//
// Every pending operation needs its own OVERLAPPED, so a pipe keeps one for reads
// (which also carries the server-side ConnectNamedPipe) and one for writes.
struct OverlappedPipe {
  OVERLAPPED ov;
  HANDLE     pipe;
  enum class Op { None, Connect, Read, Write } op;
  DWORD      error;      // filled by the manager from GetOverlappedResult
  uint32_t   capacity;   // payload bytes available behind `buffer`
  uint32_t   payloadLen; // bytes posted by the last WriteAsync (diagnostics only)
  char       buffer[1];
};

// Callbacks run on the completion-port thread (ZwCompletionPort::RunAsyn). They must
// not block: copy the bytes out, post the work elsewhere, re-arm the next read.
class PRETTYTEXT_CLASS ZwIocpPipeClient
{
public:
  virtual ~ZwIocpPipeClient() = default;
  virtual void OnConnect(OverlappedPipe *ov, bool success) {}
  // `error` is 0 for a clean end of stream; otherwise the GetOverlappedResult code
  // (ERROR_BROKEN_PIPE, ERROR_OPERATION_ABORTED after CancelIoEx, ...).
  virtual void OnDisConnect(OverlappedPipe *ov, DWORD error) = 0;
  virtual void OnRead(OverlappedPipe *ov, void *buffer, intptr_t len) = 0;
  // Fired when a WriteAsync posted on this pipe completed.
  virtual void OnWrite(OverlappedPipe *ov, intptr_t len, DWORD error) {}
};


class PRETTYTEXT_CLASS ZwIocpPipe
{
public:
  ZwIocpPipe(ZwIocpPipeClient *sink) : _sink(sink) {}
  ~ZwIocpPipe() { Close(); }

  // Legacy open: keeps the old GENERIC_ALL + shared access flags. New client code
  // should use OpenClient().
  BOOL Open(const TCHAR *szPipName, BOOL isFullName, int flags);
  // Client-side open: least privilege (GENERIC_READ|GENERIC_WRITE), exclusive (share 0)
  // and FILE_FLAG_OVERLAPPED. `fullName` is L"\\\\.\\pipe\\<name>". The handle still has
  // to be registered with the completion port by the manager.
  bool OpenClient(const std::wstring &fullName, DWORD *error);

  // Legacy server-side create (message mode, 16 KB buffers). Kept for the existing
  // wrappers; the search service creates its pipe itself.
  BOOL Create(const TCHAR *szPipName);
  // Server-side byte-mode instance, used by tests to stand up an in-process fake
  // service that speaks the real protocol (byte stream, same as prettytext_srv).
  bool CreateByte(const std::wstring &fullName, int inBuf, int outBuf, bool overlapped);

  BOOL Disconnect();
  DWORD PeekNamedPipe();
  // Posts an overlapped ConnectNamedPipe (server side); the result arrives as OnConnect.
  bool Connect();
  // Posts one overlapped read of at most `want` bytes (clamped to the read buffer).
  // Only one read may be in flight at a time: the next one is posted from OnRead.
  bool Read(int want = PIPE_BUFSIZE);
  // Copies `len` bytes into the write overlapped buffer and posts WriteFile. Only one
  // write may be in flight per pipe: the caller queues while WriteBusy().
  bool WriteAsync(const void *data, int len);
  bool WriteBusy() const { return _writeBusy.load(); }
  // Last failure of Read()/WriteAsync()/Open*(); OnDisConnect gets the completion code.
  DWORD LastError() const { return _lastError; }

  // Cancels pending IO, closes the handle and returns the overlapped buffers to the
  // pool. Pipes registered with a manager must be removed with
  // ZwIocpPipeManager::DeletePipe() instead: that waits for the completions first.
  void Close();

  // Drops the overlapped buffers without returning them to the pool. Used when the
  // completion for an in-flight operation never arrives (teardown after the completion
  // port stopped): leaking them is the only alternative to a use-after-free.
  void AbandonOverlaps()
  {
    _readOv  = nullptr;
    _writeOv = nullptr;
  }

  BOOL IsOpen() { return _file != INVALID_HANDLE_VALUE; }
  ZwIocpPipeClient *GetSink() { return _sink; }
  HANDLE GetHandle() { return _file; }
  bool IsValid() { return _file != INVALID_HANDLE_VALUE; }
  OverlappedPipe *GetOverlap() { return _readOv; }
  void SetFuture(std::future<int> &val) { _future = std::move(val); }

private:
  OverlappedPipe *EnsureReadOverlap();
  OverlappedPipe *EnsureWriteOverlap(uint32_t bytes);
  bool PostRead(OverlappedPipe &ov, int want, OverlappedPipe::Op op);
  bool PostWrite(OverlappedPipe &ov, const void *data, int len);

  HANDLE            _file = INVALID_HANDLE_VALUE;
  ZwIocpPipeClient *_sink = nullptr;
  OverlappedPipe   *_readOv = nullptr;   // reads + the server-side connect
  OverlappedPipe   *_writeOv = nullptr;
  // One read/connect in flight at a time: the read OVERLAPPED is reused, so a second
  // post before the completion would corrupt it. Cleared by the manager on completion.
  std::atomic<bool> _readBusy{ false };
  std::atomic<bool> _writeBusy{ false };
  // Posted operations that have not completed yet; the manager decrements it and
  // DeletePipe() waits for zero before freeing the buffers.
  std::atomic<int>  _inFlight{ 0 };
  DWORD             _lastError = 0;
  std::future<int>  _future;
  friend class ZwIocpPipeManager;
};
