#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "r2/R2Error.h"
#include "r2/R2Export.h"

namespace r2 {

enum class HttpMethod {
    Get,
    Post,
    Put,
    Head,
    Delete,
};

/// Progress reporter. Return false to abort the transfer.
/// (done, total) in bytes, `total` is 0 when unknown.
using ProgressCallback = std::function<bool(std::uint64_t done, std::uint64_t total)>;

/// Transport level request used by AsyncHttpClient.
///
/// The high level R2Client builds these for you; it is exposed so callers can
/// issue arbitrary (signed or unsigned) HTTP requests through the same async
/// machinery, mirroring `http/HttpRequestMgr`.
struct R2_API HttpRequest {
    HttpMethod method = HttpMethod::Get;
    std::string url;
    /// Headers in the exact order/format that should be sent.
    std::map<std::string, std::string> headers;
    /// In-memory request body.
    std::string body;
    /// When set (and `body` is empty) the payload is streamed from this file.
    std::string bodyFilePath;
    /// Size of `bodyFilePath` in bytes (required for streaming uploads).
    std::uint64_t bodyFileSize = 0;
    /// When set the response is streamed into this file instead of `body`.
    std::string downloadToFile;

    long connectTimeoutMs = 10000;
    long timeoutMs = 0;

    // Transport overrides. Empty / default values fall back to the defaults
    // configured through AsyncHttpClient::SetDefaults().
    bool verifySsl = true;
    std::string caBundlePath;
    std::string caPath;
    std::string proxy;
    std::string proxyUsername;
    std::string proxyPassword;
    std::string userAgent;
    bool verbose = false;

    /// "HOST:PORT:ADDRESS" entries pushed into libcurl's resolve cache.
    std::vector<std::string> resolveEntries;

    /// Optional transfer progress reporter.
    ProgressCallback progress;
};

/// Transport level response.
struct R2_API HttpResponse {
    long status = 0;
    std::string body;
    /// Response headers, keys lower-cased.
    std::map<std::string, std::string> headers;
    /// Transport level error. `Ok` even for HTTP 4xx/5xx responses.
    Error error;
    /// Bytes written when `downloadToFile` was used.
    std::uint64_t downloadedBytes = 0;
};

using HttpCallback = std::function<void(const HttpResponse&)>;

/// Process wide asynchronous HTTP executor.
///
/// Requests are handed to cpr's async API (a shared thread pool) and complete
/// asynchronously. Completed requests are delivered from `Poll()`, which is
/// meant to be called from the owner's main/update loop - exactly like
/// `PrettyUtil::HttpRequestMgr::OnIdle()`:
///
///     std::string id = AsyncHttpClient::Instance().Send(req, cb);
///     ...
///     while (running) { AsyncHttpClient::Instance().Poll(); sleep(10ms); }
///
/// Use `WaitAll()` for a blocking drain (handy in tests / console tools).
class R2_API AsyncHttpClient {
public:
    /// Shared instance used by R2Client (mirrors `HttpRequestMgr::Singleton()`).
    static AsyncHttpClient& Instance();

    AsyncHttpClient();
    ~AsyncHttpClient();
    AsyncHttpClient(const AsyncHttpClient&) = delete;
    AsyncHttpClient& operator=(const AsyncHttpClient&) = delete;

    /// Defaults applied to requests that leave a field empty / default.
    void SetDefaults(const HttpRequest& defaults);
    HttpRequest GetDefaults() const;

    /// Queue an asynchronous request. Returns the request id ("" on failure).
    /// The callback is invoked from `Poll()` on the calling thread.
    std::string Send(const HttpRequest& request, HttpCallback callback);

    /// Convenience wrappers.
    std::string Get(const std::string& url, const std::map<std::string, std::string>& headers,
                    HttpCallback callback);
    std::string Post(const std::string& url, const std::map<std::string, std::string>& headers,
                     const std::string& body, HttpCallback callback);

    /// Dispatch completed requests. Non-blocking, call it periodically.
    void Poll();

    /// Dispatch until every queued request finished (blocks the caller).
    void WaitAll();

    /// Best effort cancellation. A cancelled request never invokes its callback.
    bool Cancel(const std::string& requestId);

    /// Number of queued (not yet delivered) requests.
    std::size_t Pending() const;

    /// Removes all completed-but-undelivered requests.
    void Clear();

private:
    struct Impl;
    Impl* impl_;
};

} // namespace r2
