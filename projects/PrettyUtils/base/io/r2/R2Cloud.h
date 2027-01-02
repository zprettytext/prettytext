#pragma once

#include <memory>
#include <string>

#include "PrettyUtils/PrettyUtilsDefine.h"
#include "PrettyUtils/base/io/CloudStorage.h"

namespace PrettyUtil {

  struct R2CloudConfig {
    std::string endpoint;            // https://<account>.r2.cloudflarestorage.com
    std::string region = "auto";     // R2 uses "auto"; OSS/S3 use the real region
    std::string accessKeyId;
    std::string secretAccessKey;
    std::string sessionToken;
    std::string bucket;
    // "s3" -> AWS SigV4 (R2/S3/MinIO), "oss" -> Aliyun OSS V4.
    std::string signature = "s3";
    bool        usePathStyle = false;
    int         maxRetries = 2;
  };

  // Cloudflare R2 / S3 compatible backend for ICloudObjectStorage.
  // Keys keep the notebook-relative layout (no prefix is added).
  class PRETTYTEXT_CLASS R2Cloud : public ICloudObjectStorage
  {
  public:
    R2Cloud();
    ~R2Cloud() override;

    void SetConfig(const R2CloudConfig& config);
    // Loads the configuration from prettyutils.db3 (cloud.r2.* keys).
    bool LoadConfigFromDb();

    void Init() override;
    bool ListBuckets(const std::string& path, std::map<std::string, CloudFile>& out) override;
    std::string GetFileHash(const std::string& filePath) override;
    bool Delete(const std::string& path, const std::string& ifMatch = {}) override;
    bool Download(const std::string& objPath, const std::string& localPath) override;
    bool Head(const std::string& objPath, CloudFile& out) override;
    ObjectProbe Probe(const std::string& objPath) override;
    bool IsDeleted(const std::string& objPath, int64_t& deleteTime) override;
    CommitStatus UploadEx(const std::string& path, const std::string& name,
                          const std::string& ifMatch, const std::string& ifNoneMatch,
                          std::string& outEtag) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
  };

}  // namespace PrettyUtil
