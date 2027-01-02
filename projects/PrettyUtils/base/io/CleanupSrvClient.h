#pragma once
// Minimal client of the elevated prettytext_srv cleanup channel (Phase 2.5).
//
// The service owns the category table (projects/CleanupShared) and expands and
// validates every root itself; this client only sends category ids and filters
// and relays progress and the final result. All calls block on pipe I/O and
// must run on a worker thread, never on the UI thread.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cleanup_srv {

/** Answer of cleanup_service_caps: is the service reachable and usable by us. */
struct ServiceInfo {
  bool ok        = false;  // service answered CAPS and supports cleanup jobs
  bool sameUser  = false;  // HELLO matched SID and profile
};

struct JobCategoryResult {
  std::string id;
  uint32_t    state      = 0;  // 0 done, 1 partial, 2 failed, 3 skipped
  uint64_t    measuredBytes = 0;
  uint64_t    deletedBytes  = 0;
  uint64_t    deletedFiles  = 0;
  uint64_t    failedFiles   = 0;
  uint64_t    failedBytes   = 0;
  uint64_t    accessDenied  = 0;
  uint64_t    inUse         = 0;
  uint64_t    pathTooLong   = 0;
  uint64_t    recent        = 0;
  uint64_t    other         = 0;
};

struct JobFailure {
  std::string path;
  std::string categoryId;
  uint32_t    reason    = 0;
  bool        retryable = false;
};

struct JobResult {
  bool        ok       = false;
  bool        canceled = false;
  std::string error;
  uint64_t    freedBytes   = 0;
  uint64_t    deletedFiles = 0;
  uint64_t    failedFiles  = 0;
  bool        failuresTruncated = false;
  std::vector<JobFailure>         failures;
  std::vector<JobCategoryResult>  categories;
};

struct JobProgress {
  std::string categoryId;
  uint32_t    phase = 0;  // 0 measure, 1 delete
  uint64_t    filesDone  = 0;
  uint64_t    filesTotal = 0;
  uint64_t    bytesDone  = 0;
  uint64_t    bytesTotal = 0;
  std::string currentPath;
  uint64_t    elapsedMs  = 0;
};

struct JobRequest {
  std::string              jobId;
  std::vector<std::string> categories;
  uint64_t                 minAgeMs        = 0;
  uint64_t                 protectRecentMs = 15ULL * 60 * 1000;
};

/** Connects, asks CAPS and performs HELLO on a fresh connection. */
ServiceInfo QueryService();

/**
 * Runs one permanent cleanup job on the service. Blocks until MSG_CLEANUP_DONE
 * arrives or the connection fails. `cancelFlag` (optional) makes a helper
 * connection send MSG_CLEANUP_CANCEL once it flips. Returns false only on
 * transport errors; job-level refusals (rejected, busy, hello_required, ...)
 * come back as `out.ok == false` with `out.error` set.
 */
bool RunPermanentJob(const JobRequest& request,
                     const std::function<void(const JobProgress&)>& onProgress,
                     const std::atomic<bool>* cancelFlag,
                     JobResult& out,
                     std::string& transportError);

}  // namespace cleanup_srv
