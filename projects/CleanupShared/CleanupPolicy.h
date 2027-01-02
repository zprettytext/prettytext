#pragma once
// Shared classification and path policy for the disk cleanup feature.
//
// Compiled into both PrettyUtils (MSBuild) and prettytext_srv (CMake) so the
// GUI and the elevated service apply exactly the same category table, filters
// and protection rules. Keep this module free of project dependencies: only
// the Windows headers and the C++ standard library.

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cleanup {

enum class Group { system, browser, developer, user };
enum class Risk { safe, caution, danger };

// A cleanup category. `roots` are environment-variable templates; a single '*'
// inside one expands to one directory level (browser profiles). `filter` is a
// semicolon-separated wildcard list applied to file names when the category is
// scanned (empty = everything). `virtualItem` marks entries without a
// filesystem root (the recycle bin).
struct CategoryDef {
  const char* id;
  Group group;
  Risk risk;
  bool requiresAdmin;
  bool defaultSelected;
  const wchar_t* const* roots;
  size_t rootCount;
  const wchar_t* filter;
  bool virtualItem;
};

// Static catalog in page render order.
const CategoryDef* Categories(size_t* count);

const char* GroupName(Group group);
const char* RiskName(Risk risk);

// --- Paths -----------------------------------------------------------------

// Expands one category's roots into the directories that exist on this machine.
std::vector<std::wstring> ExpandRoots(const CategoryDef& def);

// FindFirstFileExW only accepts long paths with the extended-length prefix.
std::wstring ExtendedPath(const std::wstring& path);
std::wstring StripExtendedPrefix(const std::wstring& path);

// Defense in depth on top of the per-category allowlist: protected roots and
// everything outside the explicitly authorized Windows sub-roots are refused.
bool IsProtectedPath(const std::wstring& rawPath);

// --- Matching and time -----------------------------------------------------

std::vector<std::wstring> ParseFilters(const wchar_t* filter);
bool MatchesFilters(const std::vector<std::wstring>& patterns, const wchar_t* name);

// Monotonic milliseconds since boot (budgets, elapsed time).
uint64_t QpcMs();
// UTC epoch milliseconds.
uint64_t NowUnixMs();
uint64_t FileTimeUnixMs(const FILETIME& time);
// A min age of zero keeps everything; directories are never age-filtered.
bool IsOldEnough(const FILETIME& lastWrite, uint64_t minAgeMs, uint64_t nowMs);
// Files modified within `protectMs` of now are skipped at delete time.
bool IsRecentFile(uint64_t mtimeMs, uint64_t protectMs, uint64_t nowMs);
uint64_t FileSize(const WIN32_FIND_DATAW& found);

// --- Failures --------------------------------------------------------------

enum class FailureReason {
  access_denied,
  in_use,
  read_only,
  path_too_long,
  io_error,
  recent,
  policy_skip,
  recycle_unsupported,
};

const char* ReasonName(FailureReason reason);
bool ReasonRetryable(FailureReason reason);
FailureReason ReasonFromWin32(DWORD error, DWORD attributes);

// --- Enumeration -----------------------------------------------------------

struct FileEntry {
  std::wstring path;
  uint64_t     size;
  uint64_t     mtimeMs;
  DWORD        attributes;
};

// Walks the files of one category (filters, age, reparse points skipped).
// `visit` returns false to stop; `is_cancelled` is polled between entries.
// Returns false when stopped by cancellation or by `visit`.
bool EnumerateCategoryFiles(const CategoryDef& def,
                            const std::vector<std::wstring>& roots,
                            uint64_t minAgeMs,
                            const std::function<bool()>& is_cancelled,
                            const std::function<bool(const FileEntry&)>& visit);

}  // namespace cleanup
