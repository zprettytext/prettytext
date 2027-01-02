#include "stdafx.h"
#include "ProcessSampler.h"

#include <windows.h>
#include <ws2tcpip.h>   // pulls netioapi.h: GetIfTable2 / MIB_IF_TABLE2 / FreeMibTable
#include <iphlpapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <cwchar>
#include <cwctype>
// ole32.lib is needed for CreateStreamOnHGlobal (PNG output).
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib, "ole32.lib")

#include <algorithm>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/helper/wintools.h"

// ---------------------------------------------------------------------------
// Local, documented copy of SYSTEM_PROCESS_INFORMATION (kernel provides it via
// NtQuerySystemInformation(SystemProcessInformation)). We only rely on fields
// that have been stable across Windows versions. ntdll is resolved dynamically
// so no import table change / no winternl.h dependency is needed.
// ---------------------------------------------------------------------------
namespace {

using NtQuerySystemInformationFn =
    NTSTATUS(WINAPI*)(int SystemInformationClass, PVOID SystemInformation,
                      ULONG SystemInformationLength, PULONG ReturnLength);
using NtQueryInformationProcessFn =
    NTSTATUS(WINAPI*)(HANDLE ProcessHandle, int ProcessInformationClass,
                      PVOID ProcessInformation, ULONG ProcessInformationLength,
                      PULONG ReturnLength);

struct TmUnicodeString {
  USHORT Length;
  USHORT MaximumLength;
  PWSTR Buffer;
};

struct TmSystemProcessInformation {
  ULONG NextEntryOffset;
  ULONG NumberOfThreads;
  LARGE_INTEGER WorkingSetPrivate;  // reserved on newer builds; not read
  ULONG HardFaultCount;
  ULONG NumberOfThreadsHighWatermark;
  ULONGLONG CycleTime;
  LARGE_INTEGER CreateTime;
  LARGE_INTEGER UserTime;
  LARGE_INTEGER KernelTime;
  TmUnicodeString ImageName;
  LONG BasePriority;
  HANDLE UniqueProcessId;
  HANDLE InheritedFromUniqueProcessId;
  ULONG HandleCount;
  ULONG SessionId;
  ULONG_PTR UniqueProcessKey;
  SIZE_T PeakVirtualSize;
  SIZE_T VirtualSize;
  ULONG PageFaultCount;
  SIZE_T PeakWorkingSetSize;
  SIZE_T WorkingSetSize;
  SIZE_T QuotaPeakPagedPoolUsage;
  SIZE_T QuotaPagedPoolUsage;
  SIZE_T QuotaPeakNonPagedPoolUsage;
  SIZE_T QuotaNonPagedPoolUsage;
  SIZE_T PagefileUsage;
  SIZE_T PeakPagefileUsage;
  SIZE_T PrivatePageCount;
  LARGE_INTEGER ReadOperationCount;
  LARGE_INTEGER WriteOperationCount;
  LARGE_INTEGER OtherOperationCount;
  LARGE_INTEGER ReadTransferCount;
  LARGE_INTEGER WriteTransferCount;
  LARGE_INTEGER OtherTransferCount;
};

constexpr LONG kStatusInfoLengthMismatch = (LONG)0xC0000004L;  // NTSTATUS
constexpr int kSystemProcessInformation = 5;
constexpr int kProcessCommandLineInformation = 60;  // ProcessCommandLineInformation

NtQuerySystemInformationFn LoadNtQuerySystemInformation() {
  HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
  if (!ntdll) return nullptr;
  return reinterpret_cast<NtQuerySystemInformationFn>(
      ::GetProcAddress(ntdll, "NtQuerySystemInformation"));
}

NtQueryInformationProcessFn LoadNtQueryInformationProcess() {
  HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
  if (!ntdll) return nullptr;
  return reinterpret_cast<NtQueryInformationProcessFn>(
      ::GetProcAddress(ntdll, "NtQueryInformationProcess"));
}

NtQuerySystemInformationFn g_ntQuerySysInfo = LoadNtQuerySystemInformation();
NtQueryInformationProcessFn g_ntQueryInfoProc = LoadNtQueryInformationProcess();

struct ProcInfo {
  uint32_t pid = 0;
  uint32_t ppid = 0;
  std::wstring name;
  uint64_t create100ns = 0;   // 100ns ticks since 1601
  uint64_t user100ns = 0;
  uint64_t kernel100ns = 0;
  int64_t wsBytes = 0;        // WorkingSetSize
  int64_t privateBytes = 0;   // PagefileUsage / private bytes
  uint32_t threads = 0;
  uint32_t handles = 0;
  uint32_t session = 0;
  int32_t basePriority = 0;
  int64_t readBytes = 0;      // cumulative ReadTransferCount
  int64_t writeBytes = 0;     // cumulative WriteTransferCount
};

struct PrevRecord {
  uint64_t create100ns = 0;
  uint64_t cpu100ns = 0;   // user + kernel
  uint64_t readBytes = 0;
  uint64_t writeBytes = 0;
};

std::mutex g_mtx;
std::unordered_map<uint32_t, PrevRecord> g_prev;
bool g_snapInited = false;
uint64_t g_snapWall100ns = 0;

FILETIME g_preIdle = {}, g_preKernel = {}, g_preUser = {};
bool g_cpuInit = false;

bool g_netInit = false;
ULONG64 g_preNetIn = 0;
ULONG64 g_preNetOut = 0;
uint64_t g_preNetWall100ns = 0;

constexpr uint64_t kUnixEpoch100ns = 116444736000000000ULL;  // 1601 -> 1970

// Lightweight step timing. Every handler runs on the serial backend lane
// (see RunInWorkerAndReply), so a blocking call stalls every queued task_manager_*
// request. The "begin" line is the last thing logged before a potentially blocking
// call, so if the process list stops updating the final "begin" without a matching
// "end" pinpoints the step that hung.
uint64_t NowMs() { return ::GetTickCount64(); }

class ScopeLog {
 public:
  explicit ScopeLog(const char* name) : name_(name), start_ms_(NowMs()) {
    LOG(INFO) << "[taskmgr] " << name_ << " begin";
  }
  ~ScopeLog() {
    LOG(INFO) << "[taskmgr] " << name_ << " end, elapsed_ms=" << (NowMs() - start_ms_);
  }
  ScopeLog(const ScopeLog&) = delete;
  ScopeLog& operator=(const ScopeLog&) = delete;

 private:
  const char* name_;
  uint64_t start_ms_;
};

uint64_t WallNow100ns() {
  FILETIME ft;
  ::GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return u.QuadPart;
}

uint32_t CpuCoreCount() {
  static uint32_t s_cores = [] {
    SYSTEM_INFO si;
    ::GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? si.dwNumberOfProcessors : 1;
  }();
  return s_cores;
}

bool QueryAllProcesses(std::vector<ProcInfo>& out) {
  out.clear();
  if (!g_ntQuerySysInfo) {
    LOG(WARNING) << "[taskmgr] QueryAllProcesses: NtQuerySystemInformation unavailable";
    return false;
  }

  const uint64_t start_ms = NowMs();
  ULONG bufSize = 1024 * 1024;
  for (int attempt = 0; attempt < 8; ++attempt) {
    std::vector<BYTE> buffer(bufSize);
    ULONG returned = 0;
    LOG(INFO) << "[taskmgr] QueryAllProcesses: NtQuerySystemInformation call, attempt="
              << attempt << " bufsize=" << bufSize;
    NTSTATUS st = g_ntQuerySysInfo(kSystemProcessInformation, buffer.data(),
                                   bufSize, &returned);
    if (st == 0) {
      BYTE* p = buffer.data();
      for (;;) {
        auto* spi = reinterpret_cast<TmSystemProcessInformation*>(p);
        uintptr_t pid = reinterpret_cast<uintptr_t>(spi->UniqueProcessId);
        if (pid != 0) {
          ProcInfo pi;
          pi.pid = static_cast<uint32_t>(pid);
          pi.ppid = static_cast<uint32_t>(
              reinterpret_cast<uintptr_t>(spi->InheritedFromUniqueProcessId));
          pi.create100ns = static_cast<uint64_t>(spi->CreateTime.QuadPart);
          pi.user100ns = static_cast<uint64_t>(spi->UserTime.QuadPart);
          pi.kernel100ns = static_cast<uint64_t>(spi->KernelTime.QuadPart);
          pi.threads = spi->NumberOfThreads;
          pi.handles = spi->HandleCount;
          pi.session = spi->SessionId;
          pi.basePriority = spi->BasePriority;
          pi.wsBytes = static_cast<int64_t>(spi->WorkingSetSize);
          pi.privateBytes = static_cast<int64_t>(spi->PagefileUsage);
          pi.readBytes = static_cast<int64_t>(spi->ReadTransferCount.QuadPart);
          pi.writeBytes = static_cast<int64_t>(spi->WriteTransferCount.QuadPart);
          if (spi->ImageName.Length > 0 && spi->ImageName.Buffer) {
            int len = spi->ImageName.Length / static_cast<int>(sizeof(wchar_t));
            pi.name.assign(spi->ImageName.Buffer, len);
          }
          out.push_back(std::move(pi));
        }
        if (spi->NextEntryOffset == 0) break;
        p += spi->NextEntryOffset;
      }
      LOG(INFO) << "[taskmgr] QueryAllProcesses: ok, count=" << out.size()
                << " elapsed_ms=" << (NowMs() - start_ms);
      return true;
    }
    if (st == kStatusInfoLengthMismatch) {
      ULONG next = returned > 0 ? returned + 64 * 1024 : bufSize * 2;
      LOG(INFO) << "[taskmgr] QueryAllProcesses: length mismatch, returned=" << returned
                << " bufsize=" << bufSize << " next=" << next;
      bufSize = std::max(bufSize * 2, next);
      continue;
    }
    LOG(WARNING) << "[taskmgr] QueryAllProcesses: NtQuerySystemInformation failed, status=0x"
                 << std::hex << static_cast<unsigned long>(st);
    return false;  // any other error
  }
  LOG(WARNING) << "[taskmgr] QueryAllProcesses: gave up after 8 attempts, last bufsize="
               << bufSize << " elapsed_ms=" << (NowMs() - start_ms);
  return false;
}

double ReadGlobalCpuPercent() {
  FILETIME idle, kernel, user;
  if (!::GetSystemTimes(&idle, &kernel, &user)) return 0.0;

  auto sub = [](const FILETIME& a, const FILETIME& b) {
    LARGE_INTEGER la, lb;
    la.LowPart = a.dwLowDateTime;
    la.HighPart = a.dwHighDateTime;
    lb.LowPart = b.dwLowDateTime;
    lb.HighPart = b.dwHighDateTime;
    return la.QuadPart - lb.QuadPart;
  };

  double usage = 0.0;
  if (g_cpuInit) {
    LONGLONG idleDiff = sub(idle, g_preIdle);
    LONGLONG kernelDiff = sub(kernel, g_preKernel);
    LONGLONG userDiff = sub(user, g_preUser);
    LONGLONG totalDiff = kernelDiff + userDiff;
    if (totalDiff > 0) {
      usage = 100.0 * static_cast<double>(totalDiff - idleDiff) /
              static_cast<double>(totalDiff);
      if (usage < 0.0) usage = 0.0;
      if (usage > 100.0) usage = 100.0;
    }
  } else {
    g_cpuInit = true;
  }
  g_preIdle = idle;
  g_preKernel = kernel;
  g_preUser = user;
  return usage;
}

// Best-effort elevation enable so protected process termination fails with a
// meaningful error rather than always access-denied.
void EnableSeDebugPrivilege() {
  static bool s_done = [] {
    HANDLE token = nullptr;
    if (::OpenProcessToken(::GetCurrentProcess(),
                           TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
      TOKEN_PRIVILEGES tp = {};
      tp.PrivilegeCount = 1;
      tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
      if (::LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME,
                                  &tp.Privileges[0].Luid)) {
        ::AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
      }
      ::CloseHandle(token);
    }
    return true;
  }();
  (void)s_done;
}

std::string ErrorText(DWORD code) {
  if (code == ERROR_ACCESS_DENIED) return "access_denied(5)";
  if (code == ERROR_INVALID_PARAMETER) return "invalid_parameter(87)";
  if (code == ERROR_NOT_FOUND) return "not_found(1168)";
  return "error(" + std::to_string(code) + ")";
}

// True only when the pid is confirmed gone. Access-denied (protected/elevated)
// is NOT treated as gone.
bool IsProcessGone(uint32_t pid) {
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (h) {
    DWORD code = 0;
    BOOL ok = ::GetExitCodeProcess(h, &code);
    ::CloseHandle(h);
    return ok && code != STILL_ACTIVE;
  }
  DWORD e = ::GetLastError();
  return e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_FOUND;
}

// Returns the top-level visible window title for pid, best effort.
std::wstring FindWindowTitle(uint32_t pid) {
  struct Ctx {
    uint32_t pid;
    std::wstring title;
  };
  struct Ctx ctx;
  ctx.pid = pid;
  ::EnumWindows(
      [](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lParam);
        DWORD winPid = 0;
        ::GetWindowThreadProcessId(hwnd, &winPid);
        if (winPid != c->pid) return TRUE;
        if (!::IsWindowVisible(hwnd)) return TRUE;
        wchar_t buf[512] = {};
        int n = ::GetWindowTextW(hwnd, buf, 512);
        if (n > 0) {
          c->title.assign(buf, n);
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&ctx));
  return ctx.title;
}

std::wstring GetProcessUserName(uint32_t pid) {
  std::wstring out;
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return out;
  HANDLE token = nullptr;
  if (::OpenProcessToken(h, TOKEN_QUERY, &token)) {
    DWORD need = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &need);
    if (need > 0) {
      std::vector<BYTE> buf(need);
      PTOKEN_USER tu = reinterpret_cast<PTOKEN_USER>(buf.data());
      if (::GetTokenInformation(token, TokenUser, buf.data(), need, &need) &&
          tu->User.Sid) {
        wchar_t name[256] = {}, dom[256] = {};
        DWORD nLen = 256, dLen = 256;
        SID_NAME_USE use = SidTypeUnknown;
        if (::LookupAccountSidW(nullptr, tu->User.Sid, name, &nLen, dom, &dLen,
                                &use)) {
          if (dom[0]) {
            out = dom;
            out += L"\\";
          }
          out += name;
        }
      }
    }
    ::CloseHandle(token);
  }
  ::CloseHandle(h);
  return out;
}

bool ReadProcessCommandLine(uint32_t pid, std::wstring& out) {
  out.clear();
  if (!g_ntQueryInfoProc) return false;
  HANDLE h = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE,
                           pid);
  if (!h) return false;

  ULONG cap = 4096;
  while (cap <= 8 * 1024 * 1024) {
    std::vector<BYTE> buf(cap);
    ULONG returned = 0;
    NTSTATUS st = g_ntQueryInfoProc(h, kProcessCommandLineInformation,
                                    buf.data(), cap, &returned);
    if (st == 0) {
      auto* us = reinterpret_cast<TmUnicodeString*>(buf.data());
      size_t offset = sizeof(TmUnicodeString);
      USHORT len = us->Length;
      if (len > 0 && offset + len <= buf.size()) {
        out.assign(reinterpret_cast<const wchar_t*>(buf.data() + offset),
                   len / sizeof(wchar_t));
      }
      ::CloseHandle(h);
      return true;
    }
    if (st == kStatusInfoLengthMismatch) {
      cap *= 2;
      continue;
    }
    ::CloseHandle(h);
    return false;
  }
  ::CloseHandle(h);
  return false;
}

json MakeKillResult(bool ok, const char* detail,
                    const std::vector<uint32_t>& killed,
                    const std::vector<std::pair<uint32_t, std::string>>& failed) {
  json res;
  res["ok"] = ok;
  res["detail"] = detail;
  res["killed"] = json::array();
  for (uint32_t pid : killed) res["killed"].push_back(pid);
  res["failed"] = json::array();
  for (const auto& f : failed) {
    json o;
    o["pid"] = f.first;
    o["error"] = f.second;
    res["failed"].push_back(std::move(o));
  }
  return res;
}

// ---------------------------------------------------------------------------
// Process icon -> PNG data URL. All task_manager_* jobs run serialized on the
// backend serial lane (see RunInWorkerAndReply), so the per-exe cache below needs
// no lock. Do not call these helpers from the UI thread.
// ---------------------------------------------------------------------------

struct HIconScoped {
  HICON h = nullptr;
  HIconScoped() = default;
  explicit HIconScoped(HICON icon) : h(icon) {}
  HIconScoped(const HIconScoped&) = delete;
  HIconScoped& operator=(const HIconScoped&) = delete;
  ~HIconScoped() {
    if (h) ::DestroyIcon(h);
  }
  void reset(HICON icon = nullptr) {
    if (h) ::DestroyIcon(h);
    h = icon;
  }
};

// Best-effort icon handles for an exe path. Primary source is the exe's own
// icon resources; when it has none we fall back to the shell file-type icon.
// *large / *small are caller-owned (DestroyIcon); either may be nullptr.
bool ExtractExeIconHandles(const std::wstring& exePath, HICON* large,
                           HICON* smalli) {
  *large = nullptr;
  *smalli = nullptr;
  if (::ExtractIconExW(exePath.c_str(), 0, large, smalli, 1) > 0) {
    return *large != nullptr || *smalli != nullptr;
  }
  SHFILEINFOW sfi = {};
  // SHGFI_ICON (without SHGFI_SMALLICON) returns the 32px shell "large" icon.
  if (::SHGetFileInfoW(exePath.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi,
                       sizeof(sfi),
                       SHGFI_ICON | SHGFI_USEFILEATTRIBUTES) &&
      sfi.hIcon) {
    *large = sfi.hIcon;
    return true;
  }
  return false;
}

std::string Base64Encode(const unsigned char* data, size_t len) {
  static const char kTable[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  size_t i = 0;
  while (i + 3 <= len) {
    uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                 (static_cast<uint32_t>(data[i + 1]) << 8) |
                 static_cast<uint32_t>(data[i + 2]);
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back(kTable[(v >> 6) & 0x3f]);
    out.push_back(kTable[v & 0x3f]);
    i += 3;
  }
  size_t rem = len - i;
  if (rem == 1) {
    uint32_t v = static_cast<uint32_t>(data[i]) << 16;
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back('=');
    out.push_back('=');
  } else if (rem == 2) {
    uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                 (static_cast<uint32_t>(data[i + 1]) << 8);
    out.push_back(kTable[(v >> 18) & 0x3f]);
    out.push_back(kTable[(v >> 12) & 0x3f]);
    out.push_back(kTable[(v >> 6) & 0x3f]);
    out.push_back('=');
  }
  return out;
}

bool EncodePngSource(IWICImagingFactory* wic, IWICBitmapSource* source, int width, int height,
                     std::vector<BYTE>& png) {
  Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
  if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr,
                                encoder.GetAddressOf())) || !encoder) {
    return false;
  }
  Microsoft::WRL::ComPtr<IStream> stream;
  if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf())) || !stream) {
    return false;
  }
  if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

  Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
  if (FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr)) || !frame) {
    return false;
  }
  if (FAILED(frame->Initialize(nullptr)) ||
      FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) {
    return false;
  }
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  if (FAILED(frame->SetPixelFormat(&format)) || FAILED(frame->WriteSource(source, nullptr)) ||
      FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
    return false;
  }

  STATSTG stat = {};
  if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
  const uint64_t length = stat.cbSize.QuadPart;
  if (length == 0 || length > 16 * 1024 * 1024) return false;
  png.resize(static_cast<size_t>(length));
  LARGE_INTEGER zero = {};
  if (FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
  ULONG got = 0;
  if (FAILED(stream->Read(png.data(), static_cast<ULONG>(png.size()), &got)) ||
      got != png.size()) {
    return false;
  }
  return true;
}

// Renders a HICON into a targetPx x targetPx transparent PNG and returns it as
// a base64 data URL. Does not take ownership of hIcon.
std::string HIconToPngDataUrl(HICON hIcon, int targetPx = 32) {
  if (!hIcon) return "";

  Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
  if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory1, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf()))) || !wic) {
    return "";
  }

  Microsoft::WRL::ComPtr<IWICBitmap> source;
  if (FAILED(wic->CreateBitmapFromHICON(hIcon, source.GetAddressOf())) || !source) return "";

  Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
  if (FAILED(wic->CreateBitmapScaler(scaler.GetAddressOf())) || !scaler) return "";
  if (FAILED(scaler->Initialize(source.Get(), static_cast<UINT>(targetPx),
                                static_cast<UINT>(targetPx),
                                WICBitmapInterpolationModeHighQualityCubic))) {
    return "";
  }

  Microsoft::WRL::ComPtr<IWICFormatConverter> converted;
  if (FAILED(wic->CreateFormatConverter(converted.GetAddressOf())) || !converted) return "";
  if (FAILED(converted->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom))) {
    return "";
  }

  std::vector<BYTE> png;
  if (!EncodePngSource(wic.Get(), converted.Get(), targetPx, targetPx, png)) return "";
  return "data:image/png;base64," + Base64Encode(png.data(), png.size());
}

// Data URL for a given exe path, cached by lower-cased path. Empty results are
// cached too so an exe without an icon is not re-extracted on every fetch.
std::string IconDataUrlForExePath(const std::wstring& exePath) {
  // Memoised per exe path; bounded because paths are open-ended over a long
  // session (temp installers, per-user folders) and each entry holds a PNG.
  constexpr size_t kMaxCachedIcons = 512;
  static std::unordered_map<std::wstring, std::string> s_urlByExe;
  std::wstring key = exePath;
  for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));
  auto it = s_urlByExe.find(key);
  if (it != s_urlByExe.end()) return it->second;
  if (s_urlByExe.size() >= kMaxCachedIcons) s_urlByExe.clear();

  std::string url;
  HICON large = nullptr;
  HICON smalli = nullptr;
  HIconScoped guardLarge, guardSmall;
  LOG(INFO) << "[taskmgr] icon: extract exe=" << w2utf(exePath);
  if (ExtractExeIconHandles(exePath, &large, &smalli)) {
    guardLarge.reset(large);
    guardSmall.reset(smalli);
    // Prefer the 32px "large" handle. The guards outlive the render call, so
    // the GDI+ source bitmap (which may reference the HICON) is destroyed
    // before the icons are freed.
    LOG(INFO) << "[taskmgr] icon: render png";
    url = HIconToPngDataUrl(large ? large : smalli);
  }
  LOG(INFO) << "[taskmgr] icon: done, url_bytes=" << url.size();
  s_urlByExe[key] = url;
  return url;
}

}  // namespace

namespace taskmgr {

json BuildSnapshot() {
  ScopeLog scope("snapshot");
  std::lock_guard<std::mutex> lock(g_mtx);

  std::vector<ProcInfo> procs;
  if (!QueryAllProcesses(procs)) {
    json err;
    err["error"] = "query_failed";
    return err;
  }

  // --- machine level stats ---
  double cpuPercent = ReadGlobalCpuPercent();

  LOG(INFO) << "[taskmgr] snapshot: GlobalMemoryStatusEx";
  MEMORYSTATUSEX mem = {};
  mem.dwLength = sizeof(mem);
  ::GlobalMemoryStatusEx(&mem);

  ULONG64 netIn = 0, netOut = 0;
  PMIB_IF_TABLE2 ifTable = nullptr;
  LOG(INFO) << "[taskmgr] snapshot: GetIfTable2";
  DWORD ifErr = ::GetIfTable2(&ifTable);
  if (ifErr == NO_ERROR) {
    for (ULONG i = 0; i < ifTable->NumEntries; ++i) {
      if (ifTable->Table[i].Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
      if (ifTable->Table[i].OperStatus != IfOperStatusUp) continue;
      netIn += ifTable->Table[i].InOctets;
      netOut += ifTable->Table[i].OutOctets;
    }
    ::FreeMibTable(ifTable);
  } else {
    LOG(WARNING) << "[taskmgr] snapshot: GetIfTable2 failed, error=" << ifErr;
  }

  uint64_t wallNow = WallNow100ns();
  double netRxBps = 0.0, netTxBps = 0.0;
  if (g_netInit) {
    double dt = static_cast<double>(wallNow - g_preNetWall100ns) / 1e7;
    if (dt > 1e-9) {
      double rx = netIn > g_preNetIn ? static_cast<double>(netIn - g_preNetIn) : 0.0;
      double tx = netOut > g_preNetOut ? static_cast<double>(netOut - g_preNetOut) : 0.0;
      netRxBps = rx / dt;
      netTxBps = tx / dt;
    }
  }
  g_netInit = true;
  g_preNetIn = netIn;
  g_preNetOut = netOut;
  g_preNetWall100ns = wallNow;

  // --- per-process deltas (first call establishes baselines -> zeros) ---
  double wallDeltaSec =
      g_snapInited ? static_cast<double>(wallNow - g_snapWall100ns) / 1e7 : 0.0;
  const double cores = static_cast<double>(CpuCoreCount());

  std::unordered_map<uint32_t, PrevRecord> next;
  double diskReadBpsTotal = 0.0, diskWriteBpsTotal = 0.0;

  json arr = json::array();
  for (const ProcInfo& pi : procs) {
    json o;
    o["pid"] = pi.pid;
    o["parent_pid"] = pi.ppid;
    o["name"] = w2utf(pi.name);
    o["session_id"] = pi.session;
    o["memory_ws"] = pi.wsBytes;
    o["memory_private"] = pi.privateBytes;
    o["thread_count"] = pi.threads;
    o["priority"] = pi.basePriority;
    o["status"] = "running";
    o["create_time_ms"] =
        pi.create100ns >= kUnixEpoch100ns
            ? static_cast<uint64_t>((pi.create100ns - kUnixEpoch100ns) / 10000)
            : 0ULL;

    double cpuPct = 0.0, readBps = 0.0, writeBps = 0.0;
    uint64_t curCpu = pi.user100ns + pi.kernel100ns;

    auto it = g_prev.find(pi.pid);
    bool canDelta =
        g_snapInited && wallDeltaSec > 1e-9 && it != g_prev.end() &&
        it->second.create100ns == pi.create100ns;
    if (canDelta) {
      const PrevRecord& pr = it->second;
      if (curCpu > pr.cpu100ns) {
        double cpuFrac = static_cast<double>(curCpu - pr.cpu100ns) /
                         (wallDeltaSec * 1e7 * cores);
        cpuPct = cpuFrac * 100.0;
        if (cpuPct > 100.0) cpuPct = 100.0;
        if (cpuPct < 0.0) cpuPct = 0.0;
      }
      if (pi.readBytes > 0 && static_cast<uint64_t>(pi.readBytes) > pr.readBytes) {
        readBps = static_cast<double>(
                      static_cast<uint64_t>(pi.readBytes) - pr.readBytes) /
                  wallDeltaSec;
      }
      if (pi.writeBytes > 0 &&
          static_cast<uint64_t>(pi.writeBytes) > pr.writeBytes) {
        writeBps = static_cast<double>(
                       static_cast<uint64_t>(pi.writeBytes) - pr.writeBytes) /
                   wallDeltaSec;
      }
    }

    o["cpu_percent"] = cpuPct;
    o["disk_read_bps"] = readBps;
    o["disk_write_bps"] = writeBps;

    diskReadBpsTotal += readBps;
    diskWriteBpsTotal += writeBps;

    PrevRecord rec;
    rec.create100ns = pi.create100ns;
    rec.cpu100ns = curCpu;
    rec.readBytes = static_cast<uint64_t>(pi.readBytes);
    rec.writeBytes = static_cast<uint64_t>(pi.writeBytes);
    next[pi.pid] = rec;

    arr.push_back(std::move(o));
  }

  g_prev.swap(next);
  g_snapWall100ns = wallNow;
  g_snapInited = true;

  json res;
  res["stats"]["cpu_percent"] = cpuPercent;
  res["stats"]["cpus_count"] = CpuCoreCount();
  res["stats"]["total_memory"] = static_cast<uint64_t>(mem.ullTotalPhys);
  res["stats"]["used_memory"] = static_cast<uint64_t>(mem.ullTotalPhys - mem.ullAvailPhys);
  res["stats"]["net_rx_bps"] = netRxBps;
  res["stats"]["net_tx_bps"] = netTxBps;
  res["stats"]["disk_read_bps"] = diskReadBpsTotal;
  res["stats"]["disk_write_bps"] = diskWriteBpsTotal;
  res["processes"] = std::move(arr);
  res["timestamp_ms"] =
      wallNow >= kUnixEpoch100ns
          ? static_cast<uint64_t>((wallNow - kUnixEpoch100ns) / 10000)
          : 0ULL;
  LOG(INFO) << "[taskmgr] snapshot: built json, processes=" << procs.size();
  return res;
}

json BuildProcessDetail(uint32_t pid) {
  if (pid == 0) {
    json err;
    err["error"] = "invalid_pid";
    return err;
  }

  ScopeLog scope("process_detail");
  LOG(INFO) << "[taskmgr] process_detail: pid=" << pid;

  std::vector<ProcInfo> procs;
  QueryAllProcesses(procs);

  const ProcInfo* found = nullptr;
  std::unordered_map<uint32_t, std::wstring> nameByPid;
  for (const ProcInfo& pi : procs) {
    nameByPid[pi.pid] = pi.name;
    if (pi.pid == pid) found = &pi;
  }

  std::wstring parentName;
  if (found) {
    auto it = nameByPid.find(found->ppid);
    if (it != nameByPid.end()) parentName = it->second;
  }

  std::wstring exePath;
  HANDLE hLimited = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (hLimited) {
    WCHAR buf[MAX_PATH];
    DWORD size = MAX_PATH;
    if (::QueryFullProcessImageNameW(hLimited, 0, buf, &size)) {
      exePath.assign(buf, size);
    }
  }

  std::wstring cmdLine;
  LOG(INFO) << "[taskmgr] process_detail: ReadProcessCommandLine pid=" << pid;
  ReadProcessCommandLine(pid, cmdLine);

  LOG(INFO) << "[taskmgr] process_detail: FindWindowTitle pid=" << pid;
  std::wstring winTitle = FindWindowTitle(pid);
  // LookupAccountSid below can block for a long time on domain-joined machines
  // when no domain controller is reachable.
  LOG(INFO) << "[taskmgr] process_detail: GetProcessUserName pid=" << pid;
  std::wstring userName = GetProcessUserName(pid);

  uint64_t start100ns = found ? found->create100ns : 0;
  uint64_t cpu100ns = 0;
  int64_t ws = found ? found->wsBytes : 0;
  int64_t peakWs = 0;
  int64_t priv = found ? found->privateBytes : 0;
  uint32_t threadCount = found ? found->threads : 0;
  DWORD handleCount = 0;
  int32_t priority = found ? found->basePriority : 0;
  uint32_t session = found ? found->session : 0;

  if (hLimited) {
    FILETIME c, e, k, u;
    if (::GetProcessTimes(hLimited, &c, &e, &k, &u)) {
      ULARGE_INTEGER lc;
      lc.LowPart = c.dwLowDateTime;
      lc.HighPart = c.dwHighDateTime;
      start100ns = lc.QuadPart;
      ULARGE_INTEGER lk, lu;
      lk.LowPart = k.dwLowDateTime;
      lk.HighPart = k.dwHighDateTime;
      lu.LowPart = u.dwLowDateTime;
      lu.HighPart = u.dwHighDateTime;
      cpu100ns = lk.QuadPart + lu.QuadPart;
    }
    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    pmc.cb = sizeof(pmc);
    if (::GetProcessMemoryInfo(
            hLimited, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
            sizeof(pmc))) {
      ws = static_cast<int64_t>(pmc.WorkingSetSize);
      peakWs = static_cast<int64_t>(pmc.PeakWorkingSetSize);
      priv = static_cast<int64_t>(pmc.PrivateUsage);
    }
    ::GetProcessHandleCount(hLimited, &handleCount);
    ::CloseHandle(hLimited);
  }

  json res;
  res["pid"] = pid;
  res["parent_pid"] = found ? found->ppid : 0;
  res["name"] = found ? w2utf(found->name) : std::string();
  res["parent_name"] = w2utf(parentName);
  res["exe_path"] = w2utf(exePath);
  res["command_line"] = w2utf(cmdLine);
  res["window_title"] = w2utf(winTitle);
  res["start_time_ms"] = start100ns >= kUnixEpoch100ns
                             ? static_cast<uint64_t>((start100ns - kUnixEpoch100ns) / 10000)
                             : 0ULL;
  res["cpu_time_ms"] = cpu100ns / 10000ULL;
  res["memory_ws"] = ws;
  res["peak_ws"] = peakWs;
  res["private_bytes"] = priv;
  res["thread_count"] = threadCount;
  res["handles"] = handleCount;
  res["session_id"] = session;
  res["priority"] = priority;
  res["user_name"] = w2utf(userName);
  res["suspended"] = false;
  res["status"] = "running";
  return res;
}

// Small PNG (32x32) exe icon for a pid as a data URL. Returns { "icon": "" }
// when the pid has no resolvable exe (Idle, protected/system, already exited)
// or the exe exposes no icon. Never fails the call.
json BuildProcessIcon(uint32_t pid) {
  ScopeLog scope("process_icon");
  json res;
  res["icon"] = "";
  if (pid == 0) return res;  // System Idle Process
  std::wstring exePath = GetProcessExePath(pid);
  LOG(INFO) << "[taskmgr] process_icon: pid=" << pid;
  if (exePath.empty()) return res;
  res["icon"] = IconDataUrlForExePath(exePath);
  return res;
}

// Exe path + raw command line for a pid. Much cheaper than BuildProcessDetail
// (no process or window enumeration); used to annotate rows with the command
// line arguments. Empty strings when the process cannot be queried.
json BuildProcessCommandLine(uint32_t pid) {
  ScopeLog scope("process_cmdline");
  json res;
  res["exe_path"] = "";
  res["command_line"] = "";
  if (pid == 0) return res;  // System Idle Process
  res["exe_path"] = w2utf(GetProcessExePath(pid));
  std::wstring cmdLine;
  if (ReadProcessCommandLine(pid, cmdLine)) res["command_line"] = w2utf(cmdLine);
  return res;
}

json EndTask(uint32_t pid) {
  ScopeLog scope("end_task");
  if (pid == 0 || pid == 4) {
    return MakeKillResult(false, "protected system process", {}, {{pid, "system_process"}});
  }
  EnableSeDebugPrivilege();
  HANDLE h = ::OpenProcess(PROCESS_TERMINATE, FALSE, pid);
  if (!h) {
    return MakeKillResult(false, "open failed", {},
                          {{pid, ErrorText(::GetLastError())}});
  }
  BOOL ok = ::TerminateProcess(h, 1);
  ::CloseHandle(h);
  if (ok) {
    return MakeKillResult(true, "ok", {pid}, {});
  }
  return MakeKillResult(false, "terminate failed", {},
                        {{pid, ErrorText(::GetLastError())}});
}

json KillTree(uint32_t pid) {
  ScopeLog scope("kill_tree");
  if (pid == 0 || pid == 4) {
    return MakeKillResult(false, "protected system process", {}, {{pid, "system_process"}});
  }
  EnableSeDebugPrivilege();

  std::vector<ProcInfo> procs;
  QueryAllProcesses(procs);

  // pid -> direct children
  std::unordered_map<uint32_t, std::vector<uint32_t>> children;
  for (const ProcInfo& pi : procs) {
    if (pi.ppid != pi.pid && pi.ppid != 0) children[pi.ppid].push_back(pi.pid);
  }

  // Descendants children-first (post order); root is attempted last.
  std::vector<uint32_t> order;
  std::unordered_map<uint32_t, bool> visited;
  std::function<void(uint32_t)> visit = [&](uint32_t p) {
    if (visited[p]) return;
    visited[p] = true;
    auto it = children.find(p);
    if (it != children.end()) {
      for (uint32_t c : it->second) visit(c);
    }
    order.push_back(p);
  };
  visit(pid);

  std::vector<uint32_t> killed;
  std::vector<std::pair<uint32_t, std::string>> failed;
  for (uint32_t target : order) {
    if (IsProcessGone(target)) {
      killed.push_back(target);
      continue;
    }
    HANDLE h = ::OpenProcess(PROCESS_TERMINATE, FALSE, target);
    if (h) {
      BOOL ok = ::TerminateProcess(h, 1);
      ::CloseHandle(h);
      if (ok) {
        killed.push_back(target);
        continue;
      }
      failed.emplace_back(target, ErrorText(::GetLastError()));
    } else {
      failed.emplace_back(target, ErrorText(::GetLastError()));
    }
  }

  // If the root itself could not be terminated directly (e.g. elevated child
  // chain), fall back to taskkill /PID <pid> /T /F which covers the whole tree.
  bool rootKilled =
      std::find(killed.begin(), killed.end(), pid) != killed.end();
  if (!rootKilled) {
    std::wstring args = L"/PID " + std::to_wstring(pid) + L" /T /F";
    wchar_t sysDir[MAX_PATH];
    if (::GetSystemDirectoryW(sysDir, MAX_PATH) > 0) {
      std::wstring taskkill = std::wstring(sysDir) + L"\\taskkill.exe";
      STARTUPINFOW si = {};
      si.cb = sizeof(si);
      PROCESS_INFORMATION pi2 = {};
      if (::CreateProcessW(taskkill.c_str(), &args[0], nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi2)) {
        ::WaitForSingleObject(pi2.hProcess, 1500);
        ::CloseHandle(pi2.hThread);
        ::CloseHandle(pi2.hProcess);
      }
    }
    if (IsProcessGone(pid)) {
      killed.push_back(pid);
      failed.erase(
          std::remove_if(failed.begin(), failed.end(),
                         [pid](const auto& f) { return f.first == pid; }),
          failed.end());
    }
  }

  std::string detail =
      "killed=" + std::to_string(killed.size()) +
      " failed=" + std::to_string(failed.size());
  return MakeKillResult(failed.empty(), detail.c_str(), killed, failed);
}

json OpenFileLocation(uint32_t pid, const std::string& exePathUtf8) {
  ScopeLog scope("open_file_location");
  std::wstring path;
  if (!exePathUtf8.empty()) {
    path = utf2w(exePathUtf8);
  } else {
    path = GetProcessExePath(pid);
  }
  if (path.empty()) {
    return MakeKillResult(false, "no exe path", {}, {});
  }
  std::wstring args = L"/select,\"" + path + L"\"";
  HINSTANCE r = ::ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(),
                                nullptr, SW_SHOWNORMAL);
  bool ok = reinterpret_cast<intptr_t>(r) > 32;
  json res;
  res["ok"] = ok;
  res["detail"] = ok ? "ok" : "failed";
  return res;
}

// ---------------------------------------------------------------------------
namespace {

void RunInWorkerAndReply(const char* name, const JsCallInfo& callInfo,
                         const std::function<json()>& job) {
  const uint64_t posted_ms = NowMs();
  LOG(INFO) << "[taskmgr] " << name << " posted";
  // Serial lane: the process/network counters below (g_mtx) and the per-exe icon cache
  // (IconDataUrlForExePath) are only safe while task_manager_* jobs never overlap.
  TaskManager::Singleton().PostSerialWorkerTask([callInfo, job, name, posted_ms]() {
    LOG(INFO) << "[taskmgr] " << name
              << " worker start, queued_ms=" << (NowMs() - posted_ms);
    json res;
    try {
      res = job();
    } catch (const std::exception& e) {
      LOG(WARNING) << "[taskmgr] " << name << " job threw: " << e.what();
      JsCallParser::InvokeTauriErrorCallback(
          callInfo, std::string("task_manager error: ") + e.what());
      return;
    } catch (...) {
      LOG(WARNING) << "[taskmgr] " << name << " job threw";
      JsCallParser::InvokeTauriErrorCallback(callInfo, "task_manager error");
      return;
    }
    LOG(INFO) << "[taskmgr] " << name
              << " job done, job_ms=" << (NowMs() - posted_ms);
    TaskManager::Singleton().PostUITask([callInfo, res, name, posted_ms]() {
      LOG(INFO) << "[taskmgr] " << name
                << " ui reply, total_ms=" << (NowMs() - posted_ms);
      JsCallParser::InvokeTauriCallback(callInfo, res);
    });
  });
}

}  // namespace

void RegisterTaskManagerHandlers(TauriBridge& bridge) {
  bridge.RegisterAsyncHandler(
      "task_manager_snapshot", [](const JsCallInfo& ci) {
        RunInWorkerAndReply("snapshot", ci, []() { return taskmgr::BuildSnapshot(); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_process_detail", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        RunInWorkerAndReply("process_detail", ci, [pid]() { return taskmgr::BuildProcessDetail(pid); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_process_icon", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        RunInWorkerAndReply("process_icon", ci, [pid]() { return taskmgr::BuildProcessIcon(pid); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_process_cmdline", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        RunInWorkerAndReply("process_cmdline", ci,
                            [pid]() { return taskmgr::BuildProcessCommandLine(pid); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_end_task", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        RunInWorkerAndReply("end_task", ci, [pid]() { return taskmgr::EndTask(pid); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_kill_tree", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        RunInWorkerAndReply("kill_tree", ci, [pid]() { return taskmgr::KillTree(pid); });
      });

  bridge.RegisterAsyncHandler(
      "task_manager_open_file_location", [](const JsCallInfo& ci) {
        uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
        std::string exePath = ci.paras.value("exePath", std::string());
        RunInWorkerAndReply("open_file_location", ci, [pid, exePath]() {
          return taskmgr::OpenFileLocation(pid, exePath);
        });
      });
}

}  // namespace taskmgr
