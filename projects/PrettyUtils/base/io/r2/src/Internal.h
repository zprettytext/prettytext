#pragma once

// ---------------------------------------------------------------------------
// Internal helpers. NOT part of the public API.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "r2/R2Async.h"
#include "r2/R2Client.h"
#include "r2/R2Config.h"
#include "r2/R2Error.h"
#include "r2/R2Types.h"

namespace r2::detail {

struct CaseInsensitiveLess {
    bool operator()(const std::string& a, const std::string& b) const noexcept;
};

using HeaderMap = std::map<std::string, std::string, CaseInsensitiveLess>;

/// A single query parameter. Sub-resources such as `location` or `uploads`
/// have an empty value; SigV4 always renders them as `name=` in the canonical
/// query string, so the URL uses the same form to stay consistent.
struct QueryParam {
    std::string name;
    std::string value;
};

using QueryList = std::vector<QueryParam>;
using HeaderList = std::vector<std::pair<std::string, std::string>>;

// ---------------------------------------------------------------- strings
std::string UriEncode(const std::string& value, bool encodeSlash);
std::string UriDecode(const std::string& value);
std::string ToLowerAscii(std::string value);
std::string TrimAscii(const std::string& value);
bool StartsWith(const std::string& value, const std::string& prefix);
std::string HexEncode(const unsigned char* data, std::size_t len);
std::string SanitizeXml(const std::string& value);
std::string StripQuotes(std::string value);
/// Renders an ETag precondition value: leaves "*" as is and adds the surrounding
/// double quotes when they are missing.
std::string QuoteEtagConstraint(const std::string& value);
std::uint64_t ParseUint64(const std::string& value);

// ---------------------------------------------------------------- hashing
std::string Sha256Hex(const void* data, std::size_t len);
std::string Sha256Hex(const std::string& data);
std::string Sha256HexFile(const std::string& path, bool& ok);
std::string HmacSha256Raw(const std::string& key, const std::string& data);
std::string HmacSha256Hex(const std::string& key, const std::string& data);
std::string Md5Base64(const std::string& data);
std::string Base64Encode(const unsigned char* data, std::size_t len);

/// SHA-256 of the empty string, used for requests without a payload.
extern const char* const kEmptySha256;

// ---------------------------------------------------------------- time
std::string CurrentAmzDate();   // 20240101T120000Z (UTC)
std::string CurrentDateStamp(); // 20240101 (UTC)

// ---------------------------------------------------------------- url
struct ParsedEndpoint {
    std::string scheme = "https";
    std::string host;
    std::string port;
    std::string authority; // host[:port]
    std::string basePath;  // without leading/trailing '/'
};

ParsedEndpoint ParseEndpoint(const std::string& endpoint);
const char* MethodToString(HttpMethod method) noexcept;

// ---------------------------------------------------------------- signing

/// Dialect specific names and behaviour used while signing a request.
struct SigningDialect {
    SignatureVersion version;
    const char* algorithm;              // "AWS4-HMAC-SHA256" / "OSS4-HMAC-SHA256"
    const char* scopeTerminator;        // "aws4_request" / "aliyun_v4_request"
    const char* product;                // "s3" / "oss"
    const char* keyPrefix;              // "AWS4" / "aliyun_v4"
    const char* dateHeader;             // "x-amz-date" / "x-oss-date"
    const char* payloadHashHeader;      // "x-amz-content-sha256" / "x-oss-content-sha256"
    const char* tokenHeader;            // "x-amz-security-token" / "x-oss-security-token"
    const char* metaPrefix;             // "x-amz-meta-" / "x-oss-meta-"
    const char* storageClassHeader;     // "x-amz-storage-class" / "x-oss-storage-class"
    const char* metadataDirectiveHeader;// "x-amz-metadata-directive" / "x-oss-metadata-directive"
    bool signHost;                      // AWS: true, OSS: false
    bool signDefaultHeadersOnly;        // OSS: only content-type/content-md5/x-oss-*
    bool canonicalUriIncludesBucket;    // OSS: always /<bucket>/<key>
    bool unsignedPayloadByDefault;      // OSS: UNSIGNED-PAYLOAD
    bool emptyQueryValueHasEquals;      // AWS: "name=", OSS: "name"
    bool supportsConditionalWrites;     // AWS: true, OSS: no If-Match / If-None-Match
    const char* forbidOverwriteHeader;  // OSS: "x-oss-forbid-overwrite", AWS: nullptr
};

const SigningDialect& GetSigningDialect(SignatureVersion version);

/// OSS default-signed header: content-type, content-md5 or x-oss-*.
bool IsDefaultSignedHeader(const std::string& lowerName);

/// Canonical query string: URI encode + sort by name then value.
std::string BuildCanonicalQuery(const QueryList& query, bool emptyValueHasEquals = true);

/// Signature (`Authorization` header) value for the given dialect.
std::string BuildAuthorizationHeader(SignatureVersion version, const Credentials& credentials,
                                     const std::string& region, const std::string& datetime,
                                     const std::string& method, const std::string& canonicalUri,
                                     const std::string& canonicalQuery,
                                     const HeaderList& canonicalHeaders, const std::string& nameList,
                                     const std::string& payloadHash);

// ---------------------------------------------------------------- requests
/// Builds and signs S3/R2 requests.
class RequestBuilder {
public:
    RequestBuilder(const ClientConfig& config, HttpMethod method);

    RequestBuilder& SetBucket(std::string bucket);
    RequestBuilder& SetKey(std::string key);
    RequestBuilder& AddQuery(std::string name, std::string value);
    /// Adds a sub-resource without a value, e.g. `?location` or `?uploads`.
    RequestBuilder& AddQueryFlag(std::string name);
    RequestBuilder& AddHeader(std::string name, std::string value);
    RequestBuilder& SetBody(std::string body);
    RequestBuilder& SetBodyFile(std::string path, std::uint64_t size);
    RequestBuilder& SetDownloadFile(std::string path);
    RequestBuilder& SetProgress(ProgressCallback progress);
    /// Overrides the payload hash used for signing ("UNSIGNED-PAYLOAD", ...).
    RequestBuilder& SetPayloadHash(std::string hash);
    RequestBuilder& SetSigned(bool sign);
    RequestBuilder& SetPathStyle(bool pathStyle);

    std::string CanonicalUri() const;
    /// Canonical URI actually used for signing (dialect aware).
    std::string SigningUri() const;
    std::string Authority() const;
    std::string FullUrl() const;

    const SigningDialect& Dialect() const { return GetSigningDialect(config_->signatureVersion); }

    /// Signs and produces the transport level request. May read `bodyFile`
    /// in order to compute its SHA-256.
    HttpRequest Build() const;

private:
    std::string PayloadHash() const;

    const ClientConfig* config_;
    HttpMethod method_;
    std::string bucket_;
    std::string key_;
    QueryList query_;
    HeaderMap headers_;
    std::string body_;
    std::string bodyFile_;
    std::uint64_t bodyFileSize_ = 0;
    std::string downloadFile_;
    ProgressCallback progress_;
    std::string payloadHashOverride_;
    bool sign_ = true;
    bool pathStyle_ = false;
};

/// Presigned URL generation (query string signing).
Result<std::string> MakePresignedUrl(const ClientConfig& config, HttpMethod method,
                                     const std::string& bucket, const std::string& key,
                                     const QueryList& query, const HeaderList& extraHeaders,
                                     const std::string& payloadHash, long expiresSeconds,
                                     bool forcePathStyle);

// ---------------------------------------------------------------- transport
HttpResponse SendSync(const HttpRequest& request);
std::string SendAsync(const HttpRequest& request, HttpCallback callback);
HttpResponse SendSyncWithRetry(const ClientConfig& config, const HttpRequest& request);

bool TransportOk(const HttpResponse& response);
/// Converts a failed transport response into an `Error`. `notFound` is used when
/// the service answered 404 without a usable body (HEAD requests carry none),
/// so the caller can disambiguate NoSuchBucket from NoSuchKey.
Error MakeError(const HttpResponse& response, ErrorCode notFound = ErrorCode::NoSuchKey);

// ---------------------------------------------------------------- xml
bool ParseErrorXml(const std::string& xml, std::string& code, std::string& message,
                   std::string& requestId);

Result<ListBucketsResult> ParseListBuckets(const std::string& xml);
Result<ListObjectsResult> ParseListObjects(const std::string& xml);
Result<MultipartUpload> ParseInitiateMultipartUpload(const std::string& xml, const std::string& bucket,
                                                     const std::string& key);
Result<CompleteMultipartUploadResult> ParseCompleteMultipartUpload(const std::string& xml,
                                                                   const std::string& bucket,
                                                                   const std::string& key);
Result<ListPartsResult> ParseListParts(const std::string& xml);
Result<ListMultipartUploadsResult> ParseListMultipartUploads(const std::string& xml);
Result<CopyObjectResult> ParseCopyObjectResult(const std::string& xml);
Result<DeleteObjectsResult> ParseDeleteObjects(const std::string& xml);
Result<std::string> ParseBucketLocation(const std::string& xml);

// ---------------------------------------------------------------- validation
Error ValidateBucket(const std::string& bucket);
Error ValidateKey(const std::string& key);
bool FileSize(const std::string& path, std::uint64_t& size);
bool ReadFileRange(const std::string& path, std::uint64_t offset, std::uint64_t length,
                   std::string& out);

// ---------------------------------------------------------------- options
void ApplyPutOptions(RequestBuilder& builder, const PutObjectOptions& options);
void ApplyGetOptions(RequestBuilder& builder, const GetObjectOptions& options);
ObjectInfo ObjectInfoFromHeaders(const std::map<std::string, std::string>& headers);

// ---------------------------------------------------------------- execution
/// Runs a request synchronously (with retries) and parses the response.
template <typename T>
Result<T> ExecuteSync(const ClientConfig& config, const HttpRequest& request,
                      std::function<Result<T>(const HttpResponse&)> parser,
                      ErrorCode notFound = ErrorCode::NoSuchKey) {
    const HttpResponse response = SendSyncWithRetry(config, request);
    if (!TransportOk(response)) 
        return MakeError(response, notFound);
    return parser(response);
}

/// Retrying async operation. One instance per dispatched request.
template <typename T>
class AsyncOperation : public std::enable_shared_from_this<AsyncOperation<T>> {
public:
    ClientConfig config;
    HttpRequest request;
    std::function<Result<T>(const HttpResponse&)> parser;
    AsyncCallback<T> callback;
    std::string requestId;
    int attempt = 0;
    ErrorCode notFound = ErrorCode::NoSuchKey;

    void Start() {
        auto self = this->shared_from_this();
        requestId = SendAsync(request, [self](const HttpResponse& response) {
            self->Handle(response);
        });
    }

private:
    void Handle(const HttpResponse& response) {
        if (TransportOk(response)) {
            if (callback) callback(parser(response));
            return;
        }
        Error error = MakeError(response, notFound);
        if (IsRetryable(error.code) && attempt < config.maxRetries) {
            ++attempt;
            Start();
            return;
        }
        if (callback) callback(Result<T>(std::move(error)));
    }
};

/// Dispatches `request` asynchronously, retrying transient failures.
/// Returns the id of the first attempt (usable with R2Client::Cancel).
template <typename T>
std::string ExecuteAsync(const ClientConfig& config, HttpRequest request,
                         std::function<Result<T>(const HttpResponse&)> parser,
                         AsyncCallback<T> callback,
                         ErrorCode notFound = ErrorCode::NoSuchKey) {
    auto operation = std::make_shared<AsyncOperation<T>>();
    operation->config = config;
    operation->request = std::move(request);
    operation->parser = std::move(parser);
    operation->callback = std::move(callback);
    operation->notFound = notFound;
    operation->Start();
    return operation->requestId;
}

} // namespace r2::detail
