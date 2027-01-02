#include "Internal.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace r2::detail {

Error ValidateBucket(const std::string& bucket) {
    if (bucket.empty()) {
        return Error(ErrorCode::InvalidArgument, "bucket name must not be empty");
    }
    if (bucket.size() > 255) {
        return Error(ErrorCode::InvalidArgument, "bucket name is too long");
    }
    for (char c : bucket) {
        if (c <= 0x20 || c == 0x7F) {
            return Error(ErrorCode::InvalidArgument, "bucket name contains invalid characters");
        }
    }
    return Error{};
}

Error ValidateKey(const std::string& key) {
    if (key.empty()) {
        return Error(ErrorCode::InvalidArgument, "object key must not be empty");
    }
    if (key.size() > 1024) {
        return Error(ErrorCode::InvalidArgument, "object key is too long (max 1024)");
    }
    return Error{};
}

bool FileSize(const std::string& path, std::uint64_t& size) {
    std::error_code ec;
    const auto length = std::filesystem::file_size(std::filesystem::u8path(path), ec);
    if (ec) return false;
    size = static_cast<std::uint64_t>(length);
    return true;
}

bool ReadFileRange(const std::string& path, std::uint64_t offset, std::uint64_t length,
                   std::string& out) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!in) return false;

    out.resize(static_cast<std::size_t>(length));
    in.read(out.data(), static_cast<std::streamsize>(length));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return true;
}

void ApplyPutOptions(RequestBuilder& builder, const PutObjectOptions& options) {
    const SigningDialect& dialect = builder.Dialect();
    if (!options.contentType.empty()) builder.AddHeader("Content-Type", options.contentType);
    if (!options.cacheControl.empty()) builder.AddHeader("Cache-Control", options.cacheControl);
    if (!options.contentDisposition.empty()) {
        builder.AddHeader("Content-Disposition", options.contentDisposition);
    }
    if (!options.contentEncoding.empty()) {
        builder.AddHeader("Content-Encoding", options.contentEncoding);
    }
    if (!options.storageClass.empty()) {
        builder.AddHeader(dialect.storageClassHeader, options.storageClass);
    }
    for (const auto& item : options.metadata) {
        builder.AddHeader(std::string(dialect.metaPrefix) + item.first, item.second);
    }
    // OSS PutObject implements neither If-Match nor If-None-Match: the wildcard
    // "create only" check maps onto its native header, and the ETag match is dropped
    // (the caller compares the current ETag itself before deciding to write).
    if (dialect.forbidOverwriteHeader != nullptr) {
        if (options.ifNoneMatch == "*") {
            builder.AddHeader(dialect.forbidOverwriteHeader, "true");
        }
    }
    else if (dialect.supportsConditionalWrites) {
        if (!options.ifMatch.empty()) {
            builder.AddHeader("If-Match", QuoteEtagConstraint(options.ifMatch));
        }
        if (!options.ifNoneMatch.empty()) {
            builder.AddHeader("If-None-Match", QuoteEtagConstraint(options.ifNoneMatch));
        }
    }
    if (options.progress) builder.SetProgress(options.progress);
}

void ApplyGetOptions(RequestBuilder& builder, const GetObjectOptions& options) {
    if (!options.range.empty()) builder.AddHeader("Range", options.range);
    if (!options.ifMatch.empty()) builder.AddHeader("If-Match", options.ifMatch);
    if (!options.ifNoneMatch.empty()) builder.AddHeader("If-None-Match", options.ifNoneMatch);
    if (!options.ifModifiedSince.empty()) {
        builder.AddHeader("If-Modified-Since", options.ifModifiedSince);
    }
    if (!options.ifUnmodifiedSince.empty()) {
        builder.AddHeader("If-Unmodified-Since", options.ifUnmodifiedSince);
    }
    if (!options.versionId.empty()) builder.AddQuery("versionId", options.versionId);
    if (options.progress) builder.SetProgress(options.progress);
}

ObjectInfo ObjectInfoFromHeaders(const std::map<std::string, std::string>& headers) {
    ObjectInfo info;
    auto get = [&headers](const char* name) -> std::string {
        const auto it = headers.find(name);
        return it != headers.end() ? it->second : std::string{};
    };

    std::string etag = get("etag");
    if (etag.size() >= 2 && etag.front() == '"' && etag.back() == '"') {
        etag = etag.substr(1, etag.size() - 2);
    }
    info.etag = etag;
    info.lastModified = get("last-modified");
    info.contentType = get("content-type");
    info.storageClass = get("x-amz-storage-class");
    if (info.storageClass.empty()) info.storageClass = get("x-oss-storage-class");
    info.size = ParseUint64(get("content-length"));

    // Read both user-metadata prefixes so responses are handled the same way
    // regardless of the signing dialect that produced them.
    constexpr std::size_t kMetaPrefixLen = 11; // "x-amz-meta-" / "x-oss-meta-"
    for (const auto& header : headers) {
        if (StartsWith(header.first, "x-amz-meta-") || StartsWith(header.first, "x-oss-meta-")) {
            info.metadata[header.first.substr(kMetaPrefixLen)] = header.second;
        }
    }
    return info;
}

} // namespace r2::detail
