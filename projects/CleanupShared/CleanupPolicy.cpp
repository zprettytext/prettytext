#include "CleanupPolicy.h"

#include <cwctype>
#include <utility>

namespace cleanup {

const wchar_t* const kTempUser[]    = { L"%TEMP%" };
const wchar_t* const kTempWindows[] = { L"%WINDIR%\\Temp" };
const wchar_t* const kCrashDumps[]  = { L"%LOCALAPPDATA%\\CrashDumps" };
const wchar_t* const kWer[] = { L"%PROGRAMDATA%\\Microsoft\\Windows\\WER",
                                L"%LOCALAPPDATA%\\Microsoft\\Windows\\WER" };
const wchar_t* const kThumbnails[]  = { L"%LOCALAPPDATA%\\Microsoft\\Windows\\Explorer" };
const wchar_t* const kUpdateCache[] = { L"%WINDIR%\\SoftwareDistribution\\Download" };

const wchar_t* const kEdgeCache[] = {
    L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data\\*\\Cache",
    L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data\\*\\Code Cache",
    L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data\\*\\GPUCache",
};
const wchar_t* const kChromeCache[] = {
    L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\*\\Cache",
    L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\*\\Code Cache",
    L"%LOCALAPPDATA%\\Google\\Chrome\\User Data\\*\\GPUCache",
};
const wchar_t* const kFirefoxCache[] = {
    L"%LOCALAPPDATA%\\Mozilla\\Firefox\\Profiles\\*\\cache2" };

const wchar_t* const kNpmCache[]   = { L"%LOCALAPPDATA%\\npm-cache" };
const wchar_t* const kPnpmCache[]  = { L"%LOCALAPPDATA%\\pnpm\\store",
                                       L"%LOCALAPPDATA%\\pnpm-cache" };
const wchar_t* const kPipCache[]   = { L"%LOCALAPPDATA%\\pip\\Cache" };
const wchar_t* const kNugetCache[] = { L"%USERPROFILE%\\.nuget\\packages" };
const wchar_t* const kDownloads[]  = { L"%USERPROFILE%\\Downloads" };

// Render order of the page follows this table.
constexpr CategoryDef kCategoryTable[] = {
    { "system.temp.user",      Group::system,    Risk::safe,    false, true,  kTempUser,     _countof(kTempUser),     nullptr, false },
    { "system.temp.windows",   Group::system,    Risk::safe,    true,  true,  kTempWindows,  _countof(kTempWindows),  nullptr, false },
    { "system.crash_dumps",    Group::system,    Risk::safe,    false, true,  kCrashDumps,   _countof(kCrashDumps),   nullptr, false },
    { "system.wer",            Group::system,    Risk::caution, false, false, kWer,          _countof(kWer),          nullptr, false },
    { "system.thumbnails",     Group::system,    Risk::caution, false, false, kThumbnails,   _countof(kThumbnails),   L"thumbcache_*.db;iconcache_*.db", false },
    { "system.recycle_bin",    Group::system,    Risk::caution, false, false, nullptr,       0,                       nullptr, true },
    { "system.update_cache",   Group::system,    Risk::danger,  true,  false, kUpdateCache,  _countof(kUpdateCache),  nullptr, false },
    { "browser.edge.cache",    Group::browser,   Risk::safe,    false, true,  kEdgeCache,    _countof(kEdgeCache),    nullptr, false },
    { "browser.chrome.cache",  Group::browser,   Risk::safe,    false, true,  kChromeCache,  _countof(kChromeCache),  nullptr, false },
    { "browser.firefox.cache", Group::browser,   Risk::safe,    false, true,  kFirefoxCache, _countof(kFirefoxCache), nullptr, false },
    { "developer.npm",         Group::developer, Risk::safe,    false, true,  kNpmCache,     _countof(kNpmCache),     nullptr, false },
    { "developer.pnpm",        Group::developer, Risk::safe,    false, true,  kPnpmCache,    _countof(kPnpmCache),    nullptr, false },
    { "developer.pip",         Group::developer, Risk::safe,    false, true,  kPipCache,     _countof(kPipCache),     nullptr, false },
    { "developer.nuget",       Group::developer, Risk::safe,    false, true,  kNugetCache,   _countof(kNugetCache),   nullptr, false },
    { "user.downloads",        Group::user,      Risk::caution, false, false, kDownloads,    _countof(kDownloads),    nullptr, false },
};

const char* GroupName(Group group) {
  switch (group) {
    case Group::system:    return "system";
    case Group::browser:   return "browser";
    case Group::developer: return "developer";
    case Group::user:      return "user";
  }
  return "system";
}

const char* RiskName(Risk risk) {
  switch (risk) {
    case Risk::safe:    return "safe";
    case Risk::caution: return "caution";
    case Risk::danger:  return "danger";
  }
  return "caution";
}

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

bool ExpandEnvironmentVars(const std::wstring& in, std::wstring& out) {
  const DWORD needed = ::ExpandEnvironmentStringsW(in.c_str(), nullptr, 0);
  if (needed == 0) return false;
  std::wstring buffer(needed, L'\0');
  const DWORD written = ::ExpandEnvironmentStringsW(in.c_str(), buffer.data(), needed);
  if (written == 0 || written > needed) return false;
  buffer.resize(written - 1);  // `written` counts the terminating NUL
  out = std::move(buffer);
  return true;
}

std::wstring TrimTrailingSeparators(std::wstring path) {
  while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
    path.pop_back();
  }
  return path;
}

bool IsDirectory(const std::wstring& path) {
  const DWORD attrs = ::GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void AddUnique(std::vector<std::wstring>& paths, std::wstring path) {
  path = TrimTrailingSeparators(std::move(path));
  for (const std::wstring& existing : paths) {
    if (_wcsicmp(existing.c_str(), path.c_str()) == 0) return;
  }
  paths.push_back(std::move(path));
}

// Expands one template into existing directories. A '*' matches exactly one
// directory level, which is how browser profiles are enumerated. Missing roots
// are dropped silently: a category is simply "not available" on this machine.
void ExpandPattern(const std::wstring& pattern, std::vector<std::wstring>& out) {
  const size_t star = pattern.find(L'*');
  if (star == std::wstring::npos) {
    if (IsDirectory(pattern)) AddUnique(out, pattern);
    return;
  }

  const size_t sep = pattern.find_last_of(L"\\/", star);
  if (sep == std::wstring::npos) return;  // '*' without a parent directory

  const std::wstring parent = pattern.substr(0, sep);
  const std::wstring rest   = pattern.substr(star + 1);  // usually starts with '\'

  WIN32_FIND_DATAW found = {};
  const std::wstring query = parent + L"\\*";
  HANDLE handle = ::FindFirstFileW(query.c_str(), &found);
  if (handle == INVALID_HANDLE_VALUE) return;

  do {
    if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
    if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) continue;
    ExpandPattern(parent + L"\\" + found.cFileName + rest, out);
  } while (::FindNextFileW(handle, &found));

  ::FindClose(handle);
}

std::vector<std::wstring> ExpandRoots(const CategoryDef& def) {
  std::vector<std::wstring> roots;
  for (size_t i = 0; i < def.rootCount; ++i) {
    std::wstring pattern;
    if (!ExpandEnvironmentVars(def.roots[i], pattern)) continue;
    ExpandPattern(pattern, roots);
  }
  return roots;
}

// FindFirstFileExW only accepts long paths with the extended-length prefix.
std::wstring ExtendedPath(const std::wstring& path) {
  if (path.rfind(L"\\\\?\\", 0) == 0) return path;
  if (path.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + path.substr(2);
  return L"\\\\?\\" + path;
}

// ---------------------------------------------------------------------------
// Matching and time
// ---------------------------------------------------------------------------

bool WildcardMatchNoCase(const wchar_t* pattern, const wchar_t* name) {
  const wchar_t* p = pattern;
  const wchar_t* n = name;
  const wchar_t* starPattern = nullptr;
  const wchar_t* starName    = nullptr;

  while (*n != 0) {
    if (*p == L'?' || (*p != 0 && std::towlower(*p) == std::towlower(*n))) {
      ++p;
      ++n;
    } else if (*p == L'*') {
      starPattern = ++p;
      starName    = n;
    } else if (starPattern != nullptr) {
      p = starPattern;
      n = ++starName;
    } else {
      return false;
    }
  }
  while (*p == L'*') ++p;
  return *p == 0;
}

std::vector<std::wstring> ParseFilters(const wchar_t* filter) {
  std::vector<std::wstring> patterns;
  if (filter == nullptr || *filter == 0) return patterns;

  const wchar_t* start = filter;
  for (;;) {
    const wchar_t* end = wcschr(start, L';');
    const size_t   len = end ? static_cast<size_t>(end - start) : wcslen(start);
    if (len > 0) patterns.emplace_back(start, len);
    if (end == nullptr) break;
    start = end + 1;
  }
  return patterns;
}

bool MatchesFilters(const std::vector<std::wstring>& patterns, const wchar_t* name) {
  if (patterns.empty()) return true;
  for (const std::wstring& pattern : patterns) {
    if (WildcardMatchNoCase(pattern.c_str(), name)) return true;
  }
  return false;
}

// Monotonic milliseconds since boot, used for budgets and elapsed time.
uint64_t QpcMs() {
  static const uint64_t frequency = [] {
    LARGE_INTEGER value = {};
    ::QueryPerformanceFrequency(&value);
    return static_cast<uint64_t>(value.QuadPart > 0 ? value.QuadPart : 1);
  }();
  LARGE_INTEGER counter = {};
  ::QueryPerformanceCounter(&counter);
  return static_cast<uint64_t>(counter.QuadPart) * 1000ULL / frequency;
}

// UTC epoch milliseconds, matching the timestamps the page sees elsewhere.
uint64_t NowUnixMs() {
  FILETIME now = {};
  ::GetSystemTimeAsFileTime(&now);
  ULARGE_INTEGER value = {};
  value.LowPart  = now.dwLowDateTime;
  value.HighPart = now.dwHighDateTime;
  if (value.QuadPart < 116444736000000000ULL) return 0;
  return value.QuadPart / 10000ULL - 11644473600000ULL;
}

uint64_t FileTimeUnixMs(const FILETIME& time) {
  ULARGE_INTEGER value = {};
  value.LowPart  = time.dwLowDateTime;
  value.HighPart = time.dwHighDateTime;
  if (value.QuadPart < 116444736000000000ULL) return 0;
  return value.QuadPart / 10000ULL - 11644473600000ULL;
}

// A min age of zero keeps everything; directories are never age-filtered.
bool IsOldEnough(const FILETIME& lastWrite, uint64_t minAgeMs, uint64_t nowMs) {
  if (minAgeMs == 0) return true;
  const uint64_t modified = FileTimeUnixMs(lastWrite);
  return modified != 0 && modified + minAgeMs <= nowMs;
}

uint64_t FileSize(const WIN32_FIND_DATAW& found) {
  return (static_cast<uint64_t>(found.nFileSizeHigh) << 32) | found.nFileSizeLow;
}

const CategoryDef* Categories(size_t* count) {
  if (count != nullptr) *count = _countof(kCategoryTable);
  return kCategoryTable;
}

const char* ReasonName(FailureReason reason) {
  switch (reason) {
    case FailureReason::access_denied:       return "access_denied";
    case FailureReason::in_use:              return "in_use";
    case FailureReason::read_only:           return "read_only";
    case FailureReason::path_too_long:       return "path_too_long";
    case FailureReason::io_error:            return "io_error";
    case FailureReason::recent:              return "recent";
    case FailureReason::policy_skip:         return "policy_skip";
    case FailureReason::recycle_unsupported: return "recycle_unsupported";
  }
  return "io_error";
}

bool ReasonRetryable(FailureReason reason) {
  return reason == FailureReason::in_use || reason == FailureReason::io_error ||
         reason == FailureReason::recent;
}

FailureReason ReasonFromWin32(DWORD error, DWORD attributes) {
  if (error == ERROR_ACCESS_DENIED) {
    return (attributes & FILE_ATTRIBUTE_READONLY) != 0 ? FailureReason::read_only
                                                       : FailureReason::access_denied;
  }
  if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) {
    return FailureReason::in_use;
  }
  if (error == ERROR_FILENAME_EXCED_RANGE) return FailureReason::path_too_long;
  return FailureReason::io_error;
}

std::wstring ToLowerW(std::wstring text) {
  for (wchar_t& ch : text) ch = static_cast<wchar_t>(std::towlower(ch));
  return text;
}

std::wstring StripExtendedPrefix(const std::wstring& path) {
  if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) return L"\\\\" + path.substr(8);
  if (path.rfind(L"\\\\?\\", 0) == 0) return path.substr(4);
  return path;
}

bool SameOrUnder(const std::wstring& lowerPath, const std::wstring& lowerRoot) {
  if (lowerRoot.empty() || lowerPath.size() < lowerRoot.size()) return false;
  if (lowerPath.compare(0, lowerRoot.size(), lowerRoot) != 0) return false;
  if (lowerPath.size() == lowerRoot.size()) return true;
  if (lowerRoot.back() == L'\\') return true;
  return lowerPath[lowerRoot.size()] == L'\\';
}

std::wstring EnvOrEmpty(const wchar_t* name) {
  wchar_t buffer[1024] = {0};
  const DWORD length = ::GetEnvironmentVariableW(name, buffer, _countof(buffer));
  return (length > 0 && length < _countof(buffer)) ? std::wstring(buffer, length) : std::wstring();
}

struct ProtectedRoots {
  std::wstring windows;
  std::wstring windowsTemp;
  std::wstring windowsUpdate;
  std::wstring programFiles;
  std::wstring programFilesX86;
  std::wstring appDir;
  std::vector<std::wstring> exact;  // volume roots, profile root, ProgramData, Windows
};

const ProtectedRoots& GetProtectedRoots() {
  static const ProtectedRoots roots = [] {
    ProtectedRoots r;
    const std::wstring windir = EnvOrEmpty(L"WINDIR");
    r.windows        = ToLowerW(windir);
    r.windowsTemp    = ToLowerW(TrimTrailingSeparators(windir + L"\\Temp"));
    r.windowsUpdate  = ToLowerW(TrimTrailingSeparators(windir + L"\\SoftwareDistribution\\Download"));
    r.programFiles   = ToLowerW(EnvOrEmpty(L"ProgramFiles"));
    r.programFilesX86 = ToLowerW(EnvOrEmpty(L"ProgramFiles(x86)"));

    wchar_t exePath[MAX_PATH] = {0};
    if (::GetModuleFileNameW(nullptr, exePath, _countof(exePath)) > 0) {
      std::wstring dir(exePath);
      const size_t sep = dir.find_last_of(L"\\/");
      if (sep != std::wstring::npos) dir.resize(sep);
      r.appDir = ToLowerW(dir);
    }

    const DWORD drives = ::GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
      if ((drives & (1u << i)) == 0) continue;
      std::wstring root;
      root.push_back(static_cast<wchar_t>(L'A' + i));
      root += L":\\";
      r.exact.push_back(ToLowerW(root));
    }

    const std::wstring profile = ToLowerW(EnvOrEmpty(L"USERPROFILE"));
    if (!profile.empty()) r.exact.push_back(profile);
    const std::wstring programData = ToLowerW(EnvOrEmpty(L"ProgramData"));
    if (!programData.empty()) r.exact.push_back(programData);
    if (!r.windows.empty()) r.exact.push_back(r.windows);
    return r;
  }();
  return roots;
}

// Defense in depth on top of the per-category allowlist. A path that names a
// protected root, or lives inside Windows/Program Files/the app directory
// without being one of the explicitly authorized sub-roots, is never deleted.
bool IsProtectedPath(const std::wstring& rawPath) {
  const std::wstring p = ToLowerW(StripExtendedPrefix(rawPath));
  const ProtectedRoots& roots = GetProtectedRoots();

  for (const std::wstring& exact : roots.exact) {
    if (p == exact) return true;
  }
  if (!roots.windows.empty() && SameOrUnder(p, roots.windows)) {
    const bool tempChild = SameOrUnder(p, roots.windowsTemp) && p != roots.windowsTemp;
    const bool updateChild = SameOrUnder(p, roots.windowsUpdate) && p != roots.windowsUpdate;
    if (!tempChild && !updateChild) return true;
  }
  if (SameOrUnder(p, roots.programFiles) || SameOrUnder(p, roots.programFilesX86)) return true;
  if (!roots.appDir.empty() && SameOrUnder(p, roots.appDir)) return true;
  if (p.find(L"\\system volume information\\") != std::wstring::npos ||
      p.find(L"\\$recycle.bin\\") != std::wstring::npos) {
    return true;
  }
  return false;
}

bool IsRecentFile(uint64_t mtimeMs, uint64_t protectMs, uint64_t nowMs) {
  return protectMs > 0 && mtimeMs != 0 && mtimeMs + protectMs > nowMs;
}

bool EnumerateCategoryFiles(const CategoryDef& def,
                            const std::vector<std::wstring>& roots,
                            uint64_t minAgeMs,
                            const std::function<bool()>& is_cancelled,
                            const std::function<bool(const FileEntry&)>& visit) {
  const std::vector<std::wstring> filters = ParseFilters(def.filter);
  const uint64_t nowMs = NowUnixMs();
  std::vector<std::wstring> pending(roots.begin(), roots.end());
  while (!pending.empty()) {
    if (is_cancelled && is_cancelled()) return false;

    const std::wstring dir = std::move(pending.back());
    pending.pop_back();

    const std::wstring query = ExtendedPath(dir) + L"\\*";
    WIN32_FIND_DATAW found = {};
    HANDLE handle = ::FindFirstFileExW(query.c_str(), FindExInfoBasic, &found,
                                       FindExSearchNameMatch, nullptr,
                                       FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) continue;

    do {
      if (found.cFileName[0] == L'.' &&
          (found.cFileName[1] == 0 ||
           (found.cFileName[1] == L'.' && found.cFileName[2] == 0))) {
        continue;
      }
      if ((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;

      const std::wstring child = dir + L"\\" + found.cFileName;
      if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        pending.push_back(child);
        continue;
      }
      if (!MatchesFilters(filters, found.cFileName)) continue;
      if (!IsOldEnough(found.ftLastWriteTime, minAgeMs, nowMs)) continue;

      FileEntry entry;
      entry.path       = child;
      entry.size       = FileSize(found);
      entry.mtimeMs    = FileTimeUnixMs(found.ftLastWriteTime);
      entry.attributes = found.dwFileAttributes;
      if (visit && !visit(entry)) {
        ::FindClose(handle);
        return false;
      }
      if (is_cancelled && is_cancelled()) {
        ::FindClose(handle);
        return false;
      }
    } while (::FindNextFileW(handle, &found));

    ::FindClose(handle);
  }
  return true;
}

}  // namespace cleanup
