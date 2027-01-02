#include "Internal.h"

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "r2/R2Client.h"

namespace r2 {
namespace {


// ---------------------------------------------------------------- builders

void BuildListObjectsQuery(const ListObjectsRequest& request, detail::RequestBuilder& builder) {
    builder.SetBucket(request.bucket);
    if (request.useV2) builder.AddQuery("list-type", "2");
    if (!request.prefix.empty()) builder.AddQuery("prefix", request.prefix);
    if (!request.delimiter.empty()) builder.AddQuery("delimiter", request.delimiter);
    if (request.maxKeys > 0) builder.AddQuery("max-keys", std::to_string(request.maxKeys));
    if (!request.encodingType.empty()) builder.AddQuery("encoding-type", request.encodingType);
    if (request.useV2) {
        if (!request.continuationToken.empty()) {
            builder.AddQuery("continuation-token", request.continuationToken);
        }
        if (!request.startAfter.empty()) builder.AddQuery("start-after", request.startAfter);
    } else {
        if (!request.marker.empty()) builder.AddQuery("marker", request.marker);
    }
}

HttpRequest BuildListObjectsRequest(const ClientConfig& config, const ListObjectsRequest& request) {
    detail::RequestBuilder builder(config, HttpMethod::Get);
    BuildListObjectsQuery(request, builder);
    return builder.Build();
}

HttpRequest BuildPutObjectRequest(const ClientConfig& config, const std::string& bucket,
                                  const std::string& key, const std::string& body,
                                  const PutObjectOptions& options) {
    detail::RequestBuilder builder(config, HttpMethod::Put);
    builder.SetBucket(bucket).SetKey(key).SetBody(body);
    detail::ApplyPutOptions(builder, options);
    return builder.Build();
}

HttpRequest BuildPutObjectFileRequest(const ClientConfig& config, const std::string& bucket,
                                      const std::string& key, const std::string& filePath,
                                      std::uint64_t fileSize, const PutObjectOptions& options) {
    detail::RequestBuilder builder(config, HttpMethod::Put);
    builder.SetBucket(bucket).SetKey(key).SetBodyFile(filePath, fileSize);
    detail::ApplyPutOptions(builder, options);
    return builder.Build();
}

HttpRequest BuildGetObjectRequest(const ClientConfig& config, const std::string& bucket,
                                  const std::string& key, const GetObjectOptions& options) {
    detail::RequestBuilder builder(config, HttpMethod::Get);
    builder.SetBucket(bucket).SetKey(key);
    detail::ApplyGetOptions(builder, options);
    return builder.Build();
}

HttpRequest BuildGetObjectToFileRequest(const ClientConfig& config, const std::string& bucket,
                                        const std::string& key, const std::string& filePath,
                                        const GetObjectOptions& options) {
    detail::RequestBuilder builder(config, HttpMethod::Get);
    builder.SetBucket(bucket).SetKey(key).SetDownloadFile(filePath);
    detail::ApplyGetOptions(builder, options);
    return builder.Build();
}

HttpRequest BuildDeleteObjectsRequest(const ClientConfig& config, const std::string& bucket,
                                      const std::vector<std::string>& keys) {
    std::string xml = "<Delete>";
    for (const std::string& key : keys) {
        xml += "<Object><Key>";
        xml += detail::SanitizeXml(key);
        xml += "</Key></Object>";
    }
    xml += "</Delete>";

    detail::RequestBuilder builder(config, HttpMethod::Post);
    builder.SetBucket(bucket).AddQueryFlag("delete").SetBody(xml);
    builder.AddHeader("Content-Type", "application/xml");
    builder.AddHeader("Content-MD5", detail::Md5Base64(xml));
    return builder.Build();
}

// ---------------------------------------------------------------- parsers

Result<PutObjectResult> ParsePutObject(const HttpResponse& response) {
    PutObjectResult out;
    const auto etag = response.headers.find("etag");
    if (etag != response.headers.end()) out.etag = detail::StripQuotes(etag->second);
    const auto version = response.headers.find("x-amz-version-id");
    if (version != response.headers.end()) out.versionId = version->second;
    else {
        const auto ossVersion = response.headers.find("x-oss-version-id");
        if (ossVersion != response.headers.end()) out.versionId = ossVersion->second;
    }
    return out;
}

Result<ObjectBody> ParseGetObject(const HttpResponse& response) {
    ObjectBody out;
    out.data = response.body;
    const auto etag = response.headers.find("etag");
    if (etag != response.headers.end()) out.etag = detail::StripQuotes(etag->second);
    const auto type = response.headers.find("content-type");
    if (type != response.headers.end()) out.contentType = type->second;
    const auto modified = response.headers.find("last-modified");
    if (modified != response.headers.end()) out.lastModified = modified->second;
    auto version = response.headers.find("x-amz-version-id");
    if (version == response.headers.end()) version = response.headers.find("x-oss-version-id");
    if (version != response.headers.end()) out.versionId = version->second;
    const auto range = response.headers.find("content-range");
    if (range != response.headers.end()) out.contentRange = range->second;
    const auto length = response.headers.find("content-length");
    if (length != response.headers.end()) out.contentLength = detail::ParseUint64(length->second);
    out.headers = response.headers;

    constexpr std::size_t kMetaPrefixLen = 11; // "x-amz-meta-" / "x-oss-meta-"
    for (const auto& header : response.headers) {
        if (detail::StartsWith(header.first, "x-amz-meta-") ||
            detail::StartsWith(header.first, "x-oss-meta-")) {
            out.metadata[header.first.substr(kMetaPrefixLen)] = header.second;
        }
    }
    return out;
}

Result<ObjectInfo> ParseHeadObject(const HttpResponse& response) {
    return detail::ObjectInfoFromHeaders(response.headers);
}

Result<void> ParseEmpty(const HttpResponse&) { return Result<void>(); }

void RemoveFileQuietly(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(path), ec);
}

} // namespace

// ---------------------------------------------------------------- put

Result<PutObjectResult> R2Client::PutObject(const std::string& bucket, const std::string& key,
                                            const std::string& body,
                                            const PutObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;
    return detail::ExecuteSync<PutObjectResult>(
        config(), BuildPutObjectRequest(config(), bucket, key, body, options),
        ParsePutObject);
}

std::string R2Client::PutObjectAsync(const std::string& bucket, const std::string& key,
                                     const std::string& body, const PutObjectOptions& options,
                                     AsyncCallback<PutObjectResult> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<PutObjectResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<PutObjectResult>(error));
        return {};
    }
    return detail::ExecuteAsync<PutObjectResult>(
        config(), BuildPutObjectRequest(config(), bucket, key, body, options),
        ParsePutObject, std::move(cb));
}

Result<PutObjectResult> R2Client::PutObjectFromFile(const std::string& bucket,
                                                    const std::string& key,
                                                    const std::string& filePath,
                                                    const PutObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    std::uint64_t size = 0;
    if (!detail::FileSize(filePath, size)) {
        return Error(ErrorCode::IoError, "cannot open file: " + filePath);
    }
    return detail::ExecuteSync<PutObjectResult>(
        config(),
        BuildPutObjectFileRequest(config(), bucket, key, filePath, size, options),
        ParsePutObject);
}

std::string R2Client::PutObjectFromFileAsync(const std::string& bucket, const std::string& key,
                                             const std::string& filePath,
                                             const PutObjectOptions& options,
                                             AsyncCallback<PutObjectResult> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<PutObjectResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<PutObjectResult>(error));
        return {};
    }
    std::uint64_t size = 0;
    if (!detail::FileSize(filePath, size)) {
        cb(Result<PutObjectResult>(Error(ErrorCode::IoError, "cannot open file: " + filePath)));
        return {};
    }
    return detail::ExecuteAsync<PutObjectResult>(
        config(),
        BuildPutObjectFileRequest(config(), bucket, key, filePath, size, options),
        ParsePutObject, std::move(cb));
}

// ---------------------------------------------------------------- get

Result<ObjectBody> R2Client::GetObject(const std::string& bucket, const std::string& key,
                                       const GetObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;
    return detail::ExecuteSync<ObjectBody>(
        config(), BuildGetObjectRequest(config(), bucket, key, options), ParseGetObject);
}

std::string R2Client::GetObjectAsync(const std::string& bucket, const std::string& key,
                                     const GetObjectOptions& options,
                                     AsyncCallback<ObjectBody> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<ObjectBody>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<ObjectBody>(error));
        return {};
    }
    return detail::ExecuteAsync<ObjectBody>(
        config(), BuildGetObjectRequest(config(), bucket, key, options), ParseGetObject,
        std::move(cb));
}

Result<void> R2Client::GetObjectToFile(const std::string& bucket, const std::string& key,
                                       const std::string& filePath,
                                       const GetObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    const Result<void> result = detail::ExecuteSync<void>(
        config(), BuildGetObjectToFileRequest(config(), bucket, key, filePath, options),
        ParseEmpty);
    if (!result.ok()) RemoveFileQuietly(filePath);
    return result;
}

std::string R2Client::GetObjectToFileAsync(const std::string& bucket, const std::string& key,
                                           const std::string& filePath,
                                           const GetObjectOptions& options, AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }

    AsyncCallback<void> wrapped = [cb, filePath](const Result<void>& result) {
        if (!result.ok()) RemoveFileQuietly(filePath);
        if (cb) cb(result);
    };
    return detail::ExecuteAsync<void>(
        config(), BuildGetObjectToFileRequest(config(), bucket, key, filePath, options),
        ParseEmpty, std::move(wrapped));
}

Result<ObjectInfo> R2Client::HeadObject(const std::string& bucket, const std::string& key,
                                        const std::string& versionId) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    detail::RequestBuilder builder(config(), HttpMethod::Head);
    builder.SetBucket(bucket).SetKey(key);
    if (!versionId.empty()) builder.AddQuery("versionId", versionId);
    return detail::ExecuteSync<ObjectInfo>(config(), builder.Build(), ParseHeadObject);
}

std::string R2Client::HeadObjectAsync(const std::string& bucket, const std::string& key,
                                      const std::string& versionId, AsyncCallback<ObjectInfo> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<ObjectInfo>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<ObjectInfo>(error));
        return {};
    }

    detail::RequestBuilder builder(config(), HttpMethod::Head);
    builder.SetBucket(bucket).SetKey(key);
    if (!versionId.empty()) builder.AddQuery("versionId", versionId);
    return detail::ExecuteAsync<ObjectInfo>(config(), builder.Build(), ParseHeadObject,
                                            std::move(cb));
}

// ---------------------------------------------------------------- delete

Result<void> R2Client::DeleteObject(const std::string& bucket, const std::string& key,
                                    const std::string& ifMatch) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    detail::RequestBuilder builder(config(), HttpMethod::Delete);
    builder.SetBucket(bucket).SetKey(key);
    // OSS implements no If-Match on DeleteObject; there the caller's version comparison
    // (and the delete marker the provider leaves behind) is what makes it verifiable.
    if (!ifMatch.empty() && builder.Dialect().supportsConditionalWrites) {
        builder.AddHeader("If-Match", detail::QuoteEtagConstraint(ifMatch));
    }
    return detail::ExecuteSync<void>(config(), builder.Build(), ParseEmpty);
}

std::string R2Client::DeleteObjectAsync(const std::string& bucket, const std::string& key,
                                        AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }

    detail::RequestBuilder builder(config(), HttpMethod::Delete);
    builder.SetBucket(bucket).SetKey(key);
    return detail::ExecuteAsync<void>(config(), builder.Build(), ParseEmpty, std::move(cb));
}

Result<DeleteObjectsResult> R2Client::DeleteObjects(const std::string& bucket,
                                                    const std::vector<std::string>& keys) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (keys.empty()) return DeleteObjectsResult{};
    return detail::ExecuteSync<DeleteObjectsResult>(
        config(), BuildDeleteObjectsRequest(config(), bucket, keys),
        [](const HttpResponse& response) { return detail::ParseDeleteObjects(response.body); });
}

std::string R2Client::DeleteObjectsAsync(const std::string& bucket,
                                         const std::vector<std::string>& keys,
                                         AsyncCallback<DeleteObjectsResult> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<DeleteObjectsResult>(error));
        return {};
    }
    if (keys.empty()) {
        cb(Result<DeleteObjectsResult>(DeleteObjectsResult{}));
        return {};
    }
    return detail::ExecuteAsync<DeleteObjectsResult>(
        config(), BuildDeleteObjectsRequest(config(), bucket, keys),
        [](const HttpResponse& response) { return detail::ParseDeleteObjects(response.body); },
        std::move(cb));
}

// ---------------------------------------------------------------- copy

Result<CopyObjectResult> R2Client::CopyObject(const std::string& sourceBucket,
                                              const std::string& sourceKey,
                                              const std::string& destBucket,
                                              const std::string& destKey,
                                              const CopyObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(sourceBucket); !error.ok()) return error;
    if (const Error error = detail::ValidateBucket(destBucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(sourceKey); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(destKey); !error.ok()) return error;

    const bool oss = config().signatureVersion == SignatureVersion::AliyunOssV4;

    detail::RequestBuilder builder(config(), HttpMethod::Put);
    builder.SetBucket(destBucket).SetKey(destKey);
    builder.AddHeader(oss ? "x-oss-copy-source" : "x-amz-copy-source",
                      "/" + sourceBucket + "/" + detail::UriEncode(sourceKey, false));
    const char* directiveHeader = oss ? "x-oss-metadata-directive" : "x-amz-metadata-directive";
    if (!options.metadataDirective.empty()) {
        builder.AddHeader(directiveHeader, options.metadataDirective);
    } else if (!options.metadata.empty()) {
        builder.AddHeader(directiveHeader, "REPLACE");
    }
    if (!options.contentType.empty()) builder.AddHeader("Content-Type", options.contentType);
    if (!options.cacheControl.empty()) builder.AddHeader("Cache-Control", options.cacheControl);
    if (!options.contentDisposition.empty()) {
        builder.AddHeader("Content-Disposition", options.contentDisposition);
    }
    for (const auto& item : options.metadata) {
        builder.AddHeader(std::string(builder.Dialect().metaPrefix) + item.first, item.second);
    }
    return detail::ExecuteSync<CopyObjectResult>(
        config(), builder.Build(),
        [](const HttpResponse& response) { return detail::ParseCopyObjectResult(response.body); });
}

std::string R2Client::CopyObjectAsync(const std::string& sourceBucket, const std::string& sourceKey,
                                      const std::string& destBucket, const std::string& destKey,
                                      const CopyObjectOptions& options,
                                      AsyncCallback<CopyObjectResult> cb) {
    if (const Error error = detail::ValidateBucket(sourceBucket); !error.ok()) {
        cb(Result<CopyObjectResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateBucket(destBucket); !error.ok()) {
        cb(Result<CopyObjectResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(sourceKey); !error.ok()) {
        cb(Result<CopyObjectResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(destKey); !error.ok()) {
        cb(Result<CopyObjectResult>(error));
        return {};
    }

    const bool oss = config().signatureVersion == SignatureVersion::AliyunOssV4;

    detail::RequestBuilder builder(config(), HttpMethod::Put);
    builder.SetBucket(destBucket).SetKey(destKey);
    builder.AddHeader(oss ? "x-oss-copy-source" : "x-amz-copy-source",
                      "/" + sourceBucket + "/" + detail::UriEncode(sourceKey, false));
    const char* directiveHeader = oss ? "x-oss-metadata-directive" : "x-amz-metadata-directive";
    if (!options.metadataDirective.empty()) {
        builder.AddHeader(directiveHeader, options.metadataDirective);
    } else if (!options.metadata.empty()) {
        builder.AddHeader(directiveHeader, "REPLACE");
    }
    if (!options.contentType.empty()) builder.AddHeader("Content-Type", options.contentType);
    if (!options.cacheControl.empty()) builder.AddHeader("Cache-Control", options.cacheControl);
    if (!options.contentDisposition.empty()) {
        builder.AddHeader("Content-Disposition", options.contentDisposition);
    }
    for (const auto& item : options.metadata) {
        builder.AddHeader(std::string(builder.Dialect().metaPrefix) + item.first, item.second);
    }
    return detail::ExecuteAsync<CopyObjectResult>(
        config(), builder.Build(),
        [](const HttpResponse& response) { return detail::ParseCopyObjectResult(response.body); },
        std::move(cb));
}

// ---------------------------------------------------------------- list

Result<ListObjectsResult> R2Client::ListObjects(const ListObjectsRequest& request) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) return error;
    return detail::ExecuteSync<ListObjectsResult>(
        config(), BuildListObjectsRequest(config(), request),
        [](const HttpResponse& response) { return detail::ParseListObjects(response.body); });
}

std::string R2Client::ListObjectsAsync(const ListObjectsRequest& request,
                                       AsyncCallback<ListObjectsResult> cb) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) {
        cb(Result<ListObjectsResult>(error));
        return {};
    }
    return detail::ExecuteAsync<ListObjectsResult>(
        config(), BuildListObjectsRequest(config(), request),
        [](const HttpResponse& response) { return detail::ParseListObjects(response.body); },
        std::move(cb));
}

} // namespace r2
