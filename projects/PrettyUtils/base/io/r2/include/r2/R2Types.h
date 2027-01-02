#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "r2/R2Export.h"

namespace r2 {

/// Metadata of a stored object, as returned by listing / HEAD requests.
struct R2_API ObjectInfo {
    std::string key;
    std::string etag;         ///< without surrounding quotes
    std::string lastModified; ///< ISO-8601, UTC
    std::string contentType;
    std::string storageClass;
    std::uint64_t size = 0;
    /// User metadata, keys are the part after "x-amz-meta-".
    std::map<std::string, std::string> metadata;
};

/// Full object payload returned by GetObject().
struct R2_API ObjectBody {
    std::string data;
    std::string etag;
    std::string contentType;
    std::string lastModified;
    std::string versionId;
    std::string contentRange;
    std::uint64_t contentLength = 0;
    std::map<std::string, std::string> metadata;
    /// All response headers, keys lower-cased.
    std::map<std::string, std::string> headers;
};

struct R2_API PutObjectResult {
    std::string etag;
    std::string versionId;
};

struct R2_API CopyObjectResult {
    std::string etag;
    std::string lastModified;
    std::string sourceVersionId;
};

struct R2_API DeleteObjectResult {
    std::string key;
    std::string versionId;
    bool deleteMarker = false;
};

struct R2_API DeleteError {
    std::string key;
    std::string code;
    std::string message;
};

/// Result of a bulk delete. `errors` is empty when everything succeeded.
struct R2_API DeleteObjectsResult {
    std::vector<DeleteError> errors;
    std::size_t deletedCount = 0;
    bool ok() const noexcept { return errors.empty(); }
};

struct R2_API BucketInfo {
    std::string name;
    std::string creationDate;
};

struct R2_API ListBucketsResult {
    std::vector<BucketInfo> buckets;
    std::string ownerId;
    std::string ownerDisplayName;
};

struct R2_API ListObjectsResult {
    std::string bucket;
    std::string prefix;
    std::string delimiter;
    std::string encodingType;
    std::string continuationToken;
    std::string nextContinuationToken;
    std::string startAfter;
    std::string marker;    ///< ListObjects V1
    std::string nextMarker;///< ListObjects V1
    bool isTruncated = false;
    int maxKeys = 0;
    int keyCount = 0;
    std::vector<ObjectInfo> objects;
    std::vector<std::string> commonPrefixes;
};

/// Handle of an in-progress multipart upload.
struct R2_API MultipartUpload {
    std::string bucket;
    std::string key;
    std::string uploadId;
};

struct R2_API CompletedPart {
    int partNumber = 0;
    std::string etag;
};

struct R2_API UploadPartResult {
    int partNumber = 0;
    std::string etag;
};

struct R2_API CompleteMultipartUploadResult {
    std::string location;
    std::string bucket;
    std::string key;
    std::string etag;
};

struct R2_API PartInfo {
    int partNumber = 0;
    std::uint64_t size = 0;
    std::string etag;
    std::string lastModified;
};

struct R2_API ListPartsResult {
    std::string bucket;
    std::string key;
    std::string uploadId;
    std::string storageClass;
    int partNumberMarker = 0;
    int nextPartNumberMarker = 0;
    int maxParts = 0;
    bool isTruncated = false;
    std::vector<PartInfo> parts;
};

struct R2_API MultipartUploadInfo {
    std::string key;
    std::string uploadId;
    std::string initiated;
    std::string storageClass;
};

struct R2_API ListMultipartUploadsResult {
    std::string bucket;
    std::string prefix;
    std::string delimiter;
    std::string keyMarker;
    std::string uploadIdMarker;
    std::string nextKeyMarker;
    std::string nextUploadIdMarker;
    bool isTruncated = false;
    int maxUploads = 0;
    std::vector<MultipartUploadInfo> uploads;
    std::vector<std::string> commonPrefixes;
};

} // namespace r2
