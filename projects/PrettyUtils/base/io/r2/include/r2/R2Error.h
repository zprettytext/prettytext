#pragma once

#include <string>
#include <utility>

#include "r2/R2Export.h"

namespace r2 {

/// Broad classification of an error, useful for `switch` based handling.
enum class ErrorCategory {
    None = 0,
    Transport,      ///< low level networking / TLS problem
    Http,           ///< the server answered with a non-2xx status
    Protocol,       ///< malformed / unexpected payload
    Io,             ///< local file system problem
    InvalidArgument,
    Internal,
};

/// Detailed error code. Transport codes map 1:1 onto cpr::ErrorCode.
enum class ErrorCode {
    Ok = 0,

    // ---- transport (cpr / libcurl) ----
    ConnectionFailure,
    HostResolutionFailure,
    Timeout,
    NetworkReceiveError,
    NetworkSendError,
    SslConnectError,
    SslLocalCertificateError,
    SslRemoteCertificateError,
    SslCaCertError,
    SslGenericError,
    ProxyError,
    Cancelled,
    TooManyRedirects,
    UnsupportedProtocol,
    EmptyResponse,
    InvalidUrl,

    // ---- protocol / service ----
    HttpError,          ///< non-2xx response, see Error::httpStatus / Error::serviceCode
    XmlParseError,
    IoError,
    InvalidArgument,
    SignatureError,
    NoSuchBucket,
    NoSuchKey,
    AccessDenied,
    BucketAlreadyExists,
    BucketNotEmpty,
    PreconditionFailed,
    EntityTooLarge,
    InvalidRange,
    InvalidPart,
    NoSuchUpload,
    SlowDown,           ///< 503, retryable
    ServiceUnavailable, ///< 5xx, retryable
    RequestTimeout,     ///< 408 / 429, retryable

    InternalError,
    Unknown,
};

/// Human readable name of an error code (stable, ASCII).
R2_API const char* ToString(ErrorCode code) noexcept;

/// Error category of an error code.
R2_API ErrorCategory CategoryOf(ErrorCode code) noexcept;

/// `true` when the error is transient and the request may be retried.
R2_API bool IsRetryable(ErrorCode code) noexcept;

class R2_API Error {
public:
    Error() = default;
    Error(ErrorCode code, std::string message, long httpStatus = 0, std::string responseBody = {});

    ErrorCode code = ErrorCode::Ok;
    std::string message;      ///< description, for HTTP errors the S3 <Message>
    long httpStatus = 0;      ///< 0 when the request never reached the server
    std::string responseBody; ///< raw response body (truncated for very large errors)
    std::string serviceCode;  ///< S3 error <Code>, e.g. "NoSuchKey"
    std::string requestId;    ///< x-amz-request-id if available

    bool ok() const noexcept { return code == ErrorCode::Ok; }
    explicit operator bool() const noexcept { return !ok(); }

    /// "NoSuchKey (HTTP 404): The specified key does not exist."
    std::string ToString() const;
};

/// Result of an operation: either a value or an error, never both.
///
/// Usage:
///     auto r = client.GetObject("bucket", "key");
///     if (!r) { log(r.error().ToString()); }
///     else    { use(r.value().data); }
template <typename T>
class Result {
public:
    Result() = default;
    // NOLINTNEXTLINE(google-explicit-constructor)
    Result(T value) : value_(std::move(value)) {}
    // NOLINTNEXTLINE(google-explicit-constructor)
    Result(Error error) : error_(std::move(error)) {}

    bool ok() const noexcept { return error_.ok(); }
    explicit operator bool() const noexcept { return ok(); }

    const Error& error() const noexcept { return error_; }
    Error& error() noexcept { return error_; }

    const T& value() const& noexcept { return value_; }
    T& value() & noexcept { return value_; }
    const T&& value() const&& noexcept { return std::move(value_); }
    T&& value() && noexcept { return std::move(value_); }

    const T* operator->() const noexcept { return &value_; }
    T* operator->() noexcept { return &value_; }
    const T& operator*() const& noexcept { return value_; }
    T& operator*() & noexcept { return value_; }

private:
    T value_{};
    Error error_{};
};

/// Specialisation for operations that only report success/failure.
template <>
class Result<void> {
public:
    Result() = default;
    // NOLINTNEXTLINE(google-explicit-constructor)
    Result(Error error) : error_(std::move(error)) {}

    bool ok() const noexcept { return error_.ok(); }
    explicit operator bool() const noexcept { return ok(); }

    const Error& error() const noexcept { return error_; }
    Error& error() noexcept { return error_; }

    void value() const noexcept {}

private:
    Error error_{};
};

} // namespace r2
