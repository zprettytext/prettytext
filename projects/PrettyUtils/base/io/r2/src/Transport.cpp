// Transport layer for the r2 SDK, backed by PrettyUtils' shared HttpRequestMgr.
//
// The SDK describes requests with r2::HttpRequest and consumes r2::HttpResponse;
// the actual HTTP work is delegated to PrettyUtil::HttpRequestMgr so the project
// keeps a single HTTP stack (cpr is used only through that wrapper).
//
// The shared HTTP layer supports streaming upload/download, progress callbacks and
// per request transport options, so r2 requests map onto it one-to-one.
//
// Remaining difference: AsyncHttpClient completions are queued by the HttpRequestMgr
// OnIdle pump and delivered by Poll(); WaitAll() therefore requires that pump to run.

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "stdafx.h"

#include "PrettyUtils/base/webservice/HttpRequestMgr.h"

#include "Internal.h"
#include "r2/R2Async.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace r2::detail {

namespace {

// Maps the shared HTTP transport error code onto the SDK's error code.
r2::ErrorCode MapTransportError(PrettyUtil::ErrorCode code) {
    switch (code) {
        case PrettyUtil::OK: return r2::ErrorCode::Ok;
        case PrettyUtil::CONNECTION_FAILURE: return r2::ErrorCode::ConnectionFailure;
        case PrettyUtil::EMPTY_RESPONSE: return r2::ErrorCode::EmptyResponse;
        case PrettyUtil::HOST_RESOLUTION_FAILURE: return r2::ErrorCode::HostResolutionFailure;
        case PrettyUtil::INTERNAL_ERROR: return r2::ErrorCode::InternalError;
        case PrettyUtil::INVALID_URL_FORMAT: return r2::ErrorCode::InvalidUrl;
        case PrettyUtil::NETWORK_RECEIVE_ERROR: return r2::ErrorCode::NetworkReceiveError;
        case PrettyUtil::NETWORK_SEND_FAILURE: return r2::ErrorCode::NetworkSendError;
        case PrettyUtil::OPERATION_TIMEDOUT: return r2::ErrorCode::Timeout;
        case PrettyUtil::PROXY_RESOLUTION_FAILURE: return r2::ErrorCode::ProxyError;
        case PrettyUtil::SSL_CONNECT_ERROR: return r2::ErrorCode::SslConnectError;
        case PrettyUtil::SSL_LOCAL_CERTIFICATE_ERROR: return r2::ErrorCode::SslLocalCertificateError;
        case PrettyUtil::SSL_REMOTE_CERTIFICATE_ERROR: return r2::ErrorCode::SslRemoteCertificateError;
        case PrettyUtil::SSL_CACERT_ERROR: return r2::ErrorCode::SslCaCertError;
        case PrettyUtil::GENERIC_SSL_ERROR: return r2::ErrorCode::SslGenericError;
        case PrettyUtil::UNSUPPORTED_PROTOCOL: return r2::ErrorCode::UnsupportedProtocol;
        case PrettyUtil::REQUEST_CANCELLED: return r2::ErrorCode::Cancelled;
        case PrettyUtil::TOO_MANY_REDIRECTS: return r2::ErrorCode::TooManyRedirects;
        case PrettyUtil::LOCAL_IO_ERROR: return r2::ErrorCode::IoError;
        default: return r2::ErrorCode::Unknown;
    }
}

ErrorCode MapServiceCode(const std::string& code, long status, ErrorCode notFound) {
    if (code == "NoSuchKey") return ErrorCode::NoSuchKey;
    if (code == "NoSuchBucket") return ErrorCode::NoSuchBucket;
    if (code == "NoSuchUpload") return ErrorCode::NoSuchUpload;
    if (code == "AccessDenied" || code == "AccountProblem" || code == "InvalidAccessKeyId") {
        return ErrorCode::AccessDenied;
    }
    if (code == "SignatureDoesNotMatch" || code == "RequestTimeTooSkewed" ||
        code == "AuthorizationHeaderMalformed") {
        return ErrorCode::SignatureError;
    }
    if (code == "BucketAlreadyExists" || code == "BucketAlreadyOwnedByYou") {
        return ErrorCode::BucketAlreadyExists;
    }
    if (code == "BucketNotEmpty") return ErrorCode::BucketNotEmpty;
    if (code == "PreconditionFailed" || code == "FileAlreadyExists") {
        return ErrorCode::PreconditionFailed;
    }
    if (code == "EntityTooLarge") return ErrorCode::EntityTooLarge;
    if (code == "InvalidRange") return ErrorCode::InvalidRange;
    if (code == "InvalidPart" || code == "InvalidPartOrder") return ErrorCode::InvalidPart;
    if (code == "SlowDown") return ErrorCode::SlowDown;
    if (code == "RequestTimeout") return ErrorCode::RequestTimeout;
    if (code == "InternalError") return ErrorCode::InternalError;
    if (code == "ServiceUnavailable") return ErrorCode::ServiceUnavailable;

    if (status == 404) return notFound;
    // OSS answers x-oss-forbid-overwrite with 409 FileAlreadyExists.
    if (status == 409) return ErrorCode::PreconditionFailed;
    if (status == 408 || status == 429) return ErrorCode::RequestTimeout;
    if (status == 503) return ErrorCode::ServiceUnavailable;
    if (status >= 500) return ErrorCode::ServiceUnavailable;
    return ErrorCode::HttpError;
}

void ApplyDefaults(const HttpRequest& defaults, HttpRequest& request) {
    if (request.userAgent.empty()) request.userAgent = defaults.userAgent;
    if (!defaults.verifySsl) request.verifySsl = false;
    if (!defaults.caBundlePath.empty() && request.caBundlePath.empty()) {
        request.caBundlePath = defaults.caBundlePath;
    }
    if (!defaults.caPath.empty() && request.caPath.empty()) request.caPath = defaults.caPath;
    if (!defaults.proxy.empty() && request.proxy.empty()) request.proxy = defaults.proxy;
    if (!defaults.proxyUsername.empty() && request.proxyUsername.empty()) {
        request.proxyUsername = defaults.proxyUsername;
        request.proxyPassword = defaults.proxyPassword;
    }
    if (defaults.connectTimeoutMs > 0 && request.connectTimeoutMs <= 0) {
        request.connectTimeoutMs = defaults.connectTimeoutMs;
    }
    if (defaults.timeoutMs > 0 && request.timeoutMs <= 0) request.timeoutMs = defaults.timeoutMs;
    if (defaults.verbose) request.verbose = true;
}

// Describes an r2 request in terms of the shared HTTP layer.
PrettyUtil::HttpRequestParas ToParas(const HttpRequest& request) {
    PrettyUtil::HttpRequestParas paras;
    switch (request.method) {
        case HttpMethod::Get:
            paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_GET;
            break;
        case HttpMethod::Post:
            paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_POST;
            break;
        case HttpMethod::Put:
            paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_PUT;
            break;
        case HttpMethod::Head:
            paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_HEAD;
            break;
        case HttpMethod::Delete:
            paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_DELETE;
            break;
    }

    paras.url = request.url;
    paras.headers = request.headers;
    paras.body = request.body;
    paras.bodyFilePath = request.bodyFilePath;
    paras.bodyFileSize = request.bodyFileSize;
    paras.downloadToFile = request.downloadToFile;
    paras.progress = request.progress;
    paras.proxy = request.proxy;
    paras.proxyUsername = request.proxyUsername;
    paras.proxyPassword = request.proxyPassword;
    paras.caBundlePath = request.caBundlePath;
    paras.caPath = request.caPath;
    paras.verifySsl = request.verifySsl;
    paras.userAgent = request.userAgent;
    paras.resolveEntries = request.resolveEntries;
    paras.verbose = request.verbose;
    if (request.connectTimeoutMs > 0) {
        paras.connectTimeout = static_cast<int>(request.connectTimeoutMs);
    }
    if (request.timeoutMs > 0) {
        paras.timeout = static_cast<int>(request.timeoutMs);
    }
    return paras;
}

// Converts a shared HTTP response into the SDK response. Streaming downloads are
// written by the shared HTTP layer (downloadToFile), so only the status/headers
// and the in-memory body are mapped here.
void ConvertResponse(const PrettyUtil::HttpResponse& pretty, const std::string& downloadToFile,
                     HttpResponse& out) {
    out.status = pretty.httpStatus;
    out.downloadedBytes = pretty.downloadedBytes;
    for (const auto& header : pretty.headers) {
        out.headers[ToLowerAscii(header.first)] = header.second;
    }

    if (pretty.errorCode != PrettyUtil::OK) {
        out.error = Error(MapTransportError(pretty.errorCode), pretty.errorMessage);
        return;
    }
    out.error = Error{};

    if (downloadToFile.empty()) {
        out.body = pretty.response;
    }
}

} // namespace

// ---------------------------------------------------------------- transport

bool TransportOk(const HttpResponse& response) {
    return response.error.ok() && response.status >= 200 && response.status < 300;
}

Error MakeError(const HttpResponse& response, ErrorCode notFound) {
    if (!response.error.ok()) return response.error;
    if (response.status >= 200 && response.status < 300) return Error{};

    std::string serviceCode;
    std::string message;
    std::string requestId;
    ParseErrorXml(response.body, serviceCode, message, requestId);

    Error error;
    error.code = MapServiceCode(serviceCode, response.status, notFound);
    error.serviceCode = serviceCode;
    error.httpStatus = response.status;
    error.requestId = requestId;
    error.responseBody = response.body.size() > 16 * 1024
                             ? response.body.substr(0, 16 * 1024) + "...[truncated]"
                             : response.body;
    if (!message.empty()) {
        error.message = message;
    } else if (!serviceCode.empty()) {
        error.message = serviceCode;
    } else {
        error.message = "HTTP " + std::to_string(response.status);
    }
    if (error.requestId.empty()) {
        const auto it = response.headers.find("x-amz-request-id");
        if (it != response.headers.end()) error.requestId = it->second;
        else {
            const auto oss = response.headers.find("x-oss-request-id");
            if (oss != response.headers.end()) error.requestId = oss->second;
        }
    }
    return error;
}

HttpResponse SendSync(const HttpRequest& request) {
    HttpResponse out;
    if (request.url.empty()) {
        out.error = Error(ErrorCode::InvalidUrl, "empty url");
        return out;
    }

    PrettyUtil::HttpRequestParas paras = ToParas(request);
    PrettyUtil::HttpResponse pretty;
    const bool transportOk = PrettyUtil::HttpRequestMgr::Singleton().SendRequestSync(paras, pretty);
    ConvertResponse(pretty, request.downloadToFile, out);
    if (!transportOk && out.error.ok()) {
        out.error = Error(ErrorCode::Unknown, "http request failed");
    }
    return out;
}

HttpResponse SendSyncWithRetry(const ClientConfig& config, const HttpRequest& request) {
    HttpResponse response = SendSync(request);
    int attempt = 0;
    while (!TransportOk(response) && IsRetryable(response.error.code) &&
           attempt < config.maxRetries) {
        long delay = config.retryBaseDelayMs * (1L << std::min(attempt, 10));
        delay = std::min(delay, config.retryMaxDelayMs);
        if (delay > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        response = SendSync(request);
        ++attempt;
    }
    return response;
}

std::string SendAsync(const HttpRequest& request, HttpCallback callback) {
    return AsyncHttpClient::Instance().Send(request, std::move(callback));
}

} // namespace r2::detail

// ---------------------------------------------------------------- AsyncHttpClient

namespace r2 {

struct AsyncHttpClient::Impl {
    struct Entry {
        std::string id;
        std::string prettyId;
        std::string downloadToFile;
        HttpCallback callback;
        std::shared_ptr<std::atomic<bool>> cancelled;
    };

    struct Ready {
        std::shared_ptr<Entry> entry;
        HttpResponse response;
    };

    std::mutex mutex;
    std::map<std::string, std::shared_ptr<Entry>> requests;
    std::vector<Ready> ready;
    HttpRequest defaults;
    std::string prefix;

    Impl() {
        std::random_device device;
        char buffer[24];
        std::snprintf(buffer, sizeof(buffer), "%08x%08x", device(), device());
        prefix = buffer;
    }

    std::string NextId() {
        static std::atomic<std::uint64_t> counter{0};
        const std::uint64_t value = ++counter;
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
        return prefix + "-" + buffer;
    }
};

AsyncHttpClient& AsyncHttpClient::Instance() {
    static AsyncHttpClient instance;
    return instance;
}

AsyncHttpClient::AsyncHttpClient() : impl_(new Impl()) {}

AsyncHttpClient::~AsyncHttpClient() {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->requests.clear();
        impl_->ready.clear();
    }
    delete impl_;
    impl_ = nullptr;
}

void AsyncHttpClient::SetDefaults(const HttpRequest& defaults) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->defaults = defaults;
}

HttpRequest AsyncHttpClient::GetDefaults() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->defaults;
}

std::string AsyncHttpClient::Send(const HttpRequest& request, HttpCallback callback) {
    HttpRequest effective = request;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        detail::ApplyDefaults(impl_->defaults, effective);
    }
    if (effective.url.empty()) return {};

    auto entry = std::make_shared<Impl::Entry>();
    entry->id = impl_->NextId();
    entry->downloadToFile = effective.downloadToFile;
    entry->callback = std::move(callback);
    entry->cancelled = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->requests[entry->id] = entry;
    }

    PrettyUtil::HttpRequestParas paras = detail::ToParas(effective);
    PrettyUtil::HttpResponse failure;
    std::string prettyId;
    const bool queued = PrettyUtil::HttpRequestMgr::Singleton().SendRequest(
        paras, prettyId, [this, entry](const std::string&, const PrettyUtil::HttpResponse& pretty) {
            if (entry->cancelled->load()) return;
            HttpResponse response;
            detail::ConvertResponse(pretty, entry->downloadToFile, response);
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->ready.push_back(Impl::Ready{entry, std::move(response)});
        }, &failure);

    if (!queued) {
        // The request never started (e.g. the download target could not be opened).
        // Queue a synthetic error so Poll() still delivers the callback instead of
        // silently dropping the request.
        HttpResponse response;
        detail::ConvertResponse(failure, entry->downloadToFile, response);
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->ready.push_back(Impl::Ready{entry, std::move(response)});
        return entry->id;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        entry->prettyId = prettyId;
    }
    return entry->id;
}

std::string AsyncHttpClient::Get(const std::string& url,
                                 const std::map<std::string, std::string>& headers,
                                 HttpCallback callback) {
    HttpRequest request;
    request.method = HttpMethod::Get;
    request.url = url;
    request.headers = headers;
    return Send(request, std::move(callback));
}

std::string AsyncHttpClient::Post(const std::string& url,
                                  const std::map<std::string, std::string>& headers,
                                  const std::string& body, HttpCallback callback) {
    HttpRequest request;
    request.method = HttpMethod::Post;
    request.url = url;
    request.headers = headers;
    request.body = body;
    return Send(request, std::move(callback));
}

void AsyncHttpClient::Poll() {
    std::vector<std::pair<HttpCallback, HttpResponse>> ready;

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        for (auto& item : impl_->ready) {
            auto it = impl_->requests.find(item.entry->id);
            if (it == impl_->requests.end()) continue;
            if (!item.entry->cancelled->load() && item.entry->callback) {
                ready.emplace_back(item.entry->callback, std::move(item.response));
            }
            impl_->requests.erase(it);
        }
        impl_->ready.clear();
    }

    // Invoke callbacks without holding the lock: they frequently re-enter the
    // client (chained requests) or call Poll() themselves.
    for (auto& item : ready) {
        item.first(item.second);
    }
}

void AsyncHttpClient::WaitAll() {
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            if (impl_->requests.empty()) break;
        }
        Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

bool AsyncHttpClient::Cancel(const std::string& requestId) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->requests.find(requestId);
    if (it == impl_->requests.end()) return false;
    it->second->cancelled->store(true);
    return true;
}

std::size_t AsyncHttpClient::Pending() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->requests.size();
}

void AsyncHttpClient::Clear() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->requests.clear();
    impl_->ready.clear();
}

} // namespace r2
