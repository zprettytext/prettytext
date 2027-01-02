#include "stdafx.h"
#include "ZwIocpPipeManager.h"
#include <chrono>
#include <future>
#include <sstream>
#include <string>
#include <thread>
#include "ZwIocpPipe.h"

namespace {
// How long DeletePipe waits for cancelled completions. They normally arrive within
// microseconds; the timeout only fires when the completion of a cancelled operation is never
// delivered, and then the buffers are leaked instead of waiting forever. The wait is polled
// (kDrainPollMs) because the worker can also exit mid-wait (app exit): it exits as soon as it
// processed the batch that woke it, so the cancelled completion of *this* pipe may never be
// delivered and nothing would wake the wait.
constexpr int kDrainTimeoutMs = 250;
constexpr int kDrainPollMs    = 10;

const char *OpName(OverlappedPipe::Op op)
{
  switch (op) {
  case OverlappedPipe::Op::Connect: return "connect";
  case OverlappedPipe::Op::Read:    return "read";
  case OverlappedPipe::Op::Write:   return "write";
  default:                          return "none";
  }
}

// One-line description of a posted operation for the drain-timeout log: which operation it
// is, whether it was posted on this pipe's current handle, and whether the kernel still
// owns the OVERLAPPED (ERROR_IO_PENDING) or it finished without a completion packet.
std::string DescribeOverlap(HANDLE handle, const OverlappedPipe *ov)
{
  if (nullptr == ov) {
    return "none";
  }

  DWORD       got = 0;
  const BOOL  ok  = ::GetOverlappedResult(handle, const_cast<LPOVERLAPPED>(&ov->ov), &got, FALSE);
  const DWORD err = ok ? 0 : ::GetLastError();

  std::ostringstream os;
  os << OpName(ov->op) << "(ovHandle=0x" << std::hex << (ULONG_PTR)ov->pipe;
  if (ov->pipe != handle) {
    os << ",stale";
  }
  os << std::dec << ",";
  if (ok) {
    os << "done";
  } else if (ERROR_IO_PENDING == err || ERROR_IO_INCOMPLETE == err) {
    // 996 = ERROR_IO_INCOMPLETE: the kernel still owns the OVERLAPPED, i.e. the cancel did
    // not complete the operation.
    os << "pending";
  } else {
    os << "finished(err=" << err << ")";
  }
  os << ")";
  return os.str();
}
} // namespace

ZwIocpPipeManager::ZwIocpPipeManager()
{
  _iocpPort = &ZwCompletionPort::SingleInstance();
}

void ZwIocpPipeManager::OnIoComplete(OVERLAPPED* loverlapped, intptr_t size)
{
  if (nullptr == loverlapped) {
    return;
  }

  OverlappedPipe *ov = (OverlappedPipe *)loverlapped;
  std::unique_lock<std::recursive_mutex> guard(_pipiItemMutex);
  auto it = _pipeItems.find(ov->pipe);
  if (it == _pipeItems.end()) {
    // The pipe was already removed (a completion that raced with DeletePipe) or the packet
    // carries a handle value that no live pipe owns: there is no counter to decrement here,
    // so this line is the only trace of a completion that could not be accounted for.
    LOG(INFO) << "iocp pipe: completion for unregistered handle 0x" << std::hex
              << (ULONG_PTR)ov->pipe << std::dec << " (" << OpName(ov->op) << "); dropped";
    return;
  }

  ZwIocpPipe       *pipe = it->second;
  ZwIocpPipeClient *sink = pipe->GetSink();

  // GetQueuedCompletionStatusEx does not report per-operation status; ask the handle.
  DWORD got = 0;
  if (!::GetOverlappedResult(ov->pipe, &ov->ov, &got, FALSE)) {
    ov->error = ::GetLastError();
  } else {
    ov->error = 0;
  }
  if (pipe->_inFlight.load() > 0) {
    pipe->_inFlight.fetch_sub(1);
  }

  switch (ov->op) {
  case OverlappedPipe::Op::Connect:
    pipe->_readBusy.store(false);
    if (nullptr != sink) {
      sink->OnConnect(ov, ov->error == 0);
    }
    break;
  case OverlappedPipe::Op::Read:
    pipe->_readBusy.store(false);        // cleared before the sink re-arms the next read
    if (size > 0 && ov->error == 0) {
      if (nullptr != sink) {
        sink->OnRead(ov, ov->buffer, size);
      }
    } else if (nullptr != sink) {
      sink->OnDisConnect(ov, ov->error != 0 ? ov->error : ERROR_BROKEN_PIPE);
    }
    break;
  case OverlappedPipe::Op::Write:
    pipe->_writeBusy.store(false);
    if (nullptr != sink) {
      sink->OnWrite(ov, size, ov->error);
    }
    break;
  default:
    break;
  }

  _idle.notify_all();
}

ZwIocpPipe *ZwIocpPipeManager::AddPipe(ZwIocpPipe *pipe)
{
  if (nullptr == pipe) {
    return nullptr;
  }
  if (nullptr == _iocpPort || !_iocpPort->AddHandleObject(pipe->GetHandle(), this)) {
    delete pipe;
    return nullptr;
  }
  {
    std::lock_guard<std::recursive_mutex> guard(_pipiItemMutex);
    _pipeItems[pipe->GetHandle()] = pipe;
  }
  return pipe;
}

ZwIocpPipe *ZwIocpPipeManager::Open(ZwIocpPipeClient *sink, const ZwStringW &pipeName)
{
  if (!_iocpPort) {
    return nullptr;
  }

  ZwIocpPipe *pipe = new ZwIocpPipe(sink);
  if (!pipe->Open(pipeName.c_str(), FALSE, FILE_FLAG_OVERLAPPED)) {
    delete pipe;
    return nullptr;
  }
  return AddPipe(pipe);
}


ZwIocpPipe *ZwIocpPipeManager::AsyncOpen(ZwIocpPipeClient *sink, const ZwStringW &pipeName,int timeout)
{
  if (!_iocpPort ||!sink) {
    return nullptr;
  }

  ZwIocpPipe *pipe = new ZwIocpPipe(sink);
  if (pipe->Open(pipeName.c_str(), FALSE, FILE_FLAG_OVERLAPPED)) {
    if (nullptr != AddPipe(pipe)) {
      return pipe;
    }
    return nullptr;                 // AddPipe already deleted the pipe: do not touch it
  }

  std::future<int> future = std::async(std::launch::async,
    [pipe,pipeName,this,sink,timeout]() {
      int64_t tick = GetTickCount64();
      do
      {
        Sleep(1);
        if (pipe->Open(pipeName.c_str(), FALSE, FILE_FLAG_OVERLAPPED)) {
          if (nullptr != AddPipe(pipe)) {
            break;
          }
        }
      } while (GetTickCount64() - tick < timeout);
      sink->OnConnect(pipe->GetOverlap(), pipe->IsValid());
      return 0;
    });
  pipe->SetFuture(future);
  return pipe;
}


ZwIocpPipe* ZwIocpPipeManager::Create(ZwIocpPipeClient *sink, const ZwStringW &pipeName)
{
  if (!_iocpPort) {
    return nullptr;
  }

  ZwIocpPipe* pipe = new ZwIocpPipe(sink);
  if (pipe->Create(pipeName.c_str())) {
    return AddPipe(pipe);
  }
  delete pipe;
  return nullptr;
}

ZwIocpPipe *ZwIocpPipeManager::OpenClient(ZwIocpPipeClient *sink, const std::wstring &fullName,
                                          DWORD *error)
{
  if (error != nullptr) {
    *error = 0;
  }
  if (!_iocpPort || nullptr == sink || fullName.empty()) {
    if (error != nullptr) {
      *error = ERROR_INVALID_PARAMETER;
    }
    return nullptr;
  }

  ZwIocpPipe *pipe = new ZwIocpPipe(sink);
  if (!pipe->OpenClient(fullName, error)) {
    delete pipe;
    return nullptr;
  }
  if (!_iocpPort->AddHandleObject(pipe->GetHandle(), this)) {
    if (error != nullptr) {
      *error = ::GetLastError();
    }
    delete pipe;                    // ~ZwIocpPipe -> Close(): CancelIoEx + CloseHandle
    return nullptr;
  }
  {
    std::lock_guard<std::recursive_mutex> guard(_pipiItemMutex);
    _pipeItems[pipe->GetHandle()] = pipe;
  }
  return pipe;
}

ZwIocpPipe *ZwIocpPipeManager::CreateByte(ZwIocpPipeClient *sink, const std::wstring &fullName,
                                          int inBuf, int outBuf)
{
  if (!_iocpPort || nullptr == sink || fullName.empty()) {
    return nullptr;
  }

  ZwIocpPipe *pipe = new ZwIocpPipe(sink);
  if (!pipe->CreateByte(fullName, inBuf, outBuf, true)) {
    delete pipe;
    return nullptr;
  }
  return AddPipe(pipe);
}

void ZwIocpPipeManager::DeletePipe(ZwIocpPipe* pipe)
{
  if (nullptr == pipe) {
    return;
  }

  HANDLE handle = INVALID_HANDLE_VALUE;
  {
    std::lock_guard<std::recursive_mutex> guard(_pipiItemMutex);
    handle = pipe->GetHandle();
    if (_pipeItems.find(handle) == _pipeItems.end()) {
      // The handle was already closed by ZwIocpPipe::Close(), or the pipe was never
      // registered: find it by object so the memory (and its buffers) is still released.
      handle = INVALID_HANDLE_VALUE;
      for (auto it = _pipeItems.begin(); it != _pipeItems.end(); ++it) {
        if (it->second == pipe) {
          handle = it->first;
          break;
        }
      }
      if (INVALID_HANDLE_VALUE == handle) {
        delete pipe;
        return;
      }
    }
  }

  // Abort the outstanding read (and write, if any): both complete with
  // ERROR_OPERATION_ABORTED, which decrements _inFlight in OnIoComplete. ERROR_NOT_FOUND
  // here means the kernel has no operation left to cancel (the packet was already sent or
  // the counter is stale), which is why a drain that follows it can only time out.
  LOG(INFO) << "iocp pipe: deleting handle 0x" << std::hex << (ULONG_PTR)handle << std::dec
            << ", inFlight=" << pipe->_inFlight.load();

  const BOOL  cancelOk  = ::CancelIoEx(handle, nullptr);
  const DWORD cancelErr = cancelOk ? 0 : ::GetLastError();
  

  // A pending server-side ConnectNamedPipe never reports a completion after CancelIoEx:
  // npfs only completes the IRP when the instance leaves the listening state, and the
  // cancellation itself is not enough. There is nothing to wait for, so that pipe skips the
  // drain and keeps its buffers (see AbandonOverlaps below).
  const bool pendingConnect =
      pipe->_readOv != nullptr && OverlappedPipe::Op::Connect == pipe->_readOv->op;
  const int  drainTimeoutMs = pendingConnect ? 0 : kDrainTimeoutMs;
  enum class Drain { Done, WorkerStopped, TimedOut } drain = Drain::Done;
  {
    std::unique_lock<std::recursive_mutex> guard(_pipiItemMutex);
    // Wait for the drain: the buffers must not go back to the pool while the kernel is
    // still writing into them, and no completion may touch the object after deletion.
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(drainTimeoutMs);
    while (pipe->_inFlight.load() > 0) {
      if (_iocpPort == nullptr || !_iocpPort->IsWorkerRunning()) {
        drain = Drain::WorkerStopped;
        break;
      }
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
          deadline - std::chrono::steady_clock::now());
      if (left.count() <= 0) {
        drain = Drain::TimedOut;
        break;
      }
      const auto slice = left < std::chrono::milliseconds(kDrainPollMs)
                             ? left
                             : std::chrono::milliseconds(kDrainPollMs);
      _idle.wait_for(guard, slice, [pipe]() { return pipe->_inFlight.load() == 0; });
    }
    _pipeItems.erase(handle);
  }

  if (Drain::Done != drain) {
    // Leak the overlapped buffers instead of waiting forever or freeing memory the
    // kernel may still reference.
    if (pendingConnect) {
      LOG(INFO) << "iocp pipe: handle 0x" << std::hex << (ULONG_PTR)handle << std::dec
                << " is still listening (pending connect, no completion will arrive); "
                << "abandoning " << pipe->_inFlight.load() << " overlapped buffer(s)";
    } else if (Drain::TimedOut == drain) {
    } else {
      LOG(INFO) << "iocp pipe: completion port worker is not running (app exit); "
                << "abandoning " << pipe->_inFlight.load() << " overlapped buffer(s)";
    }
    pipe->AbandonOverlaps();
  }

  delete pipe;                      // ~ZwIocpPipe -> Close(): CancelIoEx + CloseHandle + free
}
