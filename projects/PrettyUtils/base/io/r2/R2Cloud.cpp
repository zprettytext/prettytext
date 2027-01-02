#include "R2Cloud.h"

#include <openssl/evp.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>

#include "PrettyUtils/base/io/PrettyUtilsDb.h"
#include "r2/R2Client.h"

namespace PrettyUtil {

  namespace {

    // UTF-8 -> native path so non-ASCII names open correctly on Windows.
    std::filesystem::path Utf8ToPath(const std::string& utf8) {
      return std::filesystem::path(
          std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
    }

    // Lower-case MD5 hex of a file. R2 returns the plain MD5 of the payload as
    // the ETag for a single PUT, which is what UploadEx() uses, so local hashes
    // and remote ETags are comparable.
    std::string Md5HexFile(const std::string& filePath) {
      std::ifstream in(Utf8ToPath(filePath), std::ios::binary);
      if (!in.is_open()) return {};

      EVP_MD_CTX* ctx = EVP_MD_CTX_new();
      if (!ctx) return {};
      if (EVP_DigestInit_ex(ctx, EVP_md5(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        return {};
      }

      char buffer[64 * 1024];
      while (in) {
        in.read(buffer, sizeof(buffer));
        const std::streamsize got = in.gcount();
        if (got > 0) {
          EVP_DigestUpdate(ctx, buffer, static_cast<std::size_t>(got));
        }
      }

      unsigned char digest[EVP_MAX_MD_SIZE];
      unsigned int length = 0;
      EVP_DigestFinal_ex(ctx, digest, &length);
      EVP_MD_CTX_free(ctx);

      static const char* kHex = "0123456789abcdef";
      std::string hex;
      hex.reserve(static_cast<std::size_t>(length) * 2);
      for (unsigned int i = 0; i < length; ++i) {
        hex.push_back(kHex[digest[i] >> 4]);
        hex.push_back(kHex[digest[i] & 0x0f]);
      }
      return hex;
    }

  }  // namespace

  struct R2Cloud::Impl {
    R2CloudConfig config;
    r2::R2Client  client;
    bool          initialized = false;
  };

  R2Cloud::R2Cloud() : _impl(new Impl()) {}

  R2Cloud::~R2Cloud() = default;

  void R2Cloud::SetConfig(const R2CloudConfig& config) {
    _impl->config = config;
  }

  bool R2Cloud::LoadConfigFromDb() {
    auto& db = PrettyUtilsDb::Singleton();

    std::string raw;
    if (!db.GetProperty("cloud.r2", raw) || raw.empty()) return false;

    const nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) return false;

    const auto readString = [&parsed](const char* key) -> std::string {
      if (!parsed.contains(key) || !parsed[key].is_string()) return {};
      return parsed[key].get<std::string>();
    };

    _impl->config.endpoint        = readString("endpoint");
    _impl->config.region          = readString("region");
    _impl->config.accessKeyId     = readString("accessKeyId");
    _impl->config.secretAccessKey = readString("secretAccessKey");
    _impl->config.sessionToken    = readString("sessionToken");
    _impl->config.bucket          = readString("bucket");
    _impl->config.signature       = readString("signature");
    if (parsed.contains("usePathStyle") && parsed["usePathStyle"].is_boolean()) {
      _impl->config.usePathStyle = parsed["usePathStyle"].get<bool>();
    }

    return !_impl->config.endpoint.empty() && !_impl->config.bucket.empty();
  }

  void R2Cloud::Init() {
    // Init() is called during startup, so an incomplete or invalid configuration
    // must leave the backend unusable instead of throwing.
    if (_impl->config.endpoint.empty() || _impl->config.bucket.empty()) {
      _impl->initialized = false;
      return;
    }

    r2::ClientConfig cfg;
    cfg.endpoint = _impl->config.endpoint;
    cfg.region = _impl->config.region.empty() ? "auto" : _impl->config.region;
    cfg.credentials.accessKeyId = _impl->config.accessKeyId;
    cfg.credentials.secretAccessKey = _impl->config.secretAccessKey;
    cfg.credentials.sessionToken = _impl->config.sessionToken;
    cfg.usePathStyle = _impl->config.usePathStyle;
    cfg.maxRetries = _impl->config.maxRetries;
    // "oss"/"aliyun" selects the Aliyun OSS V4 dialect, anything else is AWS SigV4.
    cfg.signatureVersion = (_impl->config.signature == "oss" ||
                            _impl->config.signature == "aliyun")
                               ? r2::SignatureVersion::AliyunOssV4
                               : r2::SignatureVersion::AwsV4;

    try {
      _impl->client.SetConfig(std::move(cfg));
      _impl->initialized = true;
    } catch (...) {
      _impl->initialized = false;
    }
  }

  bool R2Cloud::ListBuckets(const std::string& path, std::map<std::string, CloudFile>& out) {
    if (!_impl->initialized) return false;
    out.clear();

    r2::ListObjectsRequest request;
    request.bucket = _impl->config.bucket;
    request.prefix = path;
    request.maxKeys = 1000;
    request.useV2 = true;

    std::string token;
    do {
      if (!token.empty()) request.continuationToken = token;
      auto result = _impl->client.ListObjects(request);
      if (!result) return false;

      for (const auto& object : result.value().objects) {
        CloudFile file;
        file.path = object.key;
        file.hash = object.etag;
        file.fsize = static_cast<int64_t>(object.size);
        file.putTime = Iso8601ToTicks(object.lastModified);
        out[file.path] = file;
      }
      token = result.value().nextContinuationToken;
    } while (!token.empty());

    return true;
  }

  std::string R2Cloud::GetFileHash(const std::string& filePath) {
    return Md5HexFile(filePath);
  }

  bool R2Cloud::Delete(const std::string& path, const std::string& ifMatch) {
    if (!_impl->initialized) return false;

    if (!path.empty() && path.back() == '/') {
      std::map<std::string, CloudFile> files;
      if (ListBuckets(path, files)) {
        std::vector<std::string> keys;
        keys.reserve(files.size());
        for (const auto& item : files) keys.push_back(item.first);

        for (std::size_t i = 0; i < keys.size(); i += 1000) {
          const std::size_t end = std::min<std::size_t>(i + 1000, keys.size());
          std::vector<std::string> batch(keys.begin() + i, keys.begin() + end);
          auto result = _impl->client.DeleteObjects(_impl->config.bucket, batch);
          if (!result) return false;
        }
      }
    }

    auto result = _impl->client.DeleteObject(_impl->config.bucket, path, ifMatch);
    return result.ok();
  }

  bool R2Cloud::Download(const std::string& objPath, const std::string& localPath) {
    if (!_impl->initialized) return false;
    auto result = _impl->client.GetObjectToFile(_impl->config.bucket, objPath, localPath);
    return result.ok();
  }

  ICloudObjectStorage::CommitStatus R2Cloud::UploadEx(const std::string& path, const std::string& name,
                                                      const std::string& ifMatch,
                                                      const std::string& ifNoneMatch,
                                                      std::string& outEtag) {
    if (!_impl->initialized) return CommitStatus::Failed;
    if (!name.empty() && name.find(".bak") != std::string::npos) return CommitStatus::Failed;

    // Directories are implied by the file keys, so they are not stored.
    if (name.empty() || name.back() == '/') return CommitStatus::Ok;

    r2::PutObjectOptions options;
    options.contentType = "application/octet-stream";
    options.ifMatch     = ifMatch;
    options.ifNoneMatch = ifNoneMatch;

    auto result = _impl->client.PutObjectFromFile(_impl->config.bucket, name, path, options);
    if (!result) {
      if (result.error().code == r2::ErrorCode::PreconditionFailed) {
        return CommitStatus::Conflict;
      }
      return CommitStatus::Failed;
    }
    outEtag = result.value().etag;
    return CommitStatus::Ok;
  }

  bool R2Cloud::Head(const std::string& objPath, CloudFile& out) {
    if (!_impl->initialized) return false;

    auto result = _impl->client.HeadObject(_impl->config.bucket, objPath);
    if (!result) return false;

    const r2::ObjectInfo& info = result.value();
    out.path    = objPath;
    out.hash    = info.etag;
    out.fsize   = static_cast<int64_t>(info.size);
    out.putTime = Iso8601ToTicks(info.lastModified);
    return true;
  }

  ICloudObjectStorage::ObjectProbe R2Cloud::Probe(const std::string& objPath) {
    if (!_impl->initialized) return ObjectProbe::Error;

    auto result = _impl->client.HeadObject(_impl->config.bucket, objPath);
    if (result) return ObjectProbe::Exists;

    // Only a "no such key" answer means the object is really gone; a timeout,
    // an access error or a missing bucket must not be mistaken for a deletion.
    return result.error().code == r2::ErrorCode::NoSuchKey ? ObjectProbe::NotFound
                                                           : ObjectProbe::Error;
  }

  bool R2Cloud::IsDeleted(const std::string& objPath, int64_t& deleteTime) {
    // R2 has no object versioning, so there is no delete marker to consult; the
    // sync confirms a deletion with Probe() instead.
    (void)objPath;
    (void)deleteTime;
    return false;
  }

}  // namespace PrettyUtil
