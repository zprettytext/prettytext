#include "Internal.h"

#include <utility>

#include "r2/R2Client.h"

namespace r2 {

Result<std::string> R2Client::PresignGetObject(const std::string& bucket, const std::string& key,
                                               const PresignOptions& options) {
    return PresignUrl(HttpMethod::Get, bucket, key, options);
}

Result<std::string> R2Client::PresignPutObject(const std::string& bucket, const std::string& key,
                                               const PresignOptions& options) {
    return PresignUrl(HttpMethod::Put, bucket, key, options);
}

Result<std::string> R2Client::PresignUrl(HttpMethod method, const std::string& bucket,
                                         const std::string& key, const PresignOptions& options) {
    if (const Error error = detail::ValidateBucket(bucket); !error.ok()) return error;
    if (const Error error = detail::ValidateKey(key); !error.ok()) return error;

    detail::QueryList query;
    query.reserve(options.extraQuery.size());
    for (const auto& item : options.extraQuery) {
        query.push_back(detail::QueryParam{item.first, item.second});
    }

    detail::HeaderList headers;
    headers.reserve(options.extraHeaders.size());
    for (const auto& item : options.extraHeaders) {
        headers.emplace_back(item.first, item.second);
    }

    return detail::MakePresignedUrl(config(), method, bucket, key, query, headers,
                                    options.payloadHash, options.expiresSeconds,
                                    options.forcePathStyle);
}

} // namespace r2
