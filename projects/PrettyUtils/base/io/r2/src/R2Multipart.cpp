#include "Internal.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "r2/R2Client.h"

namespace r2 {
namespace {


constexpr std::uint64_t kMinPartSize = 5ull * 1024 * 1024;          // 5 MiB
constexpr std::uint64_t kMaxPartSize = 5ull * 1024 * 1024 * 1024;   // 5 GiB
constexpr int kMaxParts = 10000;

HttpRequest BuildCreateMultipartRequest(const ClientConfig& config, const std::string& bucket,
                                        const std::string& key, const PutObjectOptions& options) {
    detail::RequestBuilder builder(config, HttpMethod::Post);
    builder.SetBucket(bucket).SetKey(key).AddQueryFlag("uploads");
    // progress of the aggregate upload is reported by UploadFile()
    PutObjectOptions headerOptions = options;
    headerOptions.progress = nullptr;
    detail::ApplyPutOptions(builder, headerOptions);
    return builder.Build();
}

HttpRequest BuildUploadPartRequest(const ClientConfig& config, const std::string& bucket,
                                   const std::string& key, const std::string& uploadId,
                                   int partNumber, const std::string& body,
                                   const ProgressCallback& progress) {
    detail::RequestBuilder builder(config, HttpMethod::Put);
    builder.SetBucket(bucket).SetKey(key);
    builder.AddQuery("partNumber", std::to_string(partNumber));
    builder.AddQuery("uploadId", uploadId);
    builder.SetBody(body);
    if (progress) builder.SetProgress(progress);
    return builder.Build();
}

HttpRequest BuildCompleteMultipartRequest(const ClientConfig& config,
                                          const CompleteMultipartUploadRequest& request) {
    std::string xml = "<CompleteMultipartUpload>";
    for (const CompletedPart& part : request.parts) {
        xml += "<Part><PartNumber>";
        xml += std::to_string(part.partNumber);
        xml += "</PartNumber><ETag>\"";
        xml += detail::SanitizeXml(part.etag);
        xml += "\"</ETag></Part>";
    }
    xml += "</CompleteMultipartUpload>";

    detail::RequestBuilder builder(config, HttpMethod::Post);
    builder.SetBucket(request.bucket).SetKey(request.key);
    builder.AddQuery("uploadId", request.uploadId);
    builder.SetBody(std::move(xml));
    builder.AddHeader("Content-Type", "application/xml");
    return builder.Build();
}

HttpRequest BuildAbortMultipartRequest(const ClientConfig& config, const std::string& bucket,
                                       const std::string& key, const std::string& uploadId) {
    detail::RequestBuilder builder(config, HttpMethod::Delete);
    builder.SetBucket(bucket).SetKey(key);
    builder.AddQuery("uploadId", uploadId);
    return builder.Build();
}

HttpRequest BuildListPartsRequest(const ClientConfig& config, const ListPartsRequest& request) {
    detail::RequestBuilder builder(config, HttpMethod::Get);
    builder.SetBucket(request.bucket).SetKey(request.key);
    builder.AddQuery("uploadId", request.uploadId);
    if (request.maxParts > 0) builder.AddQuery("max-parts", std::to_string(request.maxParts));
    if (request.partNumberMarker > 0) {
        builder.AddQuery("part-number-marker", std::to_string(request.partNumberMarker));
    }
    return builder.Build();
}

HttpRequest BuildListMultipartUploadsRequest(const ClientConfig& config,
                                             const ListMultipartUploadsRequest& request) {
    detail::RequestBuilder builder(config, HttpMethod::Get);
    builder.SetBucket(request.bucket).AddQueryFlag("uploads");
    if (!request.prefix.empty()) builder.AddQuery("prefix", request.prefix);
    if (!request.delimiter.empty()) builder.AddQuery("delimiter", request.delimiter);
    if (request.maxUploads > 0) {
        builder.AddQuery("max-uploads", std::to_string(request.maxUploads));
    }
    if (!request.keyMarker.empty()) builder.AddQuery("key-marker", request.keyMarker);
    if (!request.uploadIdMarker.empty()) {
        builder.AddQuery("upload-id-marker", request.uploadIdMarker);
    }
    return builder.Build();
}

Result<UploadPartResult> ParseUploadPart(const HttpResponse& response) {
    UploadPartResult out;
    const auto etag = response.headers.find("etag");
    if (etag != response.headers.end()) out.etag = detail::StripQuotes(etag->second);
    return out;
}

Result<void> ParseEmpty(const HttpResponse&) { return Result<void>(); }

} // namespace

// ---------------------------------------------------------------- multipart

Result<MultipartUpload> R2Client::CreateMultipartUpload(const std::string& bucket,
                                                        const std::string& key,
                                                        const PutObjectOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    return detail::ExecuteSync<MultipartUpload>(
        config(), BuildCreateMultipartRequest(config(), bucket, key, options),
        [bucket, key](const HttpResponse& response) {
            return detail::ParseInitiateMultipartUpload(response.body, bucket, key);
        });
}

std::string R2Client::CreateMultipartUploadAsync(const std::string& bucket, const std::string& key,
                                                 const PutObjectOptions& options,
                                                 AsyncCallback<MultipartUpload> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<MultipartUpload>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<MultipartUpload>(error));
        return {};
    }

    return detail::ExecuteAsync<MultipartUpload>(
        config(), BuildCreateMultipartRequest(config(), bucket, key, options),
        [bucket, key](const HttpResponse& response) {
            return detail::ParseInitiateMultipartUpload(response.body, bucket, key);
        },
        std::move(cb));
}

Result<UploadPartResult> R2Client::UploadPart(const std::string& bucket, const std::string& key,
                                              const std::string& uploadId, int partNumber,
                                              const std::string& body,
                                              const ProgressCallback& progress) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;
    if (partNumber < 1 || partNumber > kMaxParts) {
        return Error(ErrorCode::InvalidArgument, "partNumber must be within 1..10000");
    }

    Result<UploadPartResult> result = detail::ExecuteSync<UploadPartResult>(
        config(), BuildUploadPartRequest(config(), bucket, key, uploadId, partNumber, body,
                                              progress),
        ParseUploadPart);
    if (result.ok()) result.value().partNumber = partNumber;
    return result;
}

std::string R2Client::UploadPartAsync(const std::string& bucket, const std::string& key,
                                      const std::string& uploadId, int partNumber,
                                      const std::string& body, const ProgressCallback& progress,
                                      AsyncCallback<UploadPartResult> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<UploadPartResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<UploadPartResult>(error));
        return {};
    }
    if (partNumber < 1 || partNumber > kMaxParts) {
        cb(Result<UploadPartResult>(
            Error(ErrorCode::InvalidArgument, "partNumber must be within 1..10000")));
        return {};
    }

    return detail::ExecuteAsync<UploadPartResult>(
        config(),
        BuildUploadPartRequest(config(), bucket, key, uploadId, partNumber, body, progress),
        [partNumber](const HttpResponse& response) -> Result<UploadPartResult> {
            Result<UploadPartResult> parsed = ParseUploadPart(response);
            if (parsed.ok()) parsed.value().partNumber = partNumber;
            return parsed;
        },
        std::move(cb));
}

Result<UploadPartResult> R2Client::UploadPartFromFile(const std::string& bucket,
                                                      const std::string& key,
                                                      const std::string& uploadId, int partNumber,
                                                      const std::string& filePath,
                                                      std::uint64_t offset, std::uint64_t length,
                                                      const ProgressCallback& progress) {
    std::string data;
    if (!detail::ReadFileRange(filePath, offset, length, data)) {
        return Error(ErrorCode::IoError, "cannot read " + filePath);
    }
    return UploadPart(bucket, key, uploadId, partNumber, data, progress);
}

Result<CompleteMultipartUploadResult> R2Client::CompleteMultipartUpload(
    const CompleteMultipartUploadRequest& request) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(request.key); !error.ok()) return error;
    if (request.uploadId.empty()) {
        return Error(ErrorCode::InvalidArgument, "uploadId must not be empty");
    }
    if (request.parts.empty()) {
        return Error(ErrorCode::InvalidArgument, "at least one part is required");
    }

    return detail::ExecuteSync<CompleteMultipartUploadResult>(
        config(), BuildCompleteMultipartRequest(config(), request),
        [bucket = request.bucket, key = request.key](const HttpResponse& response) {
            return detail::ParseCompleteMultipartUpload(response.body, bucket, key);
        });
}

std::string R2Client::CompleteMultipartUploadAsync(const CompleteMultipartUploadRequest& request,
                                                   AsyncCallback<CompleteMultipartUploadResult> cb) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) {
        cb(Result<CompleteMultipartUploadResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(request.key); !error.ok()) {
        cb(Result<CompleteMultipartUploadResult>(error));
        return {};
    }
    if (request.uploadId.empty() || request.parts.empty()) {
        cb(Result<CompleteMultipartUploadResult>(
            Error(ErrorCode::InvalidArgument, "uploadId and at least one part are required")));
        return {};
    }

    return detail::ExecuteAsync<CompleteMultipartUploadResult>(
        config(), BuildCompleteMultipartRequest(config(), request),
        [bucket = request.bucket, key = request.key](const HttpResponse& response) {
            return detail::ParseCompleteMultipartUpload(response.body, bucket, key);
        },
        std::move(cb));
}

Result<void> R2Client::AbortMultipartUpload(const std::string& bucket, const std::string& key,
                                            const std::string& uploadId) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;
    if (uploadId.empty()) return Error(ErrorCode::InvalidArgument, "uploadId must not be empty");

    return detail::ExecuteSync<void>(
        config(), BuildAbortMultipartRequest(config(), bucket, key, uploadId), ParseEmpty);
}

std::string R2Client::AbortMultipartUploadAsync(const std::string& bucket, const std::string& key,
                                                const std::string& uploadId,
                                                AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(key); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }
    if (uploadId.empty()) {
        cb(Result<void>(Error(ErrorCode::InvalidArgument, "uploadId must not be empty")));
        return {};
    }

    return detail::ExecuteAsync<void>(
        config(), BuildAbortMultipartRequest(config(), bucket, key, uploadId), ParseEmpty,
        std::move(cb));
}

Result<ListPartsResult> R2Client::ListParts(const ListPartsRequest& request) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(request.key); !error.ok()) return error;

    return detail::ExecuteSync<ListPartsResult>(
        config(), BuildListPartsRequest(config(), request),
        [](const HttpResponse& response) { return detail::ParseListParts(response.body); });
}

std::string R2Client::ListPartsAsync(const ListPartsRequest& request,
                                     AsyncCallback<ListPartsResult> cb) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) {
        cb(Result<ListPartsResult>(error));
        return {};
    }
    if (const Error error = detail::ValidateKey(request.key); !error.ok()) {
        cb(Result<ListPartsResult>(error));
        return {};
    }

    return detail::ExecuteAsync<ListPartsResult>(
        config(), BuildListPartsRequest(config(), request),
        [](const HttpResponse& response) { return detail::ParseListParts(response.body); },
        std::move(cb));
}

Result<ListMultipartUploadsResult> R2Client::ListMultipartUploads(
    const ListMultipartUploadsRequest& request) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) return error;

    return detail::ExecuteSync<ListMultipartUploadsResult>(
        config(), BuildListMultipartUploadsRequest(config(), request),
        [](const HttpResponse& response) {
            return detail::ParseListMultipartUploads(response.body);
        });
}

std::string R2Client::ListMultipartUploadsAsync(const ListMultipartUploadsRequest& request,
                                                AsyncCallback<ListMultipartUploadsResult> cb) {
    if (const Error error = detail::ValidateBucket(request.bucket); !error.ok()) {
        cb(Result<ListMultipartUploadsResult>(error));
        return {};
    }

    return detail::ExecuteAsync<ListMultipartUploadsResult>(
        config(), BuildListMultipartUploadsRequest(config(), request),
        [](const HttpResponse& response) {
            return detail::ParseListMultipartUploads(response.body);
        },
        std::move(cb));
}

// ---------------------------------------------------------------- high level

Result<PutObjectResult> R2Client::UploadFile(const std::string& bucket, const std::string& key,
                                             const std::string& filePath,
                                             const UploadFileOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    std::uint64_t size = 0;
    if (!detail::FileSize(filePath, size)) {
        return Error(ErrorCode::IoError, "cannot open file: " + filePath);
    }

    std::uint64_t partSize = options.partSize != 0 ? options.partSize
                                                   : config().multipartPartSize;
    partSize = std::clamp(partSize, kMinPartSize, kMaxPartSize);

    // Small files (and empty files) are a plain PUT.
    if (size <= config().multipartThreshold || size <= partSize) {
        return PutObjectFromFile(bucket, key, filePath, options.put);
    }

    const Result<MultipartUpload> created = CreateMultipartUpload(bucket, key, options.put);
    if (!created.ok()) return created.error();
    const std::string uploadId = created.value().uploadId;

    struct PartJob {
        int number = 0;
        std::uint64_t offset = 0;
        std::uint64_t length = 0;
    };
    std::vector<PartJob> jobs;
    {
        int number = 1;
        for (std::uint64_t offset = 0; offset < size; offset += partSize, ++number) {
            jobs.push_back(PartJob{number, offset, std::min(partSize, size - offset)});
        }
    }
    if (jobs.size() > static_cast<std::size_t>(kMaxParts)) {
        if (options.abortOnFailure) AbortMultipartUpload(bucket, key, uploadId);
        return Error(ErrorCode::EntityTooLarge,
                     "file requires more than 10000 parts, increase ClientConfig::multipartPartSize");
    }

    const ProgressCallback& userProgress = options.put.progress;
    std::atomic<std::uint64_t> completedBytes{0};
    std::atomic<bool> abortRequested{false};
    std::atomic<std::size_t> nextJob{0};
    std::vector<Result<UploadPartResult>> results(jobs.size());

    const int concurrency =
        std::clamp(options.concurrency != 0 ? options.concurrency
                                            : config().multipartConcurrency,
                   1, 32);

    auto worker = [&]() {
        for (;;) {
            const std::size_t index = nextJob.fetch_add(1);
            if (index >= jobs.size() || abortRequested.load()) return;

            const PartJob& job = jobs[index];
            std::string data;
            if (!detail::ReadFileRange(filePath, job.offset, job.length, data)) {
                results[index] = Error(ErrorCode::IoError, "cannot read " + filePath);
                abortRequested.store(true);
                return;
            }
            results[index] = UploadPart(bucket, key, uploadId, job.number, data);
            if (!results[index].ok()) {
                abortRequested.store(true);
                return;
            }
            const std::uint64_t done = completedBytes.fetch_add(job.length) + job.length;
            if (userProgress && !userProgress(done, size)) {
                abortRequested.store(true);
                return;
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(concurrency));
    for (int i = 0; i < concurrency; ++i) threads.emplace_back(worker);
    for (auto& thread : threads) thread.join();

    CompleteMultipartUploadRequest complete;
    complete.bucket = bucket;
    complete.key = key;
    complete.uploadId = uploadId;
    complete.parts.reserve(jobs.size());
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        if (!results[i].ok()) {
            if (options.abortOnFailure) AbortMultipartUpload(bucket, key, uploadId);
            return results[i].error();
        }
        complete.parts.push_back(CompletedPart{results[i].value().partNumber,
                                               results[i].value().etag});
    }
    if (abortRequested.load()) {
        if (options.abortOnFailure) AbortMultipartUpload(bucket, key, uploadId);
        return Error(ErrorCode::Cancelled, "multipart upload aborted by progress callback");
    }

    const Result<CompleteMultipartUploadResult> done = CompleteMultipartUpload(complete);
    if (!done.ok()) {
        if (options.abortOnFailure) AbortMultipartUpload(bucket, key, uploadId);
        return done.error();
    }

    PutObjectResult out;
    out.etag = done.value().etag;
    return out;
}

} // namespace r2
