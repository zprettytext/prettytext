#include "stdafx.h"
#include "CleanupSrvClient.h"

#include "../../../PrettyTextSrv/src/ipc/protocol.h"

#include <sddl.h>
#include <shellapi.h>
#include <algorithm>
#include <thread>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")

namespace cleanup_srv {
namespace {

using namespace ::pti::ipc;
using ::pti::u8;
using ::pti::u16;
using ::pti::u32;
using ::pti::u64;

std::wstring CurrentUserSidWide() {
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
  DWORD size = 0;
  ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::wstring sid;
  if (size > 0) {
    std::vector<BYTE> buffer(size);
    if (::GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
      LPWSTR text = nullptr;
      if (::ConvertSidToStringSidW(((TOKEN_USER*)buffer.data())->User.Sid, &text)) {
        sid.assign(text);
        ::LocalFree(text);
      }
    }
  }
  ::CloseHandle(token);
  return sid;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) return {};
  const int length = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(),
                                           nullptr, 0, nullptr, nullptr);
  if (length <= 0) return {};
  std::string out((size_t)length, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), out.data(), length,
                        nullptr, nullptr);
  return out;
}

std::string CurrentUserSidUtf8() {
  return WideToUtf8(CurrentUserSidWide());
}

std::string CurrentProfileUtf8() {
  wchar_t buffer[1024] = {0};
  const DWORD length = ::GetEnvironmentVariableW(L"USERPROFILE", buffer, _countof(buffer));
  if (length == 0 || length >= _countof(buffer)) return {};
  return WideToUtf8(std::wstring(buffer, length));
}

std::wstring PipeFullName() {
  std::wstring sid = CurrentUserSidWide();
  if (sid.empty()) sid = L"user";
  return L"\\\\.\\pipe\\" + instanceName(sid);
}

HANDLE OpenPipe() {
  const std::wstring name = PipeFullName();
  return ::CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                       OPEN_EXISTING, 0, nullptr);
}

// The server creates its next listening instance right after accepting a
// connection, so a connect that lands in that gap fails with
// ERROR_PIPE_BUSY / FILE_NOT_FOUND. Retry briefly instead of failing the job.
HANDLE OpenPipeRetry(int timeoutMs) {
  const int attempts = timeoutMs > 0 ? (timeoutMs / 50) : 1;
  DWORD lastError = 0;
  for (int i = 0; i < attempts; ++i) {
    HANDLE h = OpenPipe();
    if (h != INVALID_HANDLE_VALUE) return h;
    lastError = ::GetLastError();
    if (lastError == ERROR_PIPE_BUSY) {
      const std::wstring name = PipeFullName();
      ::WaitNamedPipeW(name.c_str(), 100);
    } else {
      ::Sleep(50);
    }
  }
  LOG(WARNING) << "[cleanup] OpenPipe failed after retries: " << lastError;
  return INVALID_HANDLE_VALUE;
}

// Reads frames until one matches (type, requestId). Pushes that belong to the
// shared pipe (MSG_INDEX_STATE_ACK on accept, anything else) are skipped.
bool ReadReply(HANDLE h, u16 type, u32 requestId, std::vector<u8>& payload) {
  for (int guard = 0; guard < 64; ++guard) {
    FrameHeader hdr{};
    std::vector<u8> body;
    if (!readFrame(h, hdr, body)) return false;
    if (hdr.type == type && (requestId == 0 || hdr.requestId == requestId)) {
      payload = std::move(body);
      return true;
    }
  }
  return false;
}

u32 NextRequestId() {
  static std::atomic<uint32_t> next{ 1 };
  return next.fetch_add(1);
}

std::vector<u8> EncodeHello() {
  Writer w;
  w.str(CurrentUserSidUtf8());
  w.str(CurrentProfileUtf8());
  return std::move(w.buf);
}

void SendCancelConnection(const std::string& jobId) {
  HANDLE h = OpenPipe();
  if (h == INVALID_HANDLE_VALUE) return;
  Writer w;
  w.str(jobId);
  const u32 id = NextRequestId();
  if (writeFrame(h, MSG_CLEANUP_CANCEL, id, w.buf.data(), (u32)w.buf.size())) {
    std::vector<u8> reply;
    ReadReply(h, MSG_CLEANUP_CANCEL, id, reply);
  }
  ::CloseHandle(h);
}

std::wstring EnvVarW(const wchar_t* name) {
  wchar_t buffer[1024] = {0};
  const DWORD length = ::GetEnvironmentVariableW(name, buffer, _countof(buffer));
  if (length == 0 || length >= _countof(buffer)) return {};
  return std::wstring(buffer, length);
}

std::wstring ServiceDbDir() {
  const std::wstring overridePath = EnvVarW(L"PRETTYTEXT_MMF_DB");
  if (!overridePath.empty()) {
    const size_t sep = overridePath.find_last_of(L"\\/");
    if (sep != std::wstring::npos && sep >= 2) return overridePath.substr(0, sep);
  }
  std::wstring base = EnvVarW(L"APPDATA");
  if (base.empty()) {
    wchar_t exePath[MAX_PATH] = {0};
    if (::GetModuleFileNameW(nullptr, exePath, _countof(exePath)) > 0) {
      std::wstring dir(exePath);
      const size_t sep = dir.find_last_of(L"\\/");
      if (sep != std::wstring::npos) dir.resize(sep);
      base = dir;
    }
  }
  // Same directory the editor-side index client hands to the service.
  return base + L"\\prettytext\\file_index" + instanceSuffix();
}

void EnsureDirectory(const std::wstring& dir) {
  for (size_t i = 3; i <= dir.size(); ++i) {
    if (i < dir.size() && dir[i] != L'\\' && dir[i] != L'/') continue;
    ::CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
  }
}

std::wstring FindServiceExe() {
  wchar_t exePath[MAX_PATH] = {0};
  if (::GetModuleFileNameW(nullptr, exePath, _countof(exePath)) == 0) return {};
  std::wstring dir(exePath);
  const size_t sep = dir.find_last_of(L"\\/");
  if (sep == std::wstring::npos) return {};
  dir.resize(sep);
  const std::wstring candidate = dir + L"\\prettytext_srv.exe";
  return ::GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES ? candidate : std::wstring();
}

// Starts prettytext_srv on demand (one UAC prompt per process). Returns true once
// the pipe accepts a connection. If the user declines elevation or the service
// is not next to the host executable, returns false and the service stays off.
bool EnsureServiceStarted(std::string* error) {
  HANDLE probe = OpenPipe();
  if (probe != INVALID_HANDLE_VALUE) {
    ::CloseHandle(probe);
    return true;
  }

  static std::atomic<bool> launchAttempted{ false };
  if (launchAttempted.exchange(true)) {
    LOG(WARNING) << "[cleanup] service launch already attempted in this process";
    if (error) *error = "service_launch_already_attempted";
    return false;
  }

  const std::wstring exe = FindServiceExe();
  if (exe.empty()) {
    LOG(WARNING) << "[cleanup] prettytext_srv.exe not found next to the host executable";
    if (error) *error = "service_exe_missing";
    return false;
  }
  const std::wstring dbDir = ServiceDbDir();
  EnsureDirectory(dbDir);
  // Identity checks stay on: never pass --allow-any-client here.
  const std::wstring args = L"\"" + dbDir + L"\"";
  LOG(INFO) << "[cleanup] launching service: " << WideToUtf8(exe) << " " << WideToUtf8(dbDir);

  SHELLEXECUTEINFOW sei{};
  sei.cbSize     = sizeof(sei);
  sei.fMask      = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
  sei.lpVerb     = L"runas";
  sei.lpFile     = exe.c_str();
  sei.lpParameters = args.c_str();
  sei.nShow      = SW_HIDE;
  if (!::ShellExecuteExW(&sei)) {
    const DWORD err = ::GetLastError();
    LOG(WARNING) << "[cleanup] ShellExecuteEx(runas) failed: " << err;
    if (error) *error = (err == ERROR_CANCELLED) ? "elevation_declined" : "service_launch_failed";
    return false;
  }
  if (sei.hProcess) ::CloseHandle(sei.hProcess);

  // The pipe appears as soon as the service finishes its startup; poll briefly.
  for (int i = 0; i < 100; ++i) {
    probe = OpenPipe();
    if (probe != INVALID_HANDLE_VALUE) {
      ::CloseHandle(probe);
      LOG(INFO) << "[cleanup] service pipe is up";
      return true;
    }
    ::Sleep(100);
  }
  LOG(WARNING) << "[cleanup] service did not open its pipe within 10s";
  if (error) *error = "service_not_ready";
  return false;
}

}  // namespace

ServiceInfo QueryService() {
  ServiceInfo info;
  HANDLE h = OpenPipe();
  if (h == INVALID_HANDLE_VALUE) {
    std::string launchError;
    if (!EnsureServiceStarted(&launchError)) return info;
    h = OpenPipeRetry(3000);
    if (h == INVALID_HANDLE_VALUE) return info;
  }

  const u32 capsId = NextRequestId();
  std::vector<u8> reply;
  if (writeFrame(h, MSG_CLEANUP_CAPS, capsId, nullptr, 0) &&
      ReadReply(h, MSG_CLEANUP_CAPS, capsId, reply) && reply.size() >= 8) {
    Reader r(reply.data(), reply.size());
    const u32 supported = r.u32_();
    r.u32_();  // protocol version
    info.ok = supported != 0;
  }

  if (info.ok) {
    const std::vector<u8> hello = EncodeHello();
    const u32 helloId = NextRequestId();
    std::vector<u8> helloReply;
    if (writeFrame(h, MSG_CLEANUP_HELLO, helloId, hello.data(), (u32)hello.size()) &&
        ReadReply(h, MSG_CLEANUP_HELLO, helloId, helloReply)) {
      Reader r(helloReply.data(), helloReply.size());
      r.str();  // service sid
      r.str();  // service profile
      const u32 sameUser = r.u32_();
      info.sameUser = r.ok && sameUser != 0;
    }
  }

  ::CloseHandle(h);
  return info;
}

bool RunPermanentJob(const JobRequest& request,
                     const std::function<void(const JobProgress&)>& onProgress,
                     const std::atomic<bool>* cancelFlag,
                     JobResult& out,
                     std::string& transportError) {
  out = JobResult{};
  transportError.clear();

  HANDLE h = OpenPipe();
  if (h == INVALID_HANDLE_VALUE) {
    std::string launchError;
    if (EnsureServiceStarted(&launchError)) h = OpenPipeRetry(3000);
    if (h == INVALID_HANDLE_VALUE) {
      transportError = launchError.empty() ? std::string("service_unavailable") : launchError;
      LOG(WARNING) << "[cleanup] cannot connect to service: " << transportError;
      return false;
    }
  }

  // HELLO on this connection: the service marks the connection as allowed only
  // when SID and profile match its own account.
  {
    const std::vector<u8> hello = EncodeHello();
    const u32 helloId = NextRequestId();
    std::vector<u8> reply;
    if (!writeFrame(h, MSG_CLEANUP_HELLO, helloId, hello.data(), (u32)hello.size()) ||
        !ReadReply(h, MSG_CLEANUP_HELLO, helloId, reply)) {
      ::CloseHandle(h);
      transportError = "hello_failed";
      return false;
    }
    Reader r(reply.data(), reply.size());
    r.str();
    r.str();
    const u32 sameUser = r.u32_();
    if (!r.ok || sameUser == 0) {
      ::CloseHandle(h);
      out.ok = false;
      out.error = "hello_required";
      return true;
    }
  }

  std::vector<u8> jobPayload;
  {
    Writer w;
    w.str(request.jobId);
    w.u32_((u32)request.categories.size());
    for (const std::string& id : request.categories) w.str(id);
    w.u64_(request.minAgeMs);
    w.u64_(request.protectRecentMs);
    jobPayload = std::move(w.buf);
  }

  const u32 jobRequestId = NextRequestId();
  std::vector<u8> reply;
  if (!writeFrame(h, MSG_CLEANUP_JOB, jobRequestId, jobPayload.data(), (u32)jobPayload.size()) ||
      !ReadReply(h, MSG_CLEANUP_JOB, jobRequestId, reply)) {
    ::CloseHandle(h);
    transportError = "job_start_failed";
    return false;
  }
  {
    Reader r(reply.data(), reply.size());
    const u32 accepted = r.u32_();
    const std::string error = r.str();
    if (accepted == 0) {
      ::CloseHandle(h);
      out.ok = false;
      out.error = error.empty() ? std::string("rejected") : error;
      return true;
    }
  }

  std::atomic<bool> finished{ false };
  std::thread cancelWatcher;
  if (cancelFlag != nullptr) {
    const std::string jobId = request.jobId;
    cancelWatcher = std::thread([cancelFlag, &finished, jobId] {
      while (!finished.load()) {
        if (cancelFlag->load()) {
          SendCancelConnection(jobId);
          return;
        }
        ::Sleep(100);
      }
    });
  }

  bool transportOk = true;
  for (;;) {
    FrameHeader hdr{};
    std::vector<u8> body;
    if (!readFrame(h, hdr, body)) {
      transportOk = false;
      transportError = "service_lost";
      break;
    }
    if (hdr.type == MSG_CLEANUP_PROGRESS && hdr.requestId == jobRequestId) {
      if (onProgress) {
        const CleanupProgressWire p = decodeCleanupProgress(body.data(), body.size());
        JobProgress jp;
        jp.categoryId  = p.categoryId;
        jp.phase       = p.phase;
        jp.filesDone   = p.filesDone;
        jp.filesTotal  = p.filesTotal;
        jp.bytesDone   = p.bytesDone;
        jp.bytesTotal  = p.bytesTotal;
        jp.currentPath = p.currentPath;
        jp.elapsedMs   = p.elapsedMs;
        onProgress(jp);
      }
      continue;
    }
    if (hdr.type == MSG_CLEANUP_DONE && hdr.requestId == jobRequestId) {
      const CleanupDoneWire w = decodeCleanupDone(body.data(), body.size());
      out.ok                = w.ok != 0;
      out.canceled          = w.canceled != 0;
      out.error             = w.error;
      out.freedBytes        = w.freedBytes;
      out.deletedFiles      = w.deletedFiles;
      out.failedFiles       = w.failedFiles;
      out.failuresTruncated = w.failuresTruncated != 0;
      out.failures.reserve(w.failures.size());
      for (const CleanupFailureWire& f : w.failures) {
        JobFailure jf;
        jf.path       = f.path;
        jf.categoryId = f.categoryId;
        jf.reason     = f.reason;
        jf.retryable  = f.retryable != 0;
        out.failures.push_back(std::move(jf));
      }
      out.categories.reserve(w.categories.size());
      for (const CleanupCategoryWire& c : w.categories) {
        JobCategoryResult jc;
        jc.id            = c.id;
        jc.state         = c.state;
        jc.measuredBytes = c.measuredBytes;
        jc.deletedBytes  = c.deletedBytes;
        jc.deletedFiles  = c.deletedFiles;
        jc.failedFiles   = c.failedFiles;
        jc.failedBytes   = c.failedBytes;
        jc.accessDenied  = c.accessDenied;
        jc.inUse         = c.inUse;
        jc.pathTooLong   = c.pathTooLong;
        jc.recent        = c.recent;
        jc.other         = c.other;
        out.categories.push_back(std::move(jc));
      }
      break;
    }
    // Other pushes (e.g. late status broadcasts) are ignored.
  }

  finished.store(true);
  if (cancelWatcher.joinable()) cancelWatcher.join();
  ::CloseHandle(h);
  return transportOk;
}

}  // namespace cleanup_srv
