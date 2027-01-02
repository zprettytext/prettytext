#include "r2/R2Error.h"

#include <utility>

namespace r2 {

const char* ToString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::ConnectionFailure: return "ConnectionFailure";
        case ErrorCode::HostResolutionFailure: return "HostResolutionFailure";
        case ErrorCode::Timeout: return "Timeout";
        case ErrorCode::NetworkReceiveError: return "NetworkReceiveError";
        case ErrorCode::NetworkSendError: return "NetworkSendError";
        case ErrorCode::SslConnectError: return "SslConnectError";
        case ErrorCode::SslLocalCertificateError: return "SslLocalCertificateError";
        case ErrorCode::SslRemoteCertificateError: return "SslRemoteCertificateError";
        case ErrorCode::SslCaCertError: return "SslCaCertError";
        case ErrorCode::SslGenericError: return "SslGenericError";
        case ErrorCode::ProxyError: return "ProxyError";
        case ErrorCode::Cancelled: return "Cancelled";
        case ErrorCode::TooManyRedirects: return "TooManyRedirects";
        case ErrorCode::UnsupportedProtocol: return "UnsupportedProtocol";
        case ErrorCode::EmptyResponse: return "EmptyResponse";
        case ErrorCode::InvalidUrl: return "InvalidUrl";
        case ErrorCode::HttpError: return "HttpError";
        case ErrorCode::XmlParseError: return "XmlParseError";
        case ErrorCode::IoError: return "IoError";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::SignatureError: return "SignatureError";
        case ErrorCode::NoSuchBucket: return "NoSuchBucket";
        case ErrorCode::NoSuchKey: return "NoSuchKey";
        case ErrorCode::AccessDenied: return "AccessDenied";
        case ErrorCode::BucketAlreadyExists: return "BucketAlreadyExists";
        case ErrorCode::BucketNotEmpty: return "BucketNotEmpty";
        case ErrorCode::PreconditionFailed: return "PreconditionFailed";
        case ErrorCode::EntityTooLarge: return "EntityTooLarge";
        case ErrorCode::InvalidRange: return "InvalidRange";
        case ErrorCode::InvalidPart: return "InvalidPart";
        case ErrorCode::NoSuchUpload: return "NoSuchUpload";
        case ErrorCode::SlowDown: return "SlowDown";
        case ErrorCode::ServiceUnavailable: return "ServiceUnavailable";
        case ErrorCode::RequestTimeout: return "RequestTimeout";
        case ErrorCode::InternalError: return "InternalError";
        case ErrorCode::Unknown: return "Unknown";
    }
    return "Unknown";
}

ErrorCategory CategoryOf(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return ErrorCategory::None;
        case ErrorCode::ConnectionFailure:
        case ErrorCode::HostResolutionFailure:
        case ErrorCode::Timeout:
        case ErrorCode::NetworkReceiveError:
        case ErrorCode::NetworkSendError:
        case ErrorCode::SslConnectError:
        case ErrorCode::SslLocalCertificateError:
        case ErrorCode::SslRemoteCertificateError:
        case ErrorCode::SslCaCertError:
        case ErrorCode::SslGenericError:
        case ErrorCode::ProxyError:
        case ErrorCode::Cancelled:
        case ErrorCode::TooManyRedirects:
        case ErrorCode::UnsupportedProtocol:
        case ErrorCode::EmptyResponse:
        case ErrorCode::InvalidUrl:
            return ErrorCategory::Transport;
        case ErrorCode::XmlParseError: return ErrorCategory::Protocol;
        case ErrorCode::IoError: return ErrorCategory::Io;
        case ErrorCode::InvalidArgument: return ErrorCategory::InvalidArgument;
        case ErrorCode::InternalError:
        case ErrorCode::Unknown:
            return ErrorCategory::Internal;
        default:
            return ErrorCategory::Http;
    }
}

bool IsRetryable(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::ConnectionFailure:
        case ErrorCode::Timeout:
        case ErrorCode::NetworkReceiveError:
        case ErrorCode::NetworkSendError:
        case ErrorCode::SslConnectError:
        case ErrorCode::ProxyError:
        case ErrorCode::EmptyResponse:
        case ErrorCode::SlowDown:
        case ErrorCode::ServiceUnavailable:
        case ErrorCode::RequestTimeout:
        case ErrorCode::InternalError:
            return true;
        default:
            return false;
    }
}

Error::Error(ErrorCode p_code, std::string p_message, long p_httpStatus, std::string p_responseBody)
    : code(p_code), message(std::move(p_message)), httpStatus(p_httpStatus),
      responseBody(std::move(p_responseBody)) {}

std::string Error::ToString() const {
    if (ok()) return "Ok";

    std::string out;
    if (!serviceCode.empty()) {
        out = serviceCode;
        out += " (";
        out += r2::ToString(code);
        out.push_back(')');
    } else {
        out = r2::ToString(code);
    }
    if (httpStatus != 0) {
        out += " [HTTP ";
        out += std::to_string(httpStatus);
        out.push_back(']');
    }
    if (!message.empty()) {
        out += ": ";
        out += message;
    }
    return out;
}

} // namespace r2
