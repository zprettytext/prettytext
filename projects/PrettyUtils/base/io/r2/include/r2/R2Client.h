#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "r2/R2Async.h"
#include "r2/R2Config.h"
#include "r2/R2Error.h"
#include "r2/R2Export.h"
#include "r2/R2Types.h"

namespace r2 {

/// Completion callback of the `...Async` methods. Always invoked from
/// `R2Client::Poll()` on the thread that calls it.
template <typename T>
using AsyncCallback = std::function<void(const Result<T>&)>;

// ---------------------------------------------------------------------------
// Option structs
// ---------------------------------------------------------------------------

struct R2_API PutObjectOptions {
    std::string contentType;
    std::string cacheControl;
    std::string contentDisposition;
    std::string contentEncoding;
    /// R2: "STANDARD" (default) or "INFREQUENT_ACCESS".
    std::string storageClass;
    /// User metadata. Keys must NOT contain the "x-amz-meta-" prefix.
    std::map<std::string, std::string> metadata;
    ProgressCallback progress;
    /// Precondition: only overwrite when the current ETag equals this value.
    /// Pass the ETag without the surrounding quotes.
    std::string ifMatch;
    /// Precondition: only create when the object does not exist yet. Use "*".
    std::string ifNoneMatch;
};

struct R2_API GetObjectOptions {
    /// HTTP range, e.g. "bytes=0-1023".
    std::string range;
    std::string ifMatch;
    std::string ifNoneMatch;
    std::string ifModifiedSince;
    std::string ifUnmodifiedSince;
    std::string versionId;
    ProgressCallback progress;
};

struct R2_API CopyObjectOptions {
    /// Keys must NOT contain the "x-amz-meta-" prefix.
    std::map<std::string, std::string> metadata;
    /// "COPY" (default) or "REPLACE" (required when `metadata` is set).
    std::string metadataDirective;
    std::string contentType;
    std::string cacheControl;
    std::string contentDisposition;
};

struct R2_API CreateBucketOptions {
    /// R2 requires "auto" when a body is sent. Empty -> no body (AWS default).
    std::string locationConstraint;
};

struct R2_API ListObjectsRequest {
    std::string bucket;
    std::string prefix;
    std::string delimiter;
    /// V2 continuation token.
    std::string continuationToken;
    /// V2 start-after.
    std::string startAfter;
    /// V1 marker.
    std::string marker;
    /// "url" asks the service to URL-encode keys in the response.
    std::string encodingType;
    int maxKeys = 1000;
    /// true -> ListObjectsV2 (default), false -> ListObjectsV1.
    bool useV2 = true;
};

struct R2_API UploadFileOptions {
    PutObjectOptions put;
    /// 0 -> ClientConfig::multipartPartSize.
    std::uint64_t partSize = 0;
    /// 0 -> ClientConfig::multipartConcurrency.
    int concurrency = 0;
    /// Abort the multipart upload when a part fails.
    bool abortOnFailure = true;
};

struct R2_API ListPartsRequest {
    std::string bucket;
    std::string key;
    std::string uploadId;
    int maxParts = 1000;
    int partNumberMarker = 0;
};

struct R2_API ListMultipartUploadsRequest {
    std::string bucket;
    std::string prefix;
    std::string delimiter;
    std::string keyMarker;
    std::string uploadIdMarker;
    int maxUploads = 1000;
};

struct R2_API CompleteMultipartUploadRequest {
    std::string bucket;
    std::string key;
    std::string uploadId;
    std::vector<CompletedPart> parts;
};

struct R2_API PresignOptions {
    /// Validity of the generated URL in seconds (1 .. 604800).
    long expiresSeconds = 3600;
    /// Additional query parameters, e.g. {"response-content-disposition", "attachment"}.
    std::map<std::string, std::string> extraQuery;
    /// Headers the caller must send verbatim with the signed request.
    std::map<std::string, std::string> extraHeaders;
    /// Payload hash used while signing. Defaults to "UNSIGNED-PAYLOAD".
    std::string payloadHash;
    /// true -> path style URL even when ClientConfig::usePathStyle is false.
    bool forcePathStyle = false;
};

// ---------------------------------------------------------------------------
// Client
// ---------------------------------------------------------------------------

/// AWS S3 / Cloudflare R2 compatible object storage client.
///
/// Every operation comes in two flavours:
///   * synchronous  - blocks the calling thread and returns `Result<T>`
///   * asynchronous - returns a request id, the callback fires from `Poll()`
///
/// Asynchronous requests are executed on cpr's internal thread pool, the
/// completion callback is dispatched on the thread that calls `Poll()`.
///
/// Thread safety: a single client instance is safe to use from multiple
/// threads, `SetConfig()` must not race with in-flight requests.
class R2_API R2Client {
public:
    R2Client();
    explicit R2Client(ClientConfig config);
    ~R2Client();

    R2Client(const R2Client&) = delete;
    R2Client& operator=(const R2Client&) = delete;
    R2Client(R2Client&& other) noexcept;
    R2Client& operator=(R2Client&& other) noexcept;

    void SetConfig(ClientConfig config);
    const ClientConfig& config() const noexcept;

    // -----------------------------------------------------------------
    // Service
    // -----------------------------------------------------------------
    Result<ListBucketsResult> ListBuckets();
    std::string ListBucketsAsync(AsyncCallback<ListBucketsResult> cb);

    // -----------------------------------------------------------------
    // Bucket
    // -----------------------------------------------------------------
    Result<void> CreateBucket(const std::string& bucket, const CreateBucketOptions& options = {});
    std::string CreateBucketAsync(const std::string& bucket, const CreateBucketOptions& options,
                                  AsyncCallback<void> cb);

    Result<void> DeleteBucket(const std::string& bucket);
    std::string DeleteBucketAsync(const std::string& bucket, AsyncCallback<void> cb);

    Result<void> HeadBucket(const std::string& bucket);
    std::string HeadBucketAsync(const std::string& bucket, AsyncCallback<void> cb);

    /// Returns the bucket location ("auto" for R2).
    Result<std::string> GetBucketLocation(const std::string& bucket);
    std::string GetBucketLocationAsync(const std::string& bucket, AsyncCallback<std::string> cb);

    // -----------------------------------------------------------------
    // Object
    // -----------------------------------------------------------------
    Result<PutObjectResult> PutObject(const std::string& bucket, const std::string& key,
                                      const std::string& body, const PutObjectOptions& options = {});
    std::string PutObjectAsync(const std::string& bucket, const std::string& key,
                               const std::string& body, const PutObjectOptions& options,
                               AsyncCallback<PutObjectResult> cb);

    Result<PutObjectResult> PutObjectFromFile(const std::string& bucket, const std::string& key,
                                              const std::string& filePath,
                                              const PutObjectOptions& options = {});
    std::string PutObjectFromFileAsync(const std::string& bucket, const std::string& key,
                                       const std::string& filePath, const PutObjectOptions& options,
                                       AsyncCallback<PutObjectResult> cb);

    Result<ObjectBody> GetObject(const std::string& bucket, const std::string& key,
                                 const GetObjectOptions& options = {});
    std::string GetObjectAsync(const std::string& bucket, const std::string& key,
                               const GetObjectOptions& options, AsyncCallback<ObjectBody> cb);

    /// Streams the object into `filePath` (memory friendly for large objects).
    Result<void> GetObjectToFile(const std::string& bucket, const std::string& key,
                                 const std::string& filePath, const GetObjectOptions& options = {});
    std::string GetObjectToFileAsync(const std::string& bucket, const std::string& key,
                                     const std::string& filePath, const GetObjectOptions& options,
                                     AsyncCallback<void> cb);

    Result<ObjectInfo> HeadObject(const std::string& bucket, const std::string& key,
                                  const std::string& versionId = {});
    std::string HeadObjectAsync(const std::string& bucket, const std::string& key,
                                const std::string& versionId, AsyncCallback<ObjectInfo> cb);

    Result<void> DeleteObject(const std::string& bucket, const std::string& key,
                              const std::string& ifMatch = {});
    std::string DeleteObjectAsync(const std::string& bucket, const std::string& key,
                                  AsyncCallback<void> cb);

    Result<DeleteObjectsResult> DeleteObjects(const std::string& bucket,
                                              const std::vector<std::string>& keys);
    std::string DeleteObjectsAsync(const std::string& bucket, const std::vector<std::string>& keys,
                                   AsyncCallback<DeleteObjectsResult> cb);

    Result<CopyObjectResult> CopyObject(const std::string& sourceBucket, const std::string& sourceKey,
                                        const std::string& destBucket, const std::string& destKey,
                                        const CopyObjectOptions& options = {});
    std::string CopyObjectAsync(const std::string& sourceBucket, const std::string& sourceKey,
                                const std::string& destBucket, const std::string& destKey,
                                const CopyObjectOptions& options,
                                AsyncCallback<CopyObjectResult> cb);

    Result<ListObjectsResult> ListObjects(const ListObjectsRequest& request);
    std::string ListObjectsAsync(const ListObjectsRequest& request,
                                 AsyncCallback<ListObjectsResult> cb);

    // -----------------------------------------------------------------
    // Multipart upload
    // -----------------------------------------------------------------
    Result<MultipartUpload> CreateMultipartUpload(const std::string& bucket, const std::string& key,
                                                  const PutObjectOptions& options = {});
    std::string CreateMultipartUploadAsync(const std::string& bucket, const std::string& key,
                                           const PutObjectOptions& options,
                                           AsyncCallback<MultipartUpload> cb);

    Result<UploadPartResult> UploadPart(const std::string& bucket, const std::string& key,
                                        const std::string& uploadId, int partNumber,
                                        const std::string& body,
                                        const ProgressCallback& progress = {});
    std::string UploadPartAsync(const std::string& bucket, const std::string& key,
                                const std::string& uploadId, int partNumber, const std::string& body,
                                const ProgressCallback& progress, AsyncCallback<UploadPartResult> cb);

    /// Uploads `length` bytes starting at `offset` of `filePath` as one part.
    Result<UploadPartResult> UploadPartFromFile(const std::string& bucket, const std::string& key,
                                                const std::string& uploadId, int partNumber,
                                                const std::string& filePath, std::uint64_t offset,
                                                std::uint64_t length,
                                                const ProgressCallback& progress = {});

    Result<CompleteMultipartUploadResult> CompleteMultipartUpload(
        const CompleteMultipartUploadRequest& request);
    std::string CompleteMultipartUploadAsync(const CompleteMultipartUploadRequest& request,
                                             AsyncCallback<CompleteMultipartUploadResult> cb);

    Result<void> AbortMultipartUpload(const std::string& bucket, const std::string& key,
                                      const std::string& uploadId);
    std::string AbortMultipartUploadAsync(const std::string& bucket, const std::string& key,
                                          const std::string& uploadId, AsyncCallback<void> cb);

    Result<ListPartsResult> ListParts(const ListPartsRequest& request);
    std::string ListPartsAsync(const ListPartsRequest& request, AsyncCallback<ListPartsResult> cb);

    Result<ListMultipartUploadsResult> ListMultipartUploads(
        const ListMultipartUploadsRequest& request);
    std::string ListMultipartUploadsAsync(const ListMultipartUploadsRequest& request,
                                          AsyncCallback<ListMultipartUploadsResult> cb);

    /// High level upload: single PUT below the multipart threshold, otherwise a
    /// (possibly parallel) multipart upload. Large files are never fully buffered.
    Result<PutObjectResult> UploadFile(const std::string& bucket, const std::string& key,
                                       const std::string& filePath,
                                       const UploadFileOptions& options = {});

    // -----------------------------------------------------------------
    // Presigned URLs
    // -----------------------------------------------------------------
    Result<std::string> PresignGetObject(const std::string& bucket, const std::string& key,
                                         const PresignOptions& options = {});
    Result<std::string> PresignPutObject(const std::string& bucket, const std::string& key,
                                         const PresignOptions& options = {});
    /// Generic signing of an arbitrary request.
    Result<std::string> PresignUrl(HttpMethod method, const std::string& bucket,
                                   const std::string& key, const PresignOptions& options = {});

    // -----------------------------------------------------------------
    // Async plumbing (mirrors HttpRequestMgr::OnIdle / Singleton)
    // -----------------------------------------------------------------
    /// Dispatch completions of every pending request. Non-blocking.
    static void Poll();
    /// Block until all pending requests completed and were dispatched.
    static void WaitAll();
    /// Best effort cancel. The callback will not fire for a cancelled request.
    static bool Cancel(const std::string& requestId);
    static std::size_t PendingCount();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace r2
