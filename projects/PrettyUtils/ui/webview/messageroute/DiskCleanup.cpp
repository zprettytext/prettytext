#include "stdafx.h"
#include "DiskCleanup.h"

#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/filelocksmith/filelocksmith.hpp"
#include "PrettyUtils/ui/webview/UnifyWebView.h"
#include "TauriEventBridge.h"
#include "CleanupPolicy.h"
#include "PrettyUtils/base/io/CleanupSrvClient.h"
#include "PrettyUtils/base/io/UsnIndexReader.h"

#include <shellapi.h>  // SHQUERYRBINFO / SHQueryRecycleBinW
#pragma comment(lib, "ole32.lib")   // IFileOperation / CoInitializeEx
#pragma comment(lib, "shell32.lib") // SHCreateItemFromParsingName
#include <shobjidl_core.h>
#include <algorithm>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <atomic>
#include <cstdint>
#include <cwctype>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace diskcleanup {
namespace {

// Default age filter for user files (downloads): only offer files older than
// this. Cache and temp categories scan everything.
constexpr int kUserFileAgeHoursDefault = 720;  // 30 days

// Per-category soft budget for one scan. A category that runs over it is
// reported as incomplete instead of delaying the whole scan.
constexpr int kCategoryBudgetMsDefault = 12000;

// Progress throttling: at most one event per interval, or per entry count.
constexpr uint64_t kProgressIntervalMs = 200;
constexpr uint64_t kProgressEntryDelta = 4096;

using cleanup::Categories;
using cleanup::CategoryDef;
using cleanup::EnumerateCategoryFiles;
using cleanup::ExpandRoots;
using cleanup::ExtendedPath;
using cleanup::FailureReason;
using cleanup::FileEntry;
using cleanup::FileSize;
using cleanup::FileTimeUnixMs;
using cleanup::Group;
using cleanup::GroupName;
using cleanup::IsOldEnough;
using cleanup::IsProtectedPath;
using cleanup::IsRecentFile;
using cleanup::MatchesFilters;
using cleanup::NowUnixMs;
using cleanup::ParseFilters;
using cleanup::QpcMs;
using cleanup::ReasonFromWin32;
using cleanup::ReasonName;
using cleanup::ReasonRetryable;
using cleanup::Risk;
using cleanup::RiskName;
using cleanup::StripExtendedPrefix;

// Static catalog as a vector so range-for reads naturally.
const std::vector<CategoryDef>& CategoryList() {
  static const std::vector<CategoryDef> list = [] {
    size_t count = 0;
    const CategoryDef* data = Categories(&count);
    return std::vector<CategoryDef>(data, data + count);
  }();
  return list;
}

// ---------------------------------------------------------------------------
// Jobs
// ---------------------------------------------------------------------------

struct CleanupJob {
  std::string    jobId;
  std::wstring   ownerGuid;
  IWebViewInst*  inst = nullptr;
  bool           execute = false;  // execute jobs also run one at a time globally
  std::atomic_bool cancel{ false };
};

std::mutex                                         g_jobMutex;
std::map<std::string, std::shared_ptr<CleanupJob>> g_jobs;         // jobId -> job
std::map<std::wstring, std::string>                g_jobsByOwner;  // webview guid -> jobId
bool                                               g_executeActive = false;

// Retryable failure paths of recent local jobs, keyed by the job id that
// produced them (cleanup_retry_failed). Bounded: 5000 paths, 10 minutes, last 8
// jobs.
struct RetryRecord {
  std::string  categoryId;
  std::string  mode;
  std::wstring path;
};

struct RetrySet {
  uint64_t                 createdQpc = 0;
  std::vector<RetryRecord> records;
};

std::mutex                      g_retryMutex;
std::map<std::string, RetrySet> g_retrySets;
constexpr uint64_t              kRetryTtlMs = 10ULL * 60 * 1000;
constexpr size_t                kRetryMaxRecords = 5000;
constexpr size_t                kRetryMaxSets = 8;

void PurgeExpiredRetrySetsLocked(uint64_t now) {
  for (auto it = g_retrySets.begin(); it != g_retrySets.end();) {
    if (now - it->second.createdQpc > kRetryTtlMs) it = g_retrySets.erase(it);
    else ++it;
  }
}

void SaveRetrySet(const std::string& jobId, std::vector<RetryRecord> records) {
  if (jobId.empty() || records.empty()) return;
  if (records.size() > kRetryMaxRecords) records.resize(kRetryMaxRecords);
  std::lock_guard<std::mutex> lock(g_retryMutex);
  const uint64_t now = QpcMs();
  PurgeExpiredRetrySetsLocked(now);
  while (g_retrySets.size() >= kRetryMaxSets) g_retrySets.erase(g_retrySets.begin());
  RetrySet set;
  set.createdQpc = now;
  set.records    = std::move(records);
  g_retrySets[jobId] = std::move(set);
}

bool TakeRetrySet(const std::string& jobId, std::vector<RetryRecord>& out) {
  std::lock_guard<std::mutex> lock(g_retryMutex);
  PurgeExpiredRetrySetsLocked(QpcMs());
  const auto it = g_retrySets.find(jobId);
  if (it == g_retrySets.end()) return false;
  out = std::move(it->second.records);
  g_retrySets.erase(it);
  return !out.empty();
}

// One job per webview at a time (scan and execute share the slot). Execute
// jobs are additionally serialized process-wide so two windows never delete
// under the same directory tree at once. Returns false with `error` set when
// the request cannot start; the caller replies and never posts the worker task.
bool BeginJob(const JsCallInfo& callInfo, const std::string& jobId,
              std::shared_ptr<CleanupJob>& job, std::string& error, bool execute = false) {
  if (jobId.empty()) {
    error = "invalid_scan_id";
    return false;
  }

  std::lock_guard<std::mutex> lock(g_jobMutex);
  if (g_jobs.find(jobId) != g_jobs.end()) {
    error = "busy";
    return false;
  }
  if (execute && g_executeActive) {
    error = "busy";
    return false;
  }

  const std::wstring guid = callInfo.inst != nullptr ? callInfo.inst->GetGuid() : std::wstring();
  if (!guid.empty()) {
    const auto it = g_jobsByOwner.find(guid);
    if (it != g_jobsByOwner.end() && g_jobs.find(it->second) != g_jobs.end()) {
      error = "busy";
      return false;
    }
  }

  job            = std::make_shared<CleanupJob>();
  job->jobId     = jobId;
  job->ownerGuid = guid;
  job->inst      = callInfo.inst;
  job->execute   = execute;
  g_jobs[jobId]  = job;
  if (!guid.empty()) g_jobsByOwner[guid] = jobId;
  if (execute) g_executeActive = true;
  return true;
}

void EndJob(const std::shared_ptr<CleanupJob>& job) {
  std::lock_guard<std::mutex> lock(g_jobMutex);
  g_jobs.erase(job->jobId);
  const auto it = g_jobsByOwner.find(job->ownerGuid);
  if (it != g_jobsByOwner.end() && it->second == job->jobId) g_jobsByOwner.erase(it);
  if (job->execute) g_executeActive = false;
}

// ---------------------------------------------------------------------------
// Scan
// ---------------------------------------------------------------------------

struct ScanOptions {
  uint64_t minAgeMs = 0;
  uint64_t budgetMs = kCategoryBudgetMsDefault;
  bool     elevated = false;
};

struct ScanCounters {
  uint64_t bytes    = 0;
  uint64_t files    = 0;
  uint64_t dirs     = 0;
  uint64_t skipped  = 0;  // reparse points, unreadable entries, long paths
  uint64_t denied   = 0;  // access-denied entries (subset of skipped)
  bool     complete = true;
};

struct ProgressState {
  IWebViewInst* inst       = nullptr;
  std::string   scanId;
  std::string   categoryId;
  uint64_t      startedQpc = 0;
  uint64_t      lastEmitMs = 0;
  uint64_t      lastEmitFiles = 0;
  uint64_t      files = 0;
  uint64_t      bytes = 0;
  std::wstring  currentPath;
};

void EmitProgress(ProgressState& progress) {
  const uint64_t now = QpcMs();
  if (now - progress.lastEmitMs < kProgressIntervalMs &&
      progress.files - progress.lastEmitFiles < kProgressEntryDelta) {
    return;
  }
  progress.lastEmitMs    = now;
  progress.lastEmitFiles = progress.files;

  json payload = json::object();
  payload["scanId"]      = progress.scanId;
  payload["categoryId"]  = progress.categoryId;
  payload["phase"]       = "enumerate";
  payload["files"]       = progress.files;
  payload["bytes"]       = progress.bytes;
  payload["currentPath"] = w2utf(progress.currentPath);
  payload["elapsedMs"]   = now > progress.startedQpc ? now - progress.startedQpc : 0;
  // EmitTo hops to the UI thread itself, so calling it from the worker is safe.
  TauriEventBridge::EmitTo(progress.inst, "cleanupScanProgress", payload);
}

// The recycle bin has no path to walk; ask the shell for its size instead.
void MeasureRecycleBin(ScanCounters& counters) {
  const DWORD drives = ::GetLogicalDrives();
  for (int drive = 0; drive < 26; ++drive) {
    if ((drives & (1u << drive)) == 0) continue;

    std::wstring root;
    root.push_back(static_cast<wchar_t>(L'A' + drive));
    root += L":\\";

    SHQUERYRBINFO info = {};
    info.cbSize = sizeof(info);
    if (SUCCEEDED(::SHQueryRecycleBinW(root.c_str(), &info))) {
      counters.bytes += static_cast<uint64_t>(info.i64Size);
      counters.files += static_cast<uint64_t>(info.i64NumItems);
    }
  }
}

void WalkCategory(const CategoryDef& def,
                  const std::vector<std::wstring>& roots,
                  const ScanOptions& options,
                  const std::shared_ptr<CleanupJob>& job,
                  ScanCounters& counters,
                  ProgressState& progress) {
  if (def.virtualItem) {
    MeasureRecycleBin(counters);
    return;
  }

  const std::vector<std::wstring> filters = ParseFilters(def.filter);
  const uint64_t nowMs    = NowUnixMs();
  const uint64_t deadline = QpcMs() + options.budgetMs;

  std::vector<std::wstring> pending(roots.begin(), roots.end());
  while (!pending.empty()) {
    if (job->cancel.load()) {
      counters.complete = false;
      return;
    }
    if (QpcMs() > deadline) {
      counters.complete = false;
      return;
    }

    const std::wstring dir = std::move(pending.back());
    pending.pop_back();

    const std::wstring query = ExtendedPath(dir) + L"\\*";
    WIN32_FIND_DATAW found = {};
    HANDLE handle = ::FindFirstFileExW(query.c_str(), FindExInfoBasic, &found,
                                       FindExSearchNameMatch, nullptr,
                                       FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
      const DWORD err = ::GetLastError();
      if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
        ++counters.skipped;
        if (err == ERROR_ACCESS_DENIED) ++counters.denied;
        counters.complete = false;
      }
      continue;
    }

    do {
      if (found.cFileName[0] == L'.' &&
          (found.cFileName[1] == 0 ||
           (found.cFileName[1] == L'.' && found.cFileName[2] == 0))) {
        continue;
      }

      // Never follow junctions or symlinks: they loop back into the tree we are
      // walking or point at a different volume entirely.
      if ((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        ++counters.skipped;
        continue;
      }

      const std::wstring child = dir + L"\\" + found.cFileName;
      if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        ++counters.dirs;
        pending.push_back(child);
        continue;
      }

      if (!MatchesFilters(filters, found.cFileName)) continue;
      if (!IsOldEnough(found.ftLastWriteTime, options.minAgeMs, nowMs)) continue;

      counters.bytes += FileSize(found);
      ++counters.files;

      progress.files       = counters.files;
      progress.bytes       = counters.bytes;
      progress.currentPath = child;
      EmitProgress(progress);
    } while (::FindNextFileW(handle, &found));

    if (::GetLastError() != ERROR_NO_MORE_FILES) {
      ++counters.skipped;
      counters.complete = false;
    }
    ::FindClose(handle);
  }
}

json CategoryResultJson(const CategoryDef& def, const char* state,
                        const ScanCounters& counters, bool elevated) {
  json item = json::object();
  item["id"]         = def.id;
  item["state"]      = state;
  item["bytes"]      = counters.bytes;
  item["files"]      = counters.files;
  item["dirs"]       = counters.dirs;
  item["skipped"]    = counters.skipped;
  item["complete"]   = counters.complete;
  item["needsAdmin"] = counters.denied > 0 && !elevated;
  return item;
}

void EmitCategoryDone(const std::shared_ptr<CleanupJob>& job, const json& category) {
  json payload = json::object();
  payload["scanId"]   = job->jobId;
  payload["category"] = category;
  TauriEventBridge::EmitTo(job->inst, "cleanupCategoryDone", payload);
}

json ErrorResult(const std::string& scanId, const std::string& error) {
  json res = json::object();
  res["ok"]         = false;
  res["scanId"]     = scanId;
  res["canceled"]   = false;
  res["elevated"]   = filelocksmith::is_process_elevated();
  res["startedAt"]  = 0;
  res["elapsedMs"]  = 0;
  res["totalBytes"] = 0;
  res["totalFiles"] = 0;
  res["categories"] = json::array();
  res["error"]      = error;
  return res;
}

// ---------------------------------------------------------------------------
// Execute: permanent delete engine
// ---------------------------------------------------------------------------

struct ExecuteOptions {
  uint64_t minAgeMs        = 0;
  uint64_t protectRecentMs = 15ULL * 60 * 1000;
  bool     elevated        = false;
};

struct ExecuteCounters {
  uint64_t measuredBytes = 0;
  uint64_t measuredFiles = 0;
  uint64_t deletedBytes  = 0;
  uint64_t deletedFiles  = 0;
  uint64_t failedFiles   = 0;
  uint64_t failedBytes   = 0;
  uint64_t accessDenied  = 0;
  uint64_t inUse         = 0;
  uint64_t pathTooLong   = 0;
  uint64_t recent        = 0;
  uint64_t policySkipped = 0;
  uint64_t other         = 0;
};

struct ExecuteProgress {
  IWebViewInst* inst         = nullptr;
  std::string   jobId;
  std::string   categoryId;
  uint64_t      startedQpc   = 0;
  uint64_t      lastEmitMs   = 0;
  uint64_t      lastEmitFiles = 0;
  uint64_t      filesDone    = 0;
  uint64_t      filesTotal   = 0;
  uint64_t      bytesDone    = 0;
  uint64_t      bytesTotal   = 0;
  std::wstring  currentPath;
  const char*   phase        = "measure";
};

void EmitExecuteProgress(ExecuteProgress& progress, bool force) {
  const uint64_t now = QpcMs();
  if (!force && now - progress.lastEmitMs < kProgressIntervalMs &&
      progress.filesDone - progress.lastEmitFiles < kProgressEntryDelta) {
    return;
  }
  progress.lastEmitMs    = now;
  progress.lastEmitFiles = progress.filesDone;

  json payload = json::object();
  payload["jobId"]       = progress.jobId;
  payload["categoryId"]  = progress.categoryId;
  payload["phase"]       = progress.phase;
  payload["filesDone"]   = progress.filesDone;
  payload["filesTotal"]  = progress.filesTotal;
  payload["bytesDone"]   = progress.bytesDone;
  payload["bytesTotal"]  = progress.bytesTotal;
  payload["currentPath"] = w2utf(progress.currentPath);
  payload["elapsedMs"]   = now > progress.startedQpc ? now - progress.startedQpc : 0;
  TauriEventBridge::EmitTo(progress.inst, "cleanupExecuteProgress", payload);
}

struct FailureSink {
  struct RetryCandidate {
    std::string  categoryId;
    std::string  mode;
    std::wstring path;
  };

  std::vector<json> items;
  bool truncated = false;
  std::string currentCategoryId;
  std::string currentMode;
  std::vector<RetryCandidate> retries;

  void Add(const std::wstring& path, FailureReason reason) {
    if (ReasonRetryable(reason) && !path.empty() && retries.size() < kRetryMaxRecords) {
      RetryCandidate candidate;
      candidate.categoryId = currentCategoryId;
      candidate.mode       = currentMode;
      candidate.path       = path;
      retries.push_back(std::move(candidate));
    }
    if (items.size() >= 200) {
      truncated = true;
      return;
    }
    json failure = json::object();
    failure["path"]      = w2utf(path);
    failure["reason"]    = ReasonName(reason);
    failure["retryable"] = ReasonRetryable(reason);
    items.push_back(std::move(failure));
  }
};

// Two passes: measure what this run would delete (so progress has totals),
// then delete. Only files are removed; directories, including emptied ones,
// stay in place.
void ExecuteCategoryPermanent(const CategoryDef& def, const std::vector<std::wstring>& roots,
                              const ExecuteOptions& options, const std::shared_ptr<CleanupJob>& job,
                              ExecuteCounters& counters, FailureSink& failures,
                              ExecuteProgress& progress, bool& canceled) {
  const uint64_t nowMs = NowUnixMs();
  const auto cancelled = [&job] { return job->cancel.load(); };

  progress.phase = "measure";
  const bool measured = EnumerateCategoryFiles(
      def, roots, options.minAgeMs, cancelled,
      [&](const FileEntry& entry) {
        if (IsProtectedPath(entry.path)) {
          ++counters.policySkipped;
          return true;
        }
        if (IsRecentFile(entry.mtimeMs, options.protectRecentMs, nowMs)) {
          ++counters.recent;
          return true;
        }
        ++counters.measuredFiles;
        counters.measuredBytes += entry.size;
        progress.filesDone   = counters.measuredFiles;
        progress.bytesDone   = counters.measuredBytes;
        progress.currentPath = entry.path;
        EmitExecuteProgress(progress, false);
        return true;
      });
  if (!measured) {
    canceled = true;
    return;
  }

  progress.filesTotal = counters.measuredFiles;
  progress.bytesTotal = counters.measuredBytes;
  progress.filesDone  = 0;
  progress.bytesDone  = 0;
  progress.phase      = "delete";
  EmitExecuteProgress(progress, true);

  auto recordFailure = [&](const std::wstring& path, uint64_t size, FailureReason reason) {
    ++counters.failedFiles;
    counters.failedBytes += size;
    switch (reason) {
      case FailureReason::access_denied: ++counters.accessDenied; break;
      case FailureReason::in_use:        ++counters.inUse; break;
      case FailureReason::path_too_long: ++counters.pathTooLong; break;
      default:                           ++counters.other; break;
    }
    failures.Add(path, reason);
  };

  const bool deleted = EnumerateCategoryFiles(
      def, roots, options.minAgeMs, cancelled,
      [&](const FileEntry& entry) {
        if (IsProtectedPath(entry.path)) return true;
        if (IsRecentFile(entry.mtimeMs, options.protectRecentMs, nowMs)) return true;

        ++progress.filesDone;
        if ((entry.attributes & FILE_ATTRIBUTE_READONLY) != 0) {
          // Read-only files are reported, not forced: clearing the attribute
          // would touch a file the owner marked as protected on purpose.
          recordFailure(entry.path, entry.size, FailureReason::read_only);
        } else if (!::DeleteFileW(ExtendedPath(entry.path).c_str())) {
          const DWORD err = ::GetLastError();
          if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            recordFailure(entry.path, entry.size, ReasonFromWin32(err, entry.attributes));
          }
        } else {
          ++counters.deletedFiles;
          counters.deletedBytes += entry.size;
          progress.currentPath = entry.path;
        }
        progress.bytesDone += entry.size;
        EmitExecuteProgress(progress, false);
        return true;
      });
  if (!deleted) canceled = true;
}

// ---------------------------------------------------------------------------
// Recycle engine: IFileOperation on a dedicated STA thread
// ---------------------------------------------------------------------------

std::wstring MapKeyOf(const std::wstring& path) {
  std::wstring key = StripExtendedPrefix(path);
  for (wchar_t& ch : key) ch = static_cast<wchar_t>(std::towlower(ch));
  return key;
}

std::wstring ShellItemPath(IShellItem* item) {
  if (item == nullptr) return {};
  PWSTR name = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &name)) || name == nullptr) {
    return {};
  }
  std::wstring path(name);
  ::CoTaskMemFree(name);
  return path;
}

void PumpThreadMessages() {
  MSG msg = {};
  while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    ::TranslateMessage(&msg);
    ::DispatchMessageW(&msg);
  }
}

bool RootsOnFixedDrives(const std::vector<std::wstring>& roots) {
  for (const std::wstring& root : roots) {
    wchar_t volume[MAX_PATH] = {0};
    if (!::GetVolumePathNameW(root.c_str(), volume, _countof(volume))) return false;
    if (::GetDriveTypeW(volume) != DRIVE_FIXED) return false;
  }
  return true;
}

struct RecycleBatch {
  std::vector<std::wstring> paths;
  std::vector<uint64_t>     sizes;
  std::unordered_map<std::wstring, size_t> index;
  std::vector<HRESULT>      results;
  std::vector<char>         done;
};

// Progress sink for one batch. Called synchronously on the STA thread that runs
// PerformOperations, so the batch needs no locking; only the cancel flag is
// shared with the page.
class RecycleSink : public IFileOperationProgressSink {
public:
  RecycleSink(RecycleBatch& batch, const std::atomic<bool>& cancel)
      : batch_(batch), cancel_(cancel) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (ppv == nullptr) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IFileOperationProgressSink) {
      *ppv = static_cast<IFileOperationProgressSink*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)::InterlockedIncrement(&refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const LONG left = ::InterlockedDecrement(&refs_);
    if (left == 0) delete this;
    return (ULONG)left;
  }

  HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem*) override {
    return cancel_.load() ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;
  }
  HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem* item, HRESULT hrDelete,
                                           IShellItem*) override {
    const auto it = batch_.index.find(MapKeyOf(ShellItemPath(item)));
    if (it != batch_.index.end() && !batch_.done[it->second]) {
      batch_.results[it->second] = hrDelete;
      batch_.done[it->second]    = 1;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT,
                                        IShellItem*) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

private:
  LONG refs_ = 1;
  RecycleBatch& batch_;
  const std::atomic<bool>& cancel_;
};

void ExecuteCategoryRecycle(const CategoryDef& def, const std::vector<std::wstring>& roots,
                            const ExecuteOptions& options, const std::shared_ptr<CleanupJob>& job,
                            ExecuteCounters& counters, FailureSink& failures,
                            ExecuteProgress& progress, bool& canceled, bool& unsupported) {
  unsupported = false;
  // FOF_ALLOWUNDO silently falls back to a permanent delete on volumes without
  // a Recycle Bin; refuse those instead of surprising the user.
  if (!RootsOnFixedDrives(roots)) {
    unsupported = true;
    return;
  }

  const uint64_t nowMs = NowUnixMs();
  const auto isCancelled = [&job] { return job->cancel.load(); };

  progress.phase = "measure";
  const bool measured = EnumerateCategoryFiles(def, roots, options.minAgeMs, isCancelled,
      [&](const FileEntry& entry) {
        if (IsProtectedPath(entry.path)) {
          ++counters.policySkipped;
          return true;
        }
        if (IsRecentFile(entry.mtimeMs, options.protectRecentMs, nowMs)) {
          ++counters.recent;
          return true;
        }
        ++counters.measuredFiles;
        counters.measuredBytes += entry.size;
        progress.filesDone   = counters.measuredFiles;
        progress.bytesDone   = counters.measuredBytes;
        progress.currentPath = entry.path;
        EmitExecuteProgress(progress, false);
        return true;
      });
  if (!measured) {
    canceled = true;
    return;
  }

  progress.filesTotal = counters.measuredFiles;
  progress.bytesTotal = counters.measuredBytes;
  progress.filesDone  = 0;
  progress.bytesDone  = 0;
  progress.phase      = "delete";
  EmitExecuteProgress(progress, true);

  auto recordFailure = [&](const std::wstring& path, uint64_t size, FailureReason reason) {
    ++counters.failedFiles;
    counters.failedBytes += size;
    switch (reason) {
      case FailureReason::access_denied: ++counters.accessDenied; break;
      case FailureReason::in_use:        ++counters.inUse; break;
      case FailureReason::path_too_long: ++counters.pathTooLong; break;
      default:                           ++counters.other; break;
    }
    failures.Add(path, reason);
  };

  bool comOk = false;
  bool aborted = false;
  std::thread worker([&]() {
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
      return;
    }
    comOk = true;

    RecycleBatch batch;
    bool localAborted = false;

    auto flushBatch = [&]() {
      if (batch.paths.empty()) return;
      IFileOperation* op = nullptr;
      HRESULT hr = ::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
      if (FAILED(hr) || op == nullptr) {
        for (size_t i = 0; i < batch.paths.size(); ++i) {
          if (!batch.done[i]) recordFailure(batch.paths[i], batch.sizes[i], FailureReason::io_error);
        }
        batch = RecycleBatch{};
        return;
      }
      op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI |
                            FOF_NOCONFIRMMKDIR);

      RecycleSink* sink = new RecycleSink(batch, job->cancel);
      DWORD cookie = 0;
      op->Advise(sink, &cookie);

      for (size_t i = 0; i < batch.paths.size(); ++i) {
        if (job->cancel.load()) {
          batch.results[i] = HRESULT_FROM_WIN32(ERROR_CANCELLED);
          batch.done[i] = 1;
          continue;
        }
        const std::wstring plain = StripExtendedPrefix(batch.paths[i]);
        IShellItem* item = nullptr;
        hr = ::SHCreateItemFromParsingName(plain.c_str(), nullptr, IID_PPV_ARGS(&item));
        if (SUCCEEDED(hr) && item != nullptr) {
          op->DeleteItem(item, nullptr);
          item->Release();
        } else {
          batch.results[i] = HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
          batch.done[i] = 1;
        }
      }

      op->PerformOperations();
      op->Unadvise(cookie);
      sink->Release();
      op->Release();

      for (size_t i = 0; i < batch.paths.size(); ++i) {
        ++progress.filesDone;
        const std::wstring& path = batch.paths[i];
        const uint64_t size = batch.sizes[i];
        if (!batch.done[i]) {
          recordFailure(path, size, FailureReason::io_error);
        } else {
          const HRESULT itemHr = batch.results[i];
          if (SUCCEEDED(itemHr)) {
            ++counters.deletedFiles;
            counters.deletedBytes += size;
            progress.currentPath = path;
          } else if (itemHr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
                     itemHr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
            // Already gone: neither a failure nor a recycled byte.
          } else if (itemHr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            localAborted = true;
          } else {
            FailureReason reason = FailureReason::io_error;
            if (HRESULT_FACILITY(itemHr) == FACILITY_WIN32) {
              reason = ReasonFromWin32(HRESULT_CODE(itemHr), 0);
            }
            recordFailure(path, size, reason);
          }
        }
        progress.bytesDone += size;
        EmitExecuteProgress(progress, false);
      }
      batch = RecycleBatch{};
      PumpThreadMessages();
      if (job->cancel.load()) localAborted = true;
    };

    const bool finished = EnumerateCategoryFiles(def, roots, options.minAgeMs, isCancelled,
        [&](const FileEntry& entry) {
          if (IsProtectedPath(entry.path)) return true;
          if (IsRecentFile(entry.mtimeMs, options.protectRecentMs, nowMs)) return true;
          if (localAborted) return false;
          const size_t idx = batch.paths.size();
          batch.paths.push_back(entry.path);
          batch.sizes.push_back(entry.size);
          batch.index[MapKeyOf(entry.path)] = idx;
          batch.results.push_back(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));
          batch.done.push_back(0);
          if (batch.paths.size() >= 512) flushBatch();
          return !localAborted;
        });
    flushBatch();
    aborted = !finished || localAborted;
    ::CoUninitialize();
  });
  worker.join();

  if (!comOk) {
    ++counters.failedFiles;
    ++counters.other;
    failures.Add(std::wstring(), FailureReason::io_error);
    return;
  }
  if (aborted) canceled = true;
}

// ---------------------------------------------------------------------------
// Retry engine: delete an explicit list of previously failed paths
// ---------------------------------------------------------------------------

void RecordRetryFailure(FailureSink& failures, ExecuteCounters& counters,
                        const std::wstring& path, uint64_t size, FailureReason reason) {
  ++counters.failedFiles;
  counters.failedBytes += size;
  switch (reason) {
    case FailureReason::access_denied: ++counters.accessDenied; break;
    case FailureReason::in_use:        ++counters.inUse; break;
    case FailureReason::path_too_long: ++counters.pathTooLong; break;
    default:                           ++counters.other; break;
  }
  failures.Add(path, reason);
}

bool StatRetryFile(const std::wstring& path, uint64_t& size, DWORD& attributes) {
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (!::GetFileAttributesExW(ExtendedPath(path).c_str(), GetFileExInfoStandard, &data)) {
    return false;
  }
  size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
  attributes = data.dwFileAttributes;
  return true;
}

void ExecuteRetryPermanent(const std::vector<std::wstring>& paths,
                           const std::shared_ptr<CleanupJob>& job,
                           ExecuteCounters& counters, FailureSink& failures,
                           ExecuteProgress& progress, bool& canceled) {
  progress.phase = "measure";
  std::vector<std::wstring> existingPaths;
  std::vector<uint64_t> sizes;
  std::vector<DWORD> attrs;
  for (const std::wstring& path : paths) {
    if (job->cancel.load()) {
      canceled = true;
      break;
    }
    if (IsProtectedPath(path)) {
      ++counters.policySkipped;
      continue;
    }
    uint64_t size = 0;
    DWORD attributes = 0;
    if (!StatRetryFile(path, size, attributes)) {
      const DWORD err = ::GetLastError();
      if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) continue;  // gone
      RecordRetryFailure(failures, counters, path, 0, ReasonFromWin32(err, 0));
      continue;
    }
    existingPaths.push_back(path);
    sizes.push_back(size);
    attrs.push_back(attributes);
    ++counters.measuredFiles;
    counters.measuredBytes += size;
    progress.filesDone   = counters.measuredFiles;
    progress.bytesDone   = counters.measuredBytes;
    progress.currentPath = path;
    EmitExecuteProgress(progress, false);
  }
  if (canceled) return;

  progress.filesTotal = counters.measuredFiles;
  progress.bytesTotal = counters.measuredBytes;
  progress.filesDone  = 0;
  progress.bytesDone  = 0;
  progress.phase      = "delete";
  EmitExecuteProgress(progress, true);

  for (size_t i = 0; i < existingPaths.size(); ++i) {
    if (job->cancel.load()) {
      canceled = true;
      break;
    }
    ++progress.filesDone;
    const std::wstring& path = existingPaths[i];
    const uint64_t size = sizes[i];
    if ((attrs[i] & FILE_ATTRIBUTE_READONLY) != 0) {
      RecordRetryFailure(failures, counters, path, size, FailureReason::read_only);
    } else if (!::DeleteFileW(ExtendedPath(path).c_str())) {
      const DWORD err = ::GetLastError();
      if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
        RecordRetryFailure(failures, counters, path, size, ReasonFromWin32(err, attrs[i]));
      }
    } else {
      ++counters.deletedFiles;
      counters.deletedBytes += size;
      progress.currentPath = path;
    }
    progress.bytesDone += size;
    EmitExecuteProgress(progress, false);
  }
}

void ExecuteRetryRecycle(const std::vector<std::wstring>& paths,
                         const std::shared_ptr<CleanupJob>& job,
                         ExecuteCounters& counters, FailureSink& failures,
                         ExecuteProgress& progress, bool& canceled, bool& unsupported) {
  unsupported = false;
  for (const std::wstring& path : paths) {
    wchar_t volume[MAX_PATH] = {0};
    if (!::GetVolumePathNameW(path.c_str(), volume, _countof(volume)) ||
        ::GetDriveTypeW(volume) != DRIVE_FIXED) {
      unsupported = true;
      return;
    }
  }

  progress.phase = "measure";
  std::vector<std::wstring> existingPaths;
  std::vector<uint64_t> sizes;
  for (const std::wstring& path : paths) {
    if (job->cancel.load()) {
      canceled = true;
      break;
    }
    if (IsProtectedPath(path)) {
      ++counters.policySkipped;
      continue;
    }
    uint64_t size = 0;
    DWORD attributes = 0;
    if (!StatRetryFile(path, size, attributes)) {
      const DWORD err = ::GetLastError();
      if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) continue;
      RecordRetryFailure(failures, counters, path, 0, ReasonFromWin32(err, 0));
      continue;
    }
    existingPaths.push_back(path);
    sizes.push_back(size);
    ++counters.measuredFiles;
    counters.measuredBytes += size;
    progress.filesDone   = counters.measuredFiles;
    progress.bytesDone   = counters.measuredBytes;
    progress.currentPath = path;
    EmitExecuteProgress(progress, false);
  }
  if (canceled) return;

  progress.filesTotal = counters.measuredFiles;
  progress.bytesTotal = counters.measuredBytes;
  progress.filesDone  = 0;
  progress.bytesDone  = 0;
  progress.phase      = "delete";
  EmitExecuteProgress(progress, true);

  bool comOk = false;
  bool aborted = false;
  std::thread worker([&]() {
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return;
    comOk = true;

    for (size_t base = 0; base < existingPaths.size() && !aborted; base += 512) {
      if (job->cancel.load()) {
        aborted = true;
        break;
      }
      RecycleBatch batch;
      for (size_t i = base; i < existingPaths.size() && i < base + 512; ++i) {
        const size_t idx = batch.paths.size();
        batch.paths.push_back(existingPaths[i]);
        batch.sizes.push_back(sizes[i]);
        batch.index[MapKeyOf(existingPaths[i])] = idx;
        batch.results.push_back(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));
        batch.done.push_back(0);
      }

      IFileOperation* op = nullptr;
      HRESULT hr = ::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
      if (FAILED(hr) || op == nullptr) {
        for (size_t i = 0; i < batch.paths.size(); ++i) {
          if (!batch.done[i]) RecordRetryFailure(failures, counters, batch.paths[i], batch.sizes[i], FailureReason::io_error);
        }
        continue;
      }
      op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI |
                            FOF_NOCONFIRMMKDIR);
      RecycleSink* sink = new RecycleSink(batch, job->cancel);
      DWORD cookie = 0;
      op->Advise(sink, &cookie);
      for (size_t i = 0; i < batch.paths.size(); ++i) {
        if (job->cancel.load()) {
          batch.results[i] = HRESULT_FROM_WIN32(ERROR_CANCELLED);
          batch.done[i] = 1;
          continue;
        }
        IShellItem* item = nullptr;
        const std::wstring plain = StripExtendedPrefix(batch.paths[i]);
        hr = ::SHCreateItemFromParsingName(plain.c_str(), nullptr, IID_PPV_ARGS(&item));
        if (SUCCEEDED(hr) && item != nullptr) {
          op->DeleteItem(item, nullptr);
          item->Release();
        } else {
          batch.results[i] = HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);
          batch.done[i] = 1;
        }
      }
      op->PerformOperations();
      op->Unadvise(cookie);
      sink->Release();
      op->Release();

      for (size_t i = 0; i < batch.paths.size(); ++i) {
        ++progress.filesDone;
        const std::wstring& path = batch.paths[i];
        const uint64_t size = batch.sizes[i];
        if (!batch.done[i]) {
          RecordRetryFailure(failures, counters, path, size, FailureReason::io_error);
        } else {
          const HRESULT itemHr = batch.results[i];
          if (SUCCEEDED(itemHr)) {
            ++counters.deletedFiles;
            counters.deletedBytes += size;
            progress.currentPath = path;
          } else if (itemHr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
                     itemHr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
            // gone
          } else if (itemHr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            aborted = true;
          } else {
            FailureReason reason = FailureReason::io_error;
            if (HRESULT_FACILITY(itemHr) == FACILITY_WIN32) {
              reason = ReasonFromWin32(HRESULT_CODE(itemHr), 0);
            }
            RecordRetryFailure(failures, counters, path, size, reason);
          }
        }
        progress.bytesDone += size;
        EmitExecuteProgress(progress, false);
      }
      PumpThreadMessages();
      if (job->cancel.load()) aborted = true;
    }
    ::CoUninitialize();
  });
  worker.join();
  if (!comOk) {
    ++counters.failedFiles;
    ++counters.other;
    failures.Add(std::wstring(), FailureReason::io_error);
    return;
  }
  if (aborted) canceled = true;
}

json ExecuteCategoryJson(const CategoryDef& def, const char* state, const char* mode,
                         const ExecuteCounters& counters, const char* error = nullptr) {
  json item = json::object();
  item["id"]            = def.id;
  item["mode"]          = mode;
  item["state"]         = state;
  item["measuredBytes"] = counters.measuredBytes;
  item["deletedBytes"]  = counters.deletedBytes;
  item["deletedFiles"]  = counters.deletedFiles;
  item["deletedDirs"]   = 0;
  item["failedFiles"]   = counters.failedFiles;
  item["failedBytes"]   = counters.failedBytes;

  json errors = json::object();
  errors["accessDenied"] = counters.accessDenied;
  errors["inUse"]        = counters.inUse;
  errors["pathTooLong"]  = counters.pathTooLong;
  errors["recent"]       = counters.recent;
  errors["other"]        = counters.other + counters.policySkipped;
  item["errors"]         = std::move(errors);
  if (error != nullptr) item["error"] = error;
  return item;
}

void EmitExecuteCategoryDone(const std::shared_ptr<CleanupJob>& job, const json& category) {
  json payload = json::object();
  payload["jobId"]    = job->jobId;
  payload["category"] = category;
  TauriEventBridge::EmitTo(job->inst, "cleanupExecuteCategoryDone", payload);
}

const char* WireReasonName(uint32_t code) {
  switch (code) {
    case 0: return "access_denied";
    case 1: return "in_use";
    case 2: return "read_only";
    case 3: return "path_too_long";
    case 4: return "io_error";
    case 5: return "recent";
    case 6: return "policy_skip";
    case 7: return "recycle_unsupported";
  }
  return "io_error";
}

const char* WireStateName(uint32_t state) {
  switch (state) {
    case 0: return "done";
    case 1: return "partial";
    case 2: return "failed";
    case 3: return "skipped";
  }
  return "failed";
}
json ExecuteErrorResult(const std::string& jobId, const std::string& error) {
  json res = json::object();
  res["ok"]                = false;
  res["jobId"]             = jobId;
  res["canceled"]          = false;
  res["mode"]              = "permanent";
  res["startedAt"]         = 0;
  res["elapsedMs"]         = 0;
  res["freedBytes"]        = 0;
  res["recycledBytes"]     = 0;
  res["deletedFiles"]      = 0;
  res["deletedDirs"]       = 0;
  res["failedFiles"]       = 0;
  res["failures"]          = json::array();
  res["failuresTruncated"] = false;
  res["categories"]        = json::array();
  res["error"]             = error;
  return res;
}

}  // namespace

void RegisterDiskCleanupHandlers(TauriBridge& bridge) {
  // Static catalog: expands the category roots and reports which ones exist.
  // Sync on purpose - it touches a handful of local directories and the page
  // calls it once on open. No directory is walked here.
  bridge.RegisterHandler("cleanup_categories", [](const json&) -> json {
    json res = json::object();
    res["ok"] = true;
    res["elevated"] = filelocksmith::is_process_elevated();
    res["minAgeHoursDefault"] = kUserFileAgeHoursDefault;

    json items = json::array();
    for (const CategoryDef& def : CategoryList()) {
      json item = json::object();
      item["id"]              = def.id;
      item["group"]           = GroupName(def.group);
      item["risk"]            = RiskName(def.risk);
      item["requiresAdmin"]   = def.requiresAdmin;
      item["defaultSelected"] = def.defaultSelected;

      const std::vector<std::wstring> roots = def.virtualItem ? std::vector<std::wstring>()
                                                              : ExpandRoots(def);
      const bool available = def.virtualItem || !roots.empty();
      item["available"] = available;
      if (!available) item["unavailableReason"] = "notFound";

      json paths = json::array();
      for (const std::wstring& path : roots) paths.push_back(w2utf(path));
      item["paths"] = std::move(paths);
      items.push_back(std::move(item));
    }
    res["categories"] = std::move(items);
    return res;
  });

  // Walk the selected categories on a worker thread. Progress and per-category
  // results are pushed as events; the promise resolves with the full result.
  bridge.RegisterAsyncHandler("cleanup_scan", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string scanId =
        ci.paras.is_object() ? ci.paras.value("scanId", std::string()) : std::string();

    ScanOptions options;
    options.elevated = filelocksmith::is_process_elevated();
    if (ci.paras.is_object()) {
      const double hours = ci.paras.value("minAgeHours", 0.0);
      if (hours > 0.0) options.minAgeMs = static_cast<uint64_t>(hours * 3600.0 * 1000.0);
      const int budget = ci.paras.value("budgetMs", 0);
      if (budget > 0) options.budgetMs = static_cast<uint64_t>(budget);
    }

    const bool explicitList = ci.paras.is_object() && ci.paras.contains("categories") &&
                              ci.paras["categories"].is_array() &&
                              !ci.paras["categories"].empty();
    std::vector<std::string> requested;
    if (explicitList) {
      for (const auto& id : ci.paras["categories"]) {
        if (id.is_string()) requested.push_back(id.get<std::string>());
      }
    }

    struct Target {
      const CategoryDef*        def = nullptr;
      std::vector<std::wstring> roots;
      bool                      available = false;
    };

    auto makeTarget = [](const CategoryDef& def) {
      Target target;
      target.def       = &def;
      target.roots     = def.virtualItem ? std::vector<std::wstring>() : ExpandRoots(def);
      target.available = def.virtualItem || !target.roots.empty();
      return target;
    };

    std::vector<Target> targets;
    if (explicitList) {
      for (const CategoryDef& def : CategoryList()) {
        for (const std::string& id : requested) {
          if (id == def.id) {
            targets.push_back(makeTarget(def));
            break;
          }
        }
      }
    } else {
      for (const CategoryDef& def : CategoryList()) {
        Target target = makeTarget(def);
        if (target.available) targets.push_back(std::move(target));
      }
    }

    if (targets.empty()) {
      JsCallParser::InvokeTauriCallback(info, ErrorResult(scanId, "no_categories"));
      return;
    }

    std::shared_ptr<CleanupJob> job;
    std::string beginError;
    if (!BeginJob(info, scanId, job, beginError)) {
      JsCallParser::InvokeTauriCallback(info, ErrorResult(scanId, beginError));
      return;
    }

    const uint64_t startedAt  = NowUnixMs();
    const uint64_t startedQpc = QpcMs();

    TaskManager::Singleton().PostWorkerTask(
        [info, job, targets, options, startedAt, startedQpc]() {
          bool     canceled   = false;
          uint64_t totalBytes = 0;
          uint64_t totalFiles = 0;
          json     categories = json::array();

          for (const Target& target : targets) {
            if (job->cancel.load()) canceled = true;

            ScanCounters  counters;
            ProgressState progress;
            progress.inst           = job->inst;
            progress.scanId         = job->jobId;
            progress.categoryId     = target.def->id;
            progress.startedQpc     = startedQpc;
            progress.lastEmitMs     = QpcMs();

            if (canceled || !target.available) {
              counters.complete = false;
              json item = CategoryResultJson(*target.def, "skipped", counters, options.elevated);
              EmitCategoryDone(job, item);
              categories.push_back(std::move(item));
              continue;
            }

            WalkCategory(*target.def, target.roots, options, job, counters, progress);
            if (job->cancel.load()) {
              canceled          = true;
              counters.complete = false;
            }

            totalBytes += counters.bytes;
            totalFiles += counters.files;

            json item = CategoryResultJson(*target.def, "scanned", counters, options.elevated);
            EmitCategoryDone(job, item);
            categories.push_back(std::move(item));
          }

          json result = json::object();
          result["ok"]         = true;
          result["scanId"]     = job->jobId;
          result["canceled"]   = canceled;
          result["elevated"]   = options.elevated;
          result["startedAt"]  = startedAt;
          result["elapsedMs"]  = QpcMs() - startedQpc;
          result["totalBytes"] = totalBytes;
          result["totalFiles"] = totalFiles;
          result["categories"] = std::move(categories);

          // Reply and release the per-webview slot on the UI thread, where the
          // cancel handler also runs.
          TaskManager::Singleton().PostUITask([info, job, result]() {
            EndJob(job);
            JsCallParser::InvokeTauriCallback(info, result);
          });
        });
  });

  // Cooperative cancel: flip the flag and let the worker unwind at the next
  // entry or category boundary. `found == false` means it already finished.
  bridge.RegisterHandler("cleanup_scan_cancel", [](const json& payload) -> json {
    const std::string scanId =
        payload.is_object() ? payload.value("scanId", std::string()) : std::string();

    json res = json::object();
    res["ok"]       = !scanId.empty();
    res["found"]    = false;
    res["canceled"] = false;
    if (scanId.empty()) return res;

    std::lock_guard<std::mutex> lock(g_jobMutex);
    const auto it = g_jobs.find(scanId);
    if (it != g_jobs.end() && it->second && !it->second->execute) {
      it->second->cancel.store(true);
      res["found"]    = true;
      res["canceled"] = true;
    }
    return res;
  });

  // Permanent delete engine (Phase 2). The page submits category ids and
  // filters only: every root is expanded and re-walked here, never taken from
  // the request.
  bridge.RegisterAsyncHandler("cleanup_execute", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string jobId =
        ci.paras.is_object() ? ci.paras.value("jobId", std::string()) : std::string();
    if (jobId.empty()) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_job_id"));
      return;
    }

    ExecuteOptions options;
    options.elevated = filelocksmith::is_process_elevated();
    if (ci.paras.is_object()) {
      const double hours = ci.paras.value("minAgeHours", 0.0);
      if (hours > 0.0) options.minAgeMs = static_cast<uint64_t>(hours * 3600.0 * 1000.0);
      const int protect = ci.paras.value("protectRecentMinutes", -1);
      if (protect >= 0) options.protectRecentMs = static_cast<uint64_t>(protect) * 60ULL * 1000ULL;
    }

    const std::string requestMode = ci.paras.is_object()
        ? ci.paras.value("mode", std::string("permanent"))
        : std::string("permanent");
    if (requestMode != "permanent" && requestMode != "recycle") {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_mode"));
      return;
    }

    // elevated: run the job on the elevated service instead of in-process.
    const bool useService = ci.paras.is_object() && ci.paras.value("elevated", false);

    if (!ci.paras.is_object() || !ci.paras.contains("items") ||
        !ci.paras["items"].is_array() || ci.paras["items"].empty()) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "no_items"));
      return;
    }

    struct Target {
      const CategoryDef*        def = nullptr;
      std::vector<std::wstring> roots;
      bool                      available = false;
      std::string               mode = "permanent";
      bool                      recycle = false;
    };
    std::vector<Target> targets;

    for (const auto& raw : ci.paras["items"]) {
      if (!raw.is_object() || !raw.contains("id") || !raw["id"].is_string()) {
        JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_category"));
        return;
      }
      std::string itemMode = requestMode;
      if (raw.contains("mode") && raw["mode"].is_string()) {
        itemMode = raw["mode"].get<std::string>();
      }
      if (itemMode != "permanent" && itemMode != "recycle") {
        JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_mode"));
        return;
      }
      const std::string id = raw["id"].get<std::string>();
      const CategoryDef* found = nullptr;
      for (const CategoryDef& def : CategoryList()) {
        if (id == def.id) {
          found = &def;
          break;
        }
      }
      if (found == nullptr || found->virtualItem) {
        // Unknown ids and the recycle bin (which has its own command) are
        // rejected outright instead of being silently skipped.
        JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_category"));
        return;
      }

      bool duplicate = false;
      for (const Target& existing : targets) {
        if (existing.def == found) {
          duplicate = true;
          break;
        }
      }
      if (duplicate) continue;

      Target target;
      target.def       = found;
      target.roots     = ExpandRoots(*found);
      target.available = !target.roots.empty();
      target.mode      = itemMode;
      target.recycle   = (itemMode == "recycle");
      targets.push_back(std::move(target));
    }

    if (targets.empty()) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "no_items"));
      return;
    }

    if (useService) {
      for (const Target& target : targets) {
        if (target.recycle) {
          // The elevated service only runs the permanent engine.
          JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "recycle_unsupported"));
          return;
        }
      }
    }

    std::shared_ptr<CleanupJob> job;
    std::string beginError;
    if (!BeginJob(info, jobId, job, beginError, true)) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, beginError));
      return;
    }

    const uint64_t startedAt  = NowUnixMs();
    const uint64_t startedQpc = QpcMs();

    if (useService) {
      std::vector<std::string> categoryIds;
      categoryIds.reserve(targets.size());
      for (const Target& target : targets) categoryIds.push_back(target.def->id);

      TaskManager::Singleton().PostWorkerTask(
          [info, job, categoryIds, options, startedAt, startedQpc]() {
            cleanup_srv::JobRequest request;
            request.jobId           = job->jobId;
            request.categories      = categoryIds;
            request.minAgeMs        = options.minAgeMs;
            request.protectRecentMs = options.protectRecentMs;

            const auto onProgress = [&job](const cleanup_srv::JobProgress& p) {
              json payload = json::object();
              payload["jobId"]       = job->jobId;
              payload["categoryId"]  = p.categoryId;
              payload["phase"]       = p.phase == 0 ? "measure" : "delete";
              payload["filesDone"]   = p.filesDone;
              payload["filesTotal"]  = p.filesTotal;
              payload["bytesDone"]   = p.bytesDone;
              payload["bytesTotal"]  = p.bytesTotal;
              payload["currentPath"] = p.currentPath;
              payload["elapsedMs"]   = p.elapsedMs;
              TauriEventBridge::EmitTo(job->inst, "cleanupExecuteProgress", payload);
            };

            cleanup_srv::JobResult svcResult;
            std::string transportError;
            const bool transportOk = cleanup_srv::RunPermanentJob(
                request, onProgress, &job->cancel, svcResult, transportError);

            json result = json::object();
            result["ok"]                = true;
            result["jobId"]             = job->jobId;
            result["canceled"]          = false;
            result["mode"]              = "permanent";
            result["startedAt"]         = startedAt;
            result["elapsedMs"]         = QpcMs() - startedQpc;
            result["freedBytes"]        = 0;
            result["recycledBytes"]     = 0;
            result["deletedFiles"]      = 0;
            result["deletedDirs"]       = 0;
            result["failedFiles"]       = 0;
            result["failures"]          = json::array();
            result["failuresTruncated"] = false;
            result["categories"]        = json::array();

            if (!transportOk || !svcResult.ok) {
              result["ok"] = false;
              result["error"] = !transportOk
                  ? (transportError.empty() ? std::string("service_lost") : transportError)
                  : (svcResult.error.empty() ? std::string("rejected") : svcResult.error);
            } else {
              result["canceled"]          = svcResult.canceled;
              result["freedBytes"]        = svcResult.freedBytes;
              result["deletedFiles"]      = svcResult.deletedFiles;
              result["failedFiles"]       = svcResult.failedFiles;
              result["failuresTruncated"] = svcResult.failuresTruncated;
              for (const cleanup_srv::JobFailure& f : svcResult.failures) {
                json item = json::object();
                item["path"]      = f.path;
                item["reason"]    = WireReasonName(f.reason);
                item["retryable"] = f.retryable;
                result["failures"].push_back(std::move(item));
              }
              json categories = json::array();
              for (const cleanup_srv::JobCategoryResult& c : svcResult.categories) {
                json item = json::object();
                item["id"]            = c.id;
                item["mode"]          = "permanent";
                item["state"]         = WireStateName(c.state);
                item["measuredBytes"] = c.measuredBytes;
                item["deletedBytes"]  = c.deletedBytes;
                item["deletedFiles"]  = c.deletedFiles;
                item["deletedDirs"]   = 0;
                item["failedFiles"]   = c.failedFiles;
                item["failedBytes"]   = c.failedBytes;
                json errors = json::object();
                errors["accessDenied"] = c.accessDenied;
                errors["inUse"]        = c.inUse;
                errors["pathTooLong"]  = c.pathTooLong;
                errors["recent"]       = c.recent;
                errors["other"]        = c.other;
                item["errors"] = std::move(errors);
                EmitExecuteCategoryDone(job, item);
                categories.push_back(std::move(item));
              }
              result["categories"] = std::move(categories);
            }

            TaskManager::Singleton().PostUITask([info, job, result]() {
              EndJob(job);
              JsCallParser::InvokeTauriCallback(info, result);
            });
          });
      return;
    }

    TaskManager::Singleton().PostWorkerTask(
        [info, job, targets, options, startedAt, startedQpc, requestMode]() {
          bool            canceled = false;
          ExecuteCounters totals;
          uint64_t        totalFreed = 0;
          uint64_t        totalRecycled = 0;
          FailureSink     failures;
          json            categories = json::array();

          for (const Target& target : targets) {
            if (job->cancel.load()) canceled = true;

            ExecuteCounters counters;
            ExecuteProgress progress;
            progress.inst       = job->inst;
            progress.jobId      = job->jobId;
            progress.categoryId = target.def->id;
            progress.startedQpc = startedQpc;
            progress.lastEmitMs = QpcMs();
            failures.currentCategoryId = target.def->id;
            failures.currentMode       = target.mode;

            if (canceled || !target.available) {
              json item = ExecuteCategoryJson(*target.def, "skipped", target.mode.c_str(), counters);
              EmitExecuteCategoryDone(job, item);
              categories.push_back(std::move(item));
              continue;
            }

            bool recycleUnsupported = false;
            if (target.recycle) {
              ExecuteCategoryRecycle(*target.def, target.roots, options, job, counters, failures,
                                     progress, canceled, recycleUnsupported);
            } else {
              ExecuteCategoryPermanent(*target.def, target.roots, options, job, counters, failures,
                                       progress, canceled);
            }
            if (job->cancel.load()) canceled = true;

            totals.deletedFiles += counters.deletedFiles;
            totals.deletedBytes += counters.deletedBytes;
            totals.failedFiles  += counters.failedFiles;
            totals.failedBytes  += counters.failedBytes;
            if (target.recycle) totalRecycled += counters.deletedBytes;
            else                totalFreed += counters.deletedBytes;

            const char* state = recycleUnsupported
                ? "failed"
                : ((canceled || counters.failedFiles > 0) ? "partial" : "done");
            const char* error = recycleUnsupported ? "recycle_unsupported" : nullptr;
            json item = ExecuteCategoryJson(*target.def, state, target.mode.c_str(), counters, error);
            EmitExecuteCategoryDone(job, item);
            categories.push_back(std::move(item));
          }

          {
            std::vector<RetryRecord> next;
            next.reserve(failures.retries.size());
            for (const FailureSink::RetryCandidate& c : failures.retries) {
              RetryRecord rec;
              rec.categoryId = c.categoryId;
              rec.mode       = c.mode;
              rec.path       = c.path;
              next.push_back(std::move(rec));
            }
            SaveRetrySet(job->jobId, std::move(next));
          }

          json result = json::object();
          result["ok"]                = true;
          result["jobId"]             = job->jobId;
          result["canceled"]          = canceled;
          result["mode"]              = requestMode;
          result["startedAt"]         = startedAt;
          result["elapsedMs"]         = QpcMs() - startedQpc;
          result["freedBytes"]        = totalFreed;
          result["recycledBytes"]     = totalRecycled;
          result["deletedFiles"]      = totals.deletedFiles;
          result["deletedDirs"]       = 0;
          result["failedFiles"]       = totals.failedFiles;
          result["failures"]          = json::array();
          for (json& failure : failures.items) result["failures"].push_back(std::move(failure));
          result["failuresTruncated"] = failures.truncated;
          result["categories"]        = std::move(categories);

          TaskManager::Singleton().PostUITask([info, job, result]() {
            EndJob(job);
            JsCallParser::InvokeTauriCallback(info, result);
          });
        });
  });

  // Cooperative cancel for an execute job. \`found == false\` means it already
  // finished; the page must not fake a canceled state in that case.
  bridge.RegisterHandler("cleanup_execute_cancel", [](const json& payload) -> json {
    const std::string jobId =
        payload.is_object() ? payload.value("jobId", std::string()) : std::string();

    json res = json::object();
    res["ok"]       = !jobId.empty();
    res["found"]    = false;
    res["canceled"] = false;
    if (jobId.empty()) return res;

    std::lock_guard<std::mutex> lock(g_jobMutex);
    const auto it = g_jobs.find(jobId);
    if (it != g_jobs.end() && it->second && it->second->execute) {
      it->second->cancel.store(true);
      res["found"]    = true;
      res["canceled"] = true;
    }
    return res;
  });

  // Asks the elevated service whether it can run cleanup jobs for this account
  // (CAPS + HELLO on a fresh connection). Pipe I/O, so it runs on a worker.
  bridge.RegisterAsyncHandler("cleanup_service_caps", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    TaskManager::Singleton().PostWorkerTask([info]() {
      const cleanup_srv::ServiceInfo svc = cleanup_srv::QueryService();
      json res = json::object();
      res["ok"]        = svc.ok;
      res["available"] = svc.ok;
      res["sameUser"]  = svc.ok && svc.sameUser;
      TaskManager::Singleton().PostUITask([info, res]() {
        JsCallParser::InvokeTauriCallback(info, res);
      });
    });
  });


  // Paginated, read-only preview of what one category currently contains.
  bridge.RegisterAsyncHandler("cleanup_list_items", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string categoryId =
        ci.paras.is_object() ? ci.paras.value("categoryId", std::string()) : std::string();
    const uint64_t offset =
        ci.paras.is_object() ? ci.paras.value("offset", static_cast<uint64_t>(0)) : 0;
    // Zero loads every entry (the page no longer paginates the preview).
    int limit = ci.paras.is_object() ? ci.paras.value("limit", 0) : 0;
    if (limit < 0) limit = 0;
    if (limit > 100000) limit = 100000;
    const std::string sort = ci.paras.is_object()
        ? ci.paras.value("sort", std::string("size"))
        : std::string("size");
    double hours = 0.0;
    if (ci.paras.is_object()) hours = ci.paras.value("minAgeHours", 0.0);
    const uint64_t minAgeMs = hours > 0.0 ? static_cast<uint64_t>(hours * 3600.0 * 1000.0) : 0;

    auto errorReply = [&info](const std::string& error, uint64_t offset) {
      json res = json::object();
      res["ok"] = false;
      res["total"] = 0;
      res["offset"] = offset;
      res["items"] = json::array();
      res["error"] = error;
      JsCallParser::InvokeTauriCallback(info, res);
    };

    const CategoryDef* def = nullptr;
    for (const CategoryDef& candidate : CategoryList()) {
      if (categoryId == candidate.id) {
        def = &candidate;
        break;
      }
    }
    if (def == nullptr || def->virtualItem) {
      errorReply("invalid_category", offset);
      return;
    }

    TaskManager::Singleton().PostWorkerTask([info, def, offset, limit, sort, minAgeMs]() {
      const std::vector<std::wstring> roots = ExpandRoots(*def);
      std::vector<FileEntry> entries;
      EnumerateCategoryFiles(*def, roots, minAgeMs, {}, [&entries](const FileEntry& entry) {
        entries.push_back(entry);
        return true;
      });

      if (sort == "mtime") {
        std::sort(entries.begin(), entries.end(),
                  [](const FileEntry& a, const FileEntry& b) { return a.mtimeMs > b.mtimeMs; });
      } else if (sort == "type") {
        auto extOf = [](const std::wstring& path) {
          const size_t sep   = path.find_last_of(L"\\/");
          const size_t start = sep == std::wstring::npos ? 0 : sep + 1;
          const size_t dot   = path.find_last_of(L'.');
          if (dot == std::wstring::npos || dot <= start || dot + 1 >= path.size()) {
            return std::wstring();
          }
          std::wstring ext = path.substr(dot + 1);
          for (wchar_t& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
          return ext;
        };
        std::sort(entries.begin(), entries.end(),
                  [&extOf](const FileEntry& a, const FileEntry& b) {
                    const int cmp = _wcsicmp(extOf(a.path).c_str(), extOf(b.path).c_str());
                    if (cmp != 0) return cmp < 0;
                    if (a.size != b.size) return a.size > b.size;
                    return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
                  });
      } else if (sort == "path") {
        std::sort(entries.begin(), entries.end(),
                  [](const FileEntry& a, const FileEntry& b) {
                    return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
                  });
      } else {
        std::sort(entries.begin(), entries.end(),
                  [](const FileEntry& a, const FileEntry& b) { return a.size > b.size; });
      }

      json res = json::object();
      res["ok"] = true;
      res["total"] = entries.size();
      res["offset"] = offset;
      json items = json::array();
      const size_t maxItems = limit == 0 ? entries.size() : static_cast<size_t>(limit);
      for (size_t i = static_cast<size_t>(offset);
           i < entries.size() && items.size() < maxItems; ++i) {
        json item = json::object();
        item["path"] = w2utf(entries[i].path);
        item["size"] = entries[i].size;
        item["mtime"] = entries[i].mtimeMs;
        item["isDir"] = false;
        items.push_back(std::move(item));
      }
      res["items"] = std::move(items);

      TaskManager::Singleton().PostUITask([info, res]() {
        JsCallParser::InvokeTauriCallback(info, res);
      });
    });
  });


  // Deletes an explicit subset of the files one category preview listed. A
  // requested path is only honoured when it is still part of the category's
  // own enumeration, so the page can never delete anything cleanup_scan would
  // not have offered.
  bridge.RegisterAsyncHandler("cleanup_delete_items", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string jobId =
        ci.paras.is_object() ? ci.paras.value("jobId", std::string()) : std::string();
    auto replyError = [&](const std::string& error) {
      json res = json::object();
      res["ok"]                = false;
      res["jobId"]             = jobId;
      res["canceled"]          = false;
      res["mode"]              = "permanent";
      res["deletedFiles"]      = 0;
      res["failedFiles"]       = 0;
      res["freedBytes"]        = 0;
      res["recycledBytes"]     = 0;
      res["failures"]          = json::array();
      res["failuresTruncated"] = false;
      res["elapsedMs"]         = 0;
      res["error"]             = error;
      JsCallParser::InvokeTauriCallback(info, res);
    };
    if (jobId.empty()) {
      replyError("invalid_job_id");
      return;
    }
    if (!ci.paras.is_object()) {
      replyError("no_items");
      return;
    }
    const std::string categoryId = ci.paras.value("categoryId", std::string());
    const std::string mode = ci.paras.value("mode", std::string("permanent"));
    if (mode != "permanent" && mode != "recycle") {
      replyError("invalid_mode");
      return;
    }
    if (!ci.paras.contains("paths") || !ci.paras["paths"].is_array() ||
        ci.paras["paths"].empty()) {
      replyError("no_items");
      return;
    }

    const CategoryDef* def = nullptr;
    for (const CategoryDef& candidate : CategoryList()) {
      if (categoryId == candidate.id) {
        def = &candidate;
        break;
      }
    }
    if (def == nullptr || def->virtualItem) {
      replyError("invalid_category");
      return;
    }
    const std::vector<std::wstring> roots = ExpandRoots(*def);
    if (roots.empty()) {
      replyError("invalid_category");
      return;
    }
    if (mode == "recycle" && !RootsOnFixedDrives(roots)) {
      replyError("recycle_unsupported");
      return;
    }

    std::vector<std::wstring> requested;
    for (const auto& raw : ci.paras["paths"]) {
      if (!raw.is_string()) continue;
      std::wstring path = utf2w(raw.get<std::string>());
      if (!path.empty()) requested.push_back(std::move(path));
    }
    if (requested.empty()) {
      replyError("no_items");
      return;
    }
    if (requested.size() > 100000) requested.resize(100000);

    std::shared_ptr<CleanupJob> job;
    std::string beginError;
    if (!BeginJob(info, jobId, job, beginError, true)) {
      replyError(beginError);
      return;
    }

    const uint64_t startedQpc = QpcMs();
    TaskManager::Singleton().PostWorkerTask(
        [info, job, def, roots, requested, mode, startedQpc]() {
          std::unordered_set<std::wstring> wanted;
          wanted.reserve(requested.size() * 2);
          for (const std::wstring& path : requested) wanted.insert(MapKeyOf(path));

          std::vector<std::wstring> paths;
          std::unordered_set<std::wstring> seen;
          EnumerateCategoryFiles(*def, roots, 0, {}, [&](const FileEntry& entry) {
            const std::wstring key = MapKeyOf(entry.path);
            if (wanted.find(key) == wanted.end()) return true;
            if (seen.insert(key).second) paths.push_back(entry.path);
            return true;
          });

          json res = json::object();
          if (paths.empty()) {
            res["ok"]                = false;
            res["jobId"]             = job->jobId;
            res["canceled"]          = false;
            res["mode"]              = mode;
            res["deletedFiles"]      = 0;
            res["failedFiles"]       = 0;
            res["freedBytes"]        = 0;
            res["recycledBytes"]     = 0;
            res["failures"]          = json::array();
            res["failuresTruncated"] = false;
            res["elapsedMs"]         = QpcMs() - startedQpc;
            res["error"]             = "no_items";
            TaskManager::Singleton().PostUITask([info, job, res]() {
              EndJob(job);
              JsCallParser::InvokeTauriCallback(info, res);
            });
            return;
          }

          bool            canceled    = false;
          bool            unsupported = false;
          ExecuteCounters counters;
          FailureSink     failures;
          failures.currentCategoryId = def->id;
          failures.currentMode       = mode;
          ExecuteProgress progress;
          progress.inst       = job->inst;
          progress.jobId      = job->jobId;
          progress.categoryId = def->id;
          progress.startedQpc = startedQpc;
          progress.lastEmitMs = QpcMs();

          if (mode == "recycle") {
            ExecuteRetryRecycle(paths, job, counters, failures, progress, canceled, unsupported);
          } else {
            ExecuteRetryPermanent(paths, job, counters, failures, progress, canceled);
          }

          if (unsupported) {
            res["ok"]                = false;
            res["jobId"]             = job->jobId;
            res["canceled"]          = false;
            res["mode"]              = mode;
            res["deletedFiles"]      = 0;
            res["failedFiles"]       = 0;
            res["freedBytes"]        = 0;
            res["recycledBytes"]     = 0;
            res["failures"]          = json::array();
            res["failuresTruncated"] = false;
            res["elapsedMs"]         = QpcMs() - startedQpc;
            res["error"]             = "recycle_unsupported";
          } else {
            res["ok"]                = true;
            res["jobId"]             = job->jobId;
            res["canceled"]          = canceled;
            res["mode"]              = mode;
            res["deletedFiles"]      = counters.deletedFiles;
            res["failedFiles"]       = counters.failedFiles;
            res["freedBytes"]        = mode == "permanent" ? counters.deletedBytes : 0;
            res["recycledBytes"]     = mode == "recycle" ? counters.deletedBytes : 0;
            res["failures"]          = json::array();
            for (json& failure : failures.items) res["failures"].push_back(std::move(failure));
            res["failuresTruncated"] = failures.truncated;
            res["elapsedMs"]         = QpcMs() - startedQpc;
          }

          TaskManager::Singleton().PostUITask([info, job, res]() {
            EndJob(job);
            JsCallParser::InvokeTauriCallback(info, res);
          });
        });
  });

  // Retries only the retryable paths saved from a previous local job; the page
  // passes the new job id plus the source job id and never any path.
  bridge.RegisterAsyncHandler("cleanup_retry_failed", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string jobId =
        ci.paras.is_object() ? ci.paras.value("jobId", std::string()) : std::string();
    const std::string sourceJobId =
        ci.paras.is_object() ? ci.paras.value("sourceJobId", std::string()) : std::string();
    if (jobId.empty()) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "invalid_job_id"));
      return;
    }

    std::vector<RetryRecord> records;
    if (sourceJobId.empty() || !TakeRetrySet(sourceJobId, records)) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "no_failures"));
      return;
    }

    struct Group {
      const CategoryDef*        def = nullptr;
      std::string               mode;
      std::vector<std::wstring> paths;
    };
    std::vector<Group> groups;
    for (const RetryRecord& rec : records) {
      const CategoryDef* def = nullptr;
      for (const CategoryDef& cand : CategoryList()) {
        if (rec.categoryId == cand.id) {
          def = &cand;
          break;
        }
      }
      if (def == nullptr || def->virtualItem) continue;
      Group* group = nullptr;
      for (Group& g : groups) {
        if (g.def == def && g.mode == rec.mode) {
          group = &g;
          break;
        }
      }
      if (group == nullptr) {
        Group g;
        g.def = def;
        g.mode = rec.mode.empty() ? std::string("permanent") : rec.mode;
        groups.push_back(std::move(g));
        group = &groups.back();
      }
      group->paths.push_back(rec.path);
    }
    if (groups.empty()) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, "no_failures"));
      return;
    }

    std::shared_ptr<CleanupJob> job;
    std::string beginError;
    if (!BeginJob(info, jobId, job, beginError, true)) {
      JsCallParser::InvokeTauriCallback(info, ExecuteErrorResult(jobId, beginError));
      return;
    }

    const uint64_t startedAt  = NowUnixMs();
    const uint64_t startedQpc = QpcMs();
    TaskManager::Singleton().PostWorkerTask([info, job, groups, startedAt, startedQpc]() {
      bool            canceled = false;
      ExecuteCounters totals;
      uint64_t        totalFreed = 0;
      uint64_t        totalRecycled = 0;
      FailureSink     failures;
      json            categories = json::array();

      bool allRecycle = true;
      for (const Group& g : groups) {
        if (g.mode != "recycle") allRecycle = false;
      }
      const std::string resultMode = allRecycle ? "recycle" : "permanent";

      for (const Group& group : groups) {
        if (job->cancel.load()) canceled = true;

        ExecuteCounters counters;
        ExecuteProgress progress;
        progress.inst       = job->inst;
        progress.jobId      = job->jobId;
        progress.categoryId = group.def->id;
        progress.startedQpc = startedQpc;
        progress.lastEmitMs = QpcMs();
        failures.currentCategoryId = group.def->id;
        failures.currentMode       = group.mode;

        if (canceled) {
          json item = ExecuteCategoryJson(*group.def, "skipped", group.mode.c_str(), counters);
          EmitExecuteCategoryDone(job, item);
          categories.push_back(std::move(item));
          continue;
        }

        bool recycleUnsupported = false;
        if (group.mode == "recycle") {
          ExecuteRetryRecycle(group.paths, job, counters, failures, progress, canceled,
                              recycleUnsupported);
        } else {
          ExecuteRetryPermanent(group.paths, job, counters, failures, progress, canceled);
        }
        if (job->cancel.load()) canceled = true;

        totals.deletedFiles += counters.deletedFiles;
        totals.deletedBytes += counters.deletedBytes;
        totals.failedFiles  += counters.failedFiles;
        totals.failedBytes  += counters.failedBytes;
        if (group.mode == "recycle") totalRecycled += counters.deletedBytes;
        else                          totalFreed += counters.deletedBytes;

        const char* state = recycleUnsupported
            ? "failed"
            : ((canceled || counters.failedFiles > 0) ? "partial" : "done");
        const char* error = recycleUnsupported ? "recycle_unsupported" : nullptr;
        json item = ExecuteCategoryJson(*group.def, state, group.mode.c_str(), counters, error);
        EmitExecuteCategoryDone(job, item);
        categories.push_back(std::move(item));
      }

      {
        std::vector<RetryRecord> next;
        next.reserve(failures.retries.size());
        for (const FailureSink::RetryCandidate& c : failures.retries) {
          RetryRecord rec;
          rec.categoryId = c.categoryId;
          rec.mode       = c.mode;
          rec.path       = c.path;
          next.push_back(std::move(rec));
        }
        SaveRetrySet(job->jobId, std::move(next));
      }

      json result = json::object();
      result["ok"]                = true;
      result["jobId"]             = job->jobId;
      result["canceled"]          = canceled;
      result["mode"]              = resultMode;
      result["startedAt"]         = startedAt;
      result["elapsedMs"]         = QpcMs() - startedQpc;
      result["freedBytes"]        = totalFreed;
      result["recycledBytes"]     = totalRecycled;
      result["deletedFiles"]      = totals.deletedFiles;
      result["deletedDirs"]       = 0;
      result["failedFiles"]       = totals.failedFiles;
      result["failures"]          = json::array();
      for (json& failure : failures.items) result["failures"].push_back(std::move(failure));
      result["failuresTruncated"] = failures.truncated;
      result["categories"]        = std::move(categories);

      TaskManager::Singleton().PostUITask([info, job, result]() {
        EndJob(job);
        JsCallParser::InvokeTauriCallback(info, result);
      });
    });
  });

  // Phase 3 analysis: read-only queries over the USN index generations the
  // service maintains. No directory is walked here.
  bridge.RegisterAsyncHandler("cleanup_large_files", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string root =
        ci.paras.is_object() ? ci.paras.value("root", std::string()) : std::string();
    const uint64_t minSize = ci.paras.is_object()
        ? static_cast<uint64_t>(ci.paras.value("minSize", 104857600.0))
        : 104857600ULL;
    int limit = ci.paras.is_object() ? ci.paras.value("limit", 100) : 100;
    if (limit <= 0) limit = 100;
    if (limit > 500) limit = 500;
    std::vector<std::wstring> exts;
    if (ci.paras.is_object() && ci.paras.contains("exts") && ci.paras["exts"].is_array()) {
      for (const auto& item : ci.paras["exts"]) {
        if (item.is_string()) exts.push_back(utf2w(item.get<std::string>()));
      }
    }
    if (root.empty()) {
      json res = json::object();
      res["ok"] = false;
      res["error"] = "invalid_root";
      res["files"] = json::array();
      JsCallParser::InvokeTauriCallback(info, res);
      return;
    }
    TaskManager::Singleton().PostWorkerTask([info, root, minSize, limit, exts]() {
      const usn_index::LargeFilesResult r =
          usn_index::FindLargeFiles(utf2w(root), minSize, exts, static_cast<size_t>(limit));
      json res = json::object();
      res["ok"] = r.ok;
      res["root"] = root;
      res["minSize"] = minSize;
      res["limit"] = limit;
      res["total"] = r.matchedFiles;
      res["totalBytes"] = r.matchedBytes;
      res["truncated"] = r.truncated;
      json files = json::array();
      for (const usn_index::LargeFile& f : r.files) {
        json item = json::object();
        item["path"] = f.path;
        item["size"] = f.size;
        item["mtime"] = f.mtimeMs;
        item["systemProtected"] = !f.protection.empty();
        item["protection"] = f.protection;
        files.push_back(std::move(item));
      }
      res["files"] = std::move(files);
      if (!r.ok) res["error"] = r.error;
      TaskManager::Singleton().PostUITask([info, res]() {
        JsCallParser::InvokeTauriCallback(info, res);
      });
    });
  });

  bridge.RegisterAsyncHandler("cleanup_dir_sizes", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;
    const std::string root =
        ci.paras.is_object() ? ci.paras.value("root", std::string()) : std::string();
    int depth = ci.paras.is_object() ? ci.paras.value("depth", 2) : 2;
    if (depth < 1) depth = 1;
    if (depth > 6) depth = 6;
    if (root.empty()) {
      json res = json::object();
      res["ok"] = false;
      res["error"] = "invalid_root";
      res["dirs"] = json::array();
      JsCallParser::InvokeTauriCallback(info, res);
      return;
    }
    TaskManager::Singleton().PostWorkerTask([info, root, depth]() {
      const usn_index::DirSizesResult r = usn_index::DirectorySizes(utf2w(root), depth);
      json res = json::object();
      res["ok"] = r.ok;
      res["root"] = root;
      res["depth"] = depth;
      res["totalBytes"] = r.totalBytes;
      res["totalFiles"] = r.totalFiles;
      json dirs = json::array();
      for (const usn_index::DirSize& d : r.dirs) {
        json item = json::object();
        item["name"] = d.name;
        item["bytes"] = d.bytes;
        item["files"] = d.files;
        dirs.push_back(std::move(item));
      }
      res["dirs"] = std::move(dirs);
      if (!r.ok) res["error"] = r.error;
      TaskManager::Singleton().PostUITask([info, res]() {
        JsCallParser::InvokeTauriCallback(info, res);
      });
    });
  });
}

}  // namespace diskcleanup
