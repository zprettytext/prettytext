#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "r2/R2Export.h"

namespace r2 {

/// Static credentials. R2 uses the same scheme as AWS S3.
struct R2_API Credentials {
    std::string accessKeyId;
    std::string secretAccessKey;
    /// Optional STS / temporary credential token (x-amz-security-token).
    std::string sessionToken;

    bool empty() const noexcept { return accessKeyId.empty() || secretAccessKey.empty(); }
};

/// HTTP transport related settings.
struct R2_API NetworkOptions {
    /// Proxy URL, e.g. "http://127.0.0.1:7890" or "socks5://127.0.0.1:1080".
    std::string proxy;
    std::string proxyUsername;
    std::string proxyPassword;

    /// Custom CA bundle (PEM file). Empty -> libcurl / system default.
    std::string caBundlePath;
    /// Custom CA directory. Empty -> libcurl / system default.
    std::string caPath;
    /// Set to false to disable certificate verification (NOT recommended).
    bool verifySsl = true;

    /// Extra entries for libcurl's resolve cache, each "HOST:PORT:ADDRESS",
    /// e.g. "my-bucket.example.com:443:203.0.113.10". Equivalent to curl's
    /// --resolve. Useful for pinning an endpoint to an IP or for tests.
    std::vector<std::string> resolveEntries;

    /// Connection establishment timeout in milliseconds (0 = libcurl default).
    long connectTimeoutMs = 10000;
    /// Whole request timeout in milliseconds. 0 = no limit.
    long requestTimeoutMs = 0;
    /// Dump request/response traffic to stderr (libcurl verbose).
    bool verbose = false;
};

/// Request signing dialect.
///
/// Aliyun OSS implements its own V4 variant, which differs from AWS SigV4 in the
/// algorithm name, the signed header prefix (x-oss-* vs x-amz-*), the signing key
/// derivation, the canonical URI and the query string rendering.
enum class SignatureVersion {
    /// AWS Signature Version 4: S3, Cloudflare R2, MinIO, Ceph, ...
    AwsV4,
    /// Aliyun OSS Signature Version 4 (OSS4-HMAC-SHA256).
    AliyunOssV4,
};

/// Client configuration.
struct R2_API ClientConfig {
    /// Required. Either the plain endpoint host or a full URL, e.g.
    ///   "https://<accountid>.r2.cloudflarestorage.com"
    ///   "<accountid>.r2.cloudflarestorage.com"
    ///   "http://127.0.0.1:9000"              (MinIO / local testing)
    std::string endpoint;

    /// Signing region. Cloudflare R2 expects "auto"; AWS S3 and Aliyun OSS use
    /// their real region, e.g. "us-east-1" or "cn-hangzhou".
    std::string region = "auto";

    /// Signing dialect.
    SignatureVersion signatureVersion = SignatureVersion::AwsV4;

    Credentials credentials;

    /// true  -> https://host/bucket/key            (MinIO, AWS force-path-style)
    /// false -> https://bucket.host/key            (virtual hosted style)
    bool usePathStyle = false;

    NetworkOptions network;

    /// Retries for transient failures (connection reset, 5xx, 429). 0 disables.
    int maxRetries = 2;
    /// Base delay for the exponential backoff, in milliseconds.
    long retryBaseDelayMs = 200;
    /// Upper bound for a single retry delay.
    long retryMaxDelayMs = 5000;

    /// Files larger than this are uploaded with the multipart API by UploadFile().
    std::uint64_t multipartThreshold = 64ull * 1024 * 1024;
    /// Default multipart part size (min 5 MiB, max 5 GiB).
    std::uint64_t multipartPartSize = 16ull * 1024 * 1024;
    /// Maximum number of parts uploaded concurrently by UploadFile().
    int multipartConcurrency = 4;

    /// Value sent in the User-Agent header.
    std::string userAgent = "r2-cpp-sdk/1.0.0";
};

} // namespace r2
