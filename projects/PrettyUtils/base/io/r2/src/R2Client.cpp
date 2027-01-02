#include "Internal.h"

#include <stdexcept>
#include <utility>

#include "r2/R2Client.h"

namespace r2 {

struct R2Client::Impl {
    ClientConfig config;
};

R2Client::R2Client() : impl_(std::make_unique<Impl>()) {}

R2Client::R2Client(ClientConfig config) : impl_(std::make_unique<Impl>()) {
    impl_->config = std::move(config);
    // Validate eagerly so that obvious configuration mistakes surface early.
    (void)detail::ParseEndpoint(impl_->config.endpoint);
}

R2Client::~R2Client() = default;
R2Client::R2Client(R2Client&& other) noexcept = default;
R2Client& R2Client::operator=(R2Client&& other) noexcept = default;

void R2Client::SetConfig(ClientConfig config) {
    (void)detail::ParseEndpoint(config.endpoint);
    impl_->config = std::move(config);
    // Keep the shared transport defaults in sync.
    HttpRequest defaults;
    defaults.verifySsl = impl_->config.network.verifySsl;
    defaults.caBundlePath = impl_->config.network.caBundlePath;
    defaults.caPath = impl_->config.network.caPath;
    defaults.proxy = impl_->config.network.proxy;
    defaults.proxyUsername = impl_->config.network.proxyUsername;
    defaults.proxyPassword = impl_->config.network.proxyPassword;
    defaults.connectTimeoutMs = impl_->config.network.connectTimeoutMs;
    defaults.timeoutMs = impl_->config.network.requestTimeoutMs;
    defaults.userAgent = impl_->config.userAgent;
    defaults.verbose = impl_->config.network.verbose;
    AsyncHttpClient::Instance().SetDefaults(defaults);
}

const ClientConfig& R2Client::config() const noexcept { return impl_->config; }

// ---------------------------------------------------------------- async plumbing

void R2Client::Poll() { AsyncHttpClient::Instance().Poll(); }
void R2Client::WaitAll() { AsyncHttpClient::Instance().WaitAll(); }
bool R2Client::Cancel(const std::string& requestId) {
    return AsyncHttpClient::Instance().Cancel(requestId);
}
std::size_t R2Client::PendingCount() { return AsyncHttpClient::Instance().Pending(); }

// ---------------------------------------------------------------- service

Result<ListBucketsResult> R2Client::ListBuckets() {
    detail::RequestBuilder builder(impl_->config, HttpMethod::Get);
    return detail::ExecuteSync<ListBucketsResult>(
        impl_->config, builder.Build(),
        [](const HttpResponse& response) { return detail::ParseListBuckets(response.body); });
}

std::string R2Client::ListBucketsAsync(AsyncCallback<ListBucketsResult> cb) {
    detail::RequestBuilder builder(impl_->config, HttpMethod::Get);
    return detail::ExecuteAsync<ListBucketsResult>(
        impl_->config, builder.Build(),
        [](const HttpResponse& response) { return detail::ParseListBuckets(response.body); },
        std::move(cb));
}

// ---------------------------------------------------------------- bucket

Result<void> R2Client::CreateBucket(const std::string& bucket, const CreateBucketOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;

    detail::RequestBuilder builder(impl_->config, HttpMethod::Put);
    builder.SetBucket(bucket);
    if (!options.locationConstraint.empty()) {
        std::string xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<CreateBucketConfiguration xmlns=\"http://s3.amazonaws.com/doc/2006-03-01/\">"
            "<LocationConstraint>";
        xml += detail::SanitizeXml(options.locationConstraint);
        xml += "</LocationConstraint></CreateBucketConfiguration>";
        builder.SetBody(std::move(xml));
        builder.AddHeader("Content-Type", "application/xml");
    }
    return detail::ExecuteSync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, ErrorCode::NoSuchBucket);
}

std::string R2Client::CreateBucketAsync(const std::string& bucket,
                                        const CreateBucketOptions& options,
                                        AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }

    detail::RequestBuilder builder(impl_->config, HttpMethod::Put);
    builder.SetBucket(bucket);
    if (!options.locationConstraint.empty()) {
        std::string xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<CreateBucketConfiguration xmlns=\"http://s3.amazonaws.com/doc/2006-03-01/\">"
            "<LocationConstraint>";
        xml += detail::SanitizeXml(options.locationConstraint);
        xml += "</LocationConstraint></CreateBucketConfiguration>";
        builder.SetBody(std::move(xml));
        builder.AddHeader("Content-Type", "application/xml");
    }
    return detail::ExecuteAsync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, std::move(cb),
        ErrorCode::NoSuchBucket);
}

Result<void> R2Client::DeleteBucket(const std::string& bucket) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;

    detail::RequestBuilder builder(impl_->config, HttpMethod::Delete);
    builder.SetBucket(bucket);
    return detail::ExecuteSync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, ErrorCode::NoSuchBucket);
}

std::string R2Client::DeleteBucketAsync(const std::string& bucket, AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }

    detail::RequestBuilder builder(impl_->config, HttpMethod::Delete);
    builder.SetBucket(bucket);
    return detail::ExecuteAsync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, std::move(cb),
        ErrorCode::NoSuchBucket);
}

Result<void> R2Client::HeadBucket(const std::string& bucket) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;

    detail::RequestBuilder builder(impl_->config, HttpMethod::Head);
    builder.SetBucket(bucket);
    return detail::ExecuteSync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, ErrorCode::NoSuchBucket);
}

std::string R2Client::HeadBucketAsync(const std::string& bucket, AsyncCallback<void> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<void>(error));
        return {};
    }

    detail::RequestBuilder builder(impl_->config, HttpMethod::Head);
    builder.SetBucket(bucket);
    return detail::ExecuteAsync<void>(
        impl_->config, builder.Build(),
        [](const HttpResponse&) { return Result<void>(); }, std::move(cb),
        ErrorCode::NoSuchBucket);
}

Result<std::string> R2Client::GetBucketLocation(const std::string& bucket) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;

    detail::RequestBuilder builder(impl_->config, HttpMethod::Get);
    builder.SetBucket(bucket).AddQueryFlag("location");
    return detail::ExecuteSync<std::string>(
        impl_->config, builder.Build(), [](const HttpResponse& response) {
            return detail::ParseBucketLocation(response.body);
        });
}

std::string R2Client::GetBucketLocationAsync(const std::string& bucket,
                                             AsyncCallback<std::string> cb) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) {
        cb(Result<std::string>(error));
        return {};
    }

    detail::RequestBuilder builder(impl_->config, HttpMethod::Get);
    builder.SetBucket(bucket).AddQueryFlag("location");
    return detail::ExecuteAsync<std::string>(
        impl_->config, builder.Build(),
        [](const HttpResponse& response) {
            return detail::ParseBucketLocation(response.body);
        },
        std::move(cb));
}

} // namespace r2
