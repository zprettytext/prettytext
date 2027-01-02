#include "stdafx.h"
#include "ZwIocpPipe.h"

namespace {

// Overlapped payload buffers live in the shared completion-port pool, so the pipe and
// the manager use a single allocator (see ZwCompletionPort::MallocOverlappedObject).
OverlappedPipe *AllocOverlap(uint32_t payloadBytes, OverlappedPipe::Op op)
{
  const int need = (int)(sizeof(OverlappedPipe) + payloadBytes);
  OverlappedPipe *ov = (OverlappedPipe *)ZwCompletionPort::SingleInstance().MallocOverlappedObject(need);
  if (nullptr == ov) {
    return nullptr;
  }
  ZeroMemory(&ov->ov, sizeof(ov->ov));
  ov->pipe       = INVALID_HANDLE_VALUE;
  ov->op         = op;
  ov->error      = 0;
  ov->capacity   = payloadBytes;
  ov->payloadLen = 0;
  return ov;
}

void FreeOverlap(OverlappedPipe *&ov)
{
  if (nullptr == ov) {
    return;
  }
  ZwCompletionPort::SingleInstance().FreeOverlappedObject(&ov->ov);
  ov = nullptr;
}

std::wstring FullPipeName(const TCHAR *szPipName, BOOL isFullName)
{
  if (nullptr == szPipName) {
    return std::wstring();
  }
  std::wstring name(szPipName);
  if (!isFullName) {
    name = L"\\\\.\\pipe\\" + name;
  }
  return name;
}

} // namespace

BOOL ZwIocpPipe::Open(const TCHAR *szPipName, BOOL isFullName, int flags)
{
  const std::wstring name = FullPipeName(szPipName, isFullName);
  if (name.empty()) {
    _lastError = ERROR_INVALID_PARAMETER;
    return FALSE;
  }

  _file = ::CreateFileW(name.c_str(), GENERIC_ALL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, (DWORD)flags, nullptr);
  if (_file == INVALID_HANDLE_VALUE) {
    _lastError = ::GetLastError();
    return FALSE;
  }
  return TRUE;
}

bool ZwIocpPipe::OpenClient(const std::wstring &fullName, DWORD *error)
{
  if (error != nullptr) {
    *error = 0;
  }
  if (fullName.empty()) {
    _lastError = ERROR_INVALID_PARAMETER;
    if (error != nullptr) {
      *error = _lastError;
    }
    return false;
  }

  // Least privilege + exclusive access: the caller opens the request/response or the
  // change-stream instance for itself and nobody else may share it.
  _file = ::CreateFileW(fullName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED, nullptr);
  if (_file == INVALID_HANDLE_VALUE) {
    _lastError = ::GetLastError();
    if (error != nullptr) {
      *error = _lastError;
    }
    return false;
  }
  return true;
}

BOOL ZwIocpPipe::Create(const TCHAR *szPipName)
{
  const std::wstring name = FullPipeName(szPipName, FALSE);
  if (name.empty()) {
    _lastError = ERROR_INVALID_PARAMETER;
    return FALSE;
  }

  SECURITY_DESCRIPTOR sd;
  if (!InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION)) {
    _lastError = ::GetLastError();
    return FALSE;
  }
  if (!SetSecurityDescriptorDacl(&sd, TRUE, NULL, FALSE)) {
    _lastError = ::GetLastError();
    return FALSE;
  }

  SECURITY_ATTRIBUTES sa;
  sa.nLength              = sizeof(sa);
  sa.lpSecurityDescriptor = &sd;
  sa.bInheritHandle       = TRUE;

  _file = ::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                             PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                             PIPE_UNLIMITED_INSTANCES, PIPE_BUFSIZE, PIPE_BUFSIZE,
                             NMPWAIT_WAIT_FOREVER, &sa);
  if (_file == INVALID_HANDLE_VALUE) {
    _lastError = ::GetLastError();
    return FALSE;
  }
  return TRUE;
}

bool ZwIocpPipe::CreateByte(const std::wstring &fullName, int inBuf, int outBuf, bool overlapped)
{
  if (fullName.empty()) {
    _lastError = ERROR_INVALID_PARAMETER;
    return false;
  }

  const DWORD access = PIPE_ACCESS_DUPLEX | (overlapped ? FILE_FLAG_OVERLAPPED : 0);
  const DWORD mode   = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT;
  _file = ::CreateNamedPipeW(fullName.c_str(), access, mode, PIPE_UNLIMITED_INSTANCES,
                             (DWORD)(inBuf > 0 ? inBuf : PIPE_BUFSIZE),
                             (DWORD)(outBuf > 0 ? outBuf : PIPE_BUFSIZE), 0, nullptr);
  if (_file == INVALID_HANDLE_VALUE) {
    _lastError = ::GetLastError();
    return false;
  }
  return true;
}

BOOL ZwIocpPipe::Disconnect()
{
  return DisconnectNamedPipe(_file) != 0;
}

DWORD ZwIocpPipe::PeekNamedPipe()
{
  DWORD avail = 0;
  ::PeekNamedPipe(_file, NULL, 0, NULL, &avail, NULL);
  return avail;
}

OverlappedPipe *ZwIocpPipe::EnsureReadOverlap()
{
  if (nullptr == _readOv) {
    _readOv = AllocOverlap(PIPE_BUFSIZE, OverlappedPipe::Op::None);
  }
  return _readOv;
}

OverlappedPipe *ZwIocpPipe::EnsureWriteOverlap(uint32_t bytes)
{
  if (nullptr != _writeOv && _writeOv->capacity >= bytes) {
    return _writeOv;
  }
  FreeOverlap(_writeOv);
  _writeOv = AllocOverlap(bytes, OverlappedPipe::Op::Write);
  return _writeOv;
}

// Shared body of Connect()/Read(): both post a read-style operation on the read buffer.
bool ZwIocpPipe::PostRead(OverlappedPipe &ov, int want, OverlappedPipe::Op op)
{
  if (_readBusy.exchange(true)) {
    _lastError = ERROR_BUSY;              // a read/connect is still pending
    return false;
  }

  ov.pipe  = _file;
  ov.op    = op;
  ov.error = 0;
  ov.ov.Offset     = 0;
  ov.ov.OffsetHigh = 0;

  ++_inFlight;
  if (op == OverlappedPipe::Op::Connect) {
    if (::ConnectNamedPipe(_file, &ov.ov)) {
      return true;                              // completed synchronously, packet queued
    }
    const DWORD error = ::GetLastError();
    if (error == ERROR_IO_PENDING) {
      return true;
    }
    if (error == ERROR_PIPE_CONNECTED) {
      // The client connected before the call. Do not rely on a completion packet here:
      // count the operation as finished so a later (possible) packet cannot underflow,
      // and free the slot so the first Read() can be posted.
      --_inFlight;
      _readBusy.store(false);
      return true;
    }
    --_inFlight;
    _readBusy.store(false);
    _lastError = error;
    return false;
  }

  if (::ReadFile(_file, ov.buffer, (DWORD)want, nullptr, &ov.ov)) {
    return true;                                // completed synchronously, packet queued
  }
  const DWORD error = ::GetLastError();
  if (error == ERROR_IO_PENDING) {
    return true;
  }
  --_inFlight;
  _readBusy.store(false);
  _lastError = error;
  return false;
}

bool ZwIocpPipe::Connect()
{
  if (!IsOpen()) {
    _lastError = ERROR_INVALID_HANDLE;
    return false;
  }
  OverlappedPipe *ov = EnsureReadOverlap();
  if (nullptr == ov) {
    _lastError = ERROR_NOT_ENOUGH_MEMORY;
    return false;
  }
  return PostRead(*ov, 0, OverlappedPipe::Op::Connect);
}

bool ZwIocpPipe::Read(int want)
{
  if (!IsOpen()) {
    _lastError = ERROR_INVALID_HANDLE;
    return false;
  }
  OverlappedPipe *ov = EnsureReadOverlap();
  if (nullptr == ov) {
    _lastError = ERROR_NOT_ENOUGH_MEMORY;
    return false;
  }
  if (want <= 0 || want > (int)ov->capacity) {
    want = (int)ov->capacity;
  }
  return PostRead(*ov, want, OverlappedPipe::Op::Read);
}

bool ZwIocpPipe::PostWrite(OverlappedPipe &ov, const void *data, int len)
{
  CopyMemory(ov.buffer, data, (size_t)len);
  ov.pipe       = _file;
  ov.op         = OverlappedPipe::Op::Write;
  ov.error      = 0;
  ov.payloadLen = (uint32_t)len;
  ov.ov.Offset     = 0;
  ov.ov.OffsetHigh = 0;

  ++_inFlight;
  if (::WriteFile(_file, ov.buffer, (DWORD)len, nullptr, &ov.ov)) {
    return true;
  }
  const DWORD error = ::GetLastError();
  if (error == ERROR_IO_PENDING) {
    return true;
  }
  --_inFlight;
  _lastError = error;
  return false;
}

bool ZwIocpPipe::WriteAsync(const void *data, int len)
{
  if (!IsOpen() || nullptr == data || len <= 0) {
    _lastError = ERROR_INVALID_PARAMETER;
    return false;
  }
  if (_writeBusy.exchange(true)) {
    _lastError = ERROR_BUSY;                    // caller queues and retries on OnWrite
    return false;
  }
  OverlappedPipe *ov = EnsureWriteOverlap((uint32_t)len);
  if (nullptr == ov) {
    _writeBusy.store(false);
    _lastError = ERROR_NOT_ENOUGH_MEMORY;
    return false;
  }
  if (!PostWrite(*ov, data, len)) {
    _writeBusy.store(false);
    return false;
  }
  return true;
}

void ZwIocpPipe::Close()
{
  if (_file != INVALID_HANDLE_VALUE) {
    // Pending reads/writes complete with ERROR_OPERATION_ABORTED; a caller that needs
    // to observe them uses ZwIocpPipeManager::DeletePipe() instead of Close().
    ::CancelIoEx(_file, nullptr);
    ::CloseHandle(_file);
    _file = INVALID_HANDLE_VALUE;
  }
  _readBusy.store(false);
  _writeBusy.store(false);
  FreeOverlap(_readOv);
  FreeOverlap(_writeOv);
}
