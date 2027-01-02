#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>

#include "PrettyUtils/PrettyUtilsDefine.h"

namespace PrettyUtil {

  // One entry in a remote object listing. `hash` is the object ETag (without
  // quotes) and `putTime` is in 100ns ticks since the Unix epoch, matching the
  // values the notebook sync compares against.
  struct CloudFile {
    std::string path;
    std::string hash;
    int64_t     fsize = 0;
    int64_t     putTime = 0;
  };

  // ISO-8601 "2024-01-02T03:04:05.000Z" -> 100ns ticks since the Unix epoch.
  // Returns 0 when the value cannot be parsed.
  inline int64_t Iso8601ToTicks(const std::string& value) {
    if (value.size() < 19) return 0;
    std::tm tm{};
    tm.tm_year = std::atoi(value.substr(0, 4).c_str()) - 1900;
    tm.tm_mon  = std::atoi(value.substr(5, 2).c_str()) - 1;
    tm.tm_mday = std::atoi(value.substr(8, 2).c_str());
    tm.tm_hour = std::atoi(value.substr(11, 2).c_str());
    tm.tm_min  = std::atoi(value.substr(14, 2).c_str());
    tm.tm_sec  = std::atoi(value.substr(17, 2).c_str());
    const std::time_t seconds = _mkgmtime(&tm);
    if (seconds <= 0) return 0;
    return static_cast<int64_t>(seconds) * 10000000LL;
  }

  // Object storage backend interface. Implemented by R2Cloud.
  class PRETTYTEXT_CLASS ICloudObjectStorage
  {
  public:
    virtual ~ICloudObjectStorage() {}

    virtual void Init() = 0;
    // Lists objects under `path` (object key prefix); keys are relative to the bucket.
    virtual bool ListBuckets(const std::string& path, std::map<std::string, CloudFile>& out) = 0;
    // Content hash that must match the object ETag produced by UploadEx (single PUT).
    virtual std::string GetFileHash(const std::string& filePath) = 0;
    virtual bool Delete(const std::string& path, const std::string& ifMatch = {}) = 0;
    virtual bool Download(const std::string& objPath, const std::string& localPath) = 0;

    // Returns true when the object exists and fills `out` (etag/size; putTime is
    // best effort and may stay 0). Returns false when it does not exist.
    virtual bool Head(const std::string& objPath, CloudFile& out) = 0;

    // Three-way existence check. Head() alone cannot tell "the object is gone"
    // from "the server could not answer", and callers must only act on a positive
    // NotFound: a transient failure must never be read as a remote deletion.
    // The default is deliberately conservative; backends that can distinguish a
    // 404 from a transport/authorization error should override it.
    enum class ObjectProbe { Exists, NotFound, Error };
    virtual ObjectProbe Probe(const std::string& objPath)
    {
      CloudFile out;
      return Head(objPath, out) ? ObjectProbe::Exists : ObjectProbe::Error;
    }

    // Confirms that the current version of `objPath` is "deleted" (for example a
    // latest delete marker on a versioned OSS bucket). Returns true and fills
    // `deleteTime` (100ns ticks) when confirmed, false when it cannot be confirmed.
    virtual bool IsDeleted(const std::string& objPath, int64_t& deleteTime) = 0;

    enum class CommitStatus { Ok, Conflict, Failed };

    // Write with optional preconditions. Empty `ifMatch` means "no check";
    // `ifNoneMatch` may be "*" for "only when it does not exist yet".
    // On success `outEtag` receives the ETag of the stored object.
    virtual CommitStatus UploadEx(const std::string& path, const std::string& name,
                                  const std::string& ifMatch, const std::string& ifNoneMatch,
                                  std::string& outEtag) = 0;
  };

}  // namespace PrettyUtil
