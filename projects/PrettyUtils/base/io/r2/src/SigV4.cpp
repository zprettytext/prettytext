#include "Internal.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace r2::detail {

// ---------------------------------------------------------------- signing

std::string BuildCanonicalQuery(const QueryList& query, bool emptyValueHasEquals) {
    struct Encoded {
        std::string name;
        std::string value;
    };
    std::vector<Encoded> encoded;
    encoded.reserve(query.size());
    for (const auto& item : query) {
        encoded.push_back(Encoded{UriEncode(item.name, true), UriEncode(item.value, true)});
    }
    std::sort(encoded.begin(), encoded.end(), [](const Encoded& a, const Encoded& b) {
        if (a.name != b.name) return a.name < b.name;
        return a.value < b.value;
    });

    std::string out;
    for (const auto& item : encoded) {
        if (!out.empty()) out.push_back('&');
        out += item.name;
        // Aliyun OSS renders a valueless sub-resource as `name`; AWS as `name=`.
        if (!item.value.empty() || emptyValueHasEquals) {
            out.push_back('=');
            out += item.value;
        }
    }
    return out;
}

namespace {

const SigningDialect kAwsV4Dialect{
    SignatureVersion::AwsV4,
    "AWS4-HMAC-SHA256",
    "aws4_request",
    "s3",
    "AWS4",
    "x-amz-date",
    "x-amz-content-sha256",
    "x-amz-security-token",
    "x-amz-meta-",
    "x-amz-storage-class",
    "x-amz-metadata-directive",
    /*signHost=*/true, /*signDefaultHeadersOnly=*/false, /*canonicalUriIncludesBucket=*/false,
    /*unsignedPayloadByDefault=*/false, /*emptyQueryValueHasEquals=*/true,
    /*supportsConditionalWrites=*/true, /*forbidOverwriteHeader=*/nullptr};

const SigningDialect kAliyunOssV4Dialect{
    SignatureVersion::AliyunOssV4,
    "OSS4-HMAC-SHA256",
    "aliyun_v4_request",
    "oss",
    "aliyun_v4",
    "x-oss-date",
    "x-oss-content-sha256",
    "x-oss-security-token",
    "x-oss-meta-",
    "x-oss-storage-class",
    "x-oss-metadata-directive",
    /*signHost=*/false, /*signDefaultHeadersOnly=*/true, /*canonicalUriIncludesBucket=*/true,
    /*unsignedPayloadByDefault=*/true, /*emptyQueryValueHasEquals=*/false,
    /*supportsConditionalWrites=*/false, /*forbidOverwriteHeader=*/"x-oss-forbid-overwrite"};

}  // namespace

const SigningDialect& GetSigningDialect(SignatureVersion version) {
    return version == SignatureVersion::AliyunOssV4 ? kAliyunOssV4Dialect : kAwsV4Dialect;
}

bool IsDefaultSignedHeader(const std::string& lowerName) {
    return lowerName == "content-type" || lowerName == "content-md5" ||
           StartsWith(lowerName, "x-oss-");
}

std::string BuildAuthorizationHeader(SignatureVersion version, const Credentials& credentials,
                                     const std::string& region, const std::string& datetime,
                                     const std::string& method, const std::string& canonicalUri,
                                     const std::string& canonicalQuery,
                                     const HeaderList& canonicalHeaders, const std::string& nameList,
                                     const std::string& payloadHash) {
    const SigningDialect& dialect = GetSigningDialect(version);
    if (datetime.size() < 8) throw std::invalid_argument("r2: invalid signing date");
    const std::string dateStamp = datetime.substr(0, 8);

    std::string canonicalHeaderLines;
    for (const auto& header : canonicalHeaders) {
        canonicalHeaderLines += header.first;
        canonicalHeaderLines.push_back(':');
        canonicalHeaderLines += header.second;
        canonicalHeaderLines.push_back('\n');
    }

    std::string canonicalRequest;
    canonicalRequest.reserve(canonicalUri.size() + canonicalQuery.size() +
                             canonicalHeaderLines.size() + nameList.size() + 256);
    canonicalRequest += method;
    canonicalRequest.push_back('\n');
    canonicalRequest += canonicalUri;
    canonicalRequest.push_back('\n');
    canonicalRequest += canonicalQuery;
    canonicalRequest.push_back('\n');
    canonicalRequest += canonicalHeaderLines;
    canonicalRequest.push_back('\n');
    canonicalRequest += nameList;
    canonicalRequest.push_back('\n');
    canonicalRequest += payloadHash;

    const std::string scope =
        dateStamp + "/" + region + "/" + dialect.product + "/" + dialect.scopeTerminator;
    const std::string stringToSign = std::string(dialect.algorithm) + "\n" + datetime + "\n" +
                                     scope + "\n" + Sha256Hex(canonicalRequest);

    const std::string kDate =
        HmacSha256Raw(std::string(dialect.keyPrefix) + credentials.secretAccessKey, dateStamp);
    const std::string kRegion = HmacSha256Raw(kDate, region);
    const std::string kProduct = HmacSha256Raw(kRegion, dialect.product);
    const std::string kSigning = HmacSha256Raw(kProduct, dialect.scopeTerminator);
    const std::string signature = HmacSha256Hex(kSigning, stringToSign);

    if (version == SignatureVersion::AliyunOssV4) {
        std::string auth =
            std::string(dialect.algorithm) + " Credential=" + credentials.accessKeyId + "/" + scope;
        if (!nameList.empty()) auth += ",AdditionalHeaders=" + nameList;
        auth += ",Signature=" + signature;
        return auth;
    }

    return std::string(dialect.algorithm) + " Credential=" + credentials.accessKeyId + "/" + scope +
           ", SignedHeaders=" + nameList + ", Signature=" + signature;
}

// ---------------------------------------------------------------- builder

RequestBuilder::RequestBuilder(const ClientConfig& config, HttpMethod method)
    : config_(&config), method_(method), pathStyle_(config.usePathStyle) {}

RequestBuilder& RequestBuilder::SetBucket(std::string bucket) {
    bucket_ = std::move(bucket);
    return *this;
}

RequestBuilder& RequestBuilder::SetKey(std::string key) {
    key_ = std::move(key);
    return *this;
}

RequestBuilder& RequestBuilder::AddQuery(std::string name, std::string value) {
    query_.push_back(QueryParam{std::move(name), std::move(value)});
    return *this;
}

RequestBuilder& RequestBuilder::AddQueryFlag(std::string name) {
    query_.push_back(QueryParam{std::move(name), std::string{}});
    return *this;
}

RequestBuilder& RequestBuilder::AddHeader(std::string name, std::string value) {
    headers_[std::move(name)] = std::move(value);
    return *this;
}

RequestBuilder& RequestBuilder::SetBody(std::string body) {
    body_ = std::move(body);
    bodyFile_.clear();
    bodyFileSize_ = 0;
    return *this;
}

RequestBuilder& RequestBuilder::SetBodyFile(std::string path, std::uint64_t size) {
    bodyFile_ = std::move(path);
    bodyFileSize_ = size;
    body_.clear();
    return *this;
}

RequestBuilder& RequestBuilder::SetDownloadFile(std::string path) {
    downloadFile_ = std::move(path);
    return *this;
}

RequestBuilder& RequestBuilder::SetProgress(ProgressCallback progress) {
    progress_ = std::move(progress);
    return *this;
}

RequestBuilder& RequestBuilder::SetPayloadHash(std::string hash) {
    payloadHashOverride_ = std::move(hash);
    return *this;
}

RequestBuilder& RequestBuilder::SetSigned(bool sign) {
    sign_ = sign;
    return *this;
}

RequestBuilder& RequestBuilder::SetPathStyle(bool pathStyle) {
    pathStyle_ = pathStyle;
    return *this;
}

std::string RequestBuilder::CanonicalUri() const {
    const ParsedEndpoint endpoint = ParseEndpoint(config_->endpoint);

    std::vector<std::string> segments;
    if (!endpoint.basePath.empty()) segments.push_back(endpoint.basePath);
    if (pathStyle_ && !bucket_.empty()) segments.push_back(UriEncode(bucket_, false));
    if (!key_.empty()) segments.push_back(UriEncode(key_, false));

    std::string uri = "/";
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i != 0) uri.push_back('/');
        uri += segments[i];
    }
    return uri;
}

std::string RequestBuilder::SigningUri() const {
    const SigningDialect& dialect = Dialect();
    if (!dialect.canonicalUriIncludesBucket) return CanonicalUri();

    // Aliyun OSS always signs "/<bucket>/<key>", regardless of the host style.
    const ParsedEndpoint endpoint = ParseEndpoint(config_->endpoint);
    std::string uri = "/";
    if (!endpoint.basePath.empty()) {
        uri += endpoint.basePath;
        uri.push_back('/');
    }
    if (!bucket_.empty()) {
        uri += UriEncode(bucket_, false);
        uri.push_back('/');
    }
    if (!key_.empty()) uri += UriEncode(key_, false);
    return uri;
}

std::string RequestBuilder::Authority() const {
    const ParsedEndpoint endpoint = ParseEndpoint(config_->endpoint);
    if (!pathStyle_ && !bucket_.empty()) {
        return bucket_ + "." + endpoint.authority;
    }
    return endpoint.authority;
}

std::string RequestBuilder::FullUrl() const {
    const ParsedEndpoint endpoint = ParseEndpoint(config_->endpoint);
    std::string url = endpoint.scheme + "://" + Authority() + CanonicalUri();
    const std::string query = BuildCanonicalQuery(query_, Dialect().emptyQueryValueHasEquals);
    if (!query.empty()) {
        url.push_back('?');
        url += query;
    }
    return url;
}

std::string RequestBuilder::PayloadHash() const {
    if (!payloadHashOverride_.empty()) return payloadHashOverride_;
    if (!bodyFile_.empty()) {
        bool ok = false;
        const std::string hash = Sha256HexFile(bodyFile_, ok);
        return ok ? hash : std::string(kEmptySha256);
    }
    if (!body_.empty()) return Sha256Hex(body_);
    return kEmptySha256;
}

HttpRequest RequestBuilder::Build() const {
    // NOTE: the signed `host` header must be exactly the authority that ends up
    // in the URL. For virtual-hosted addressing that includes the bucket
    // prefix, so it has to go through Authority() and not through the bare
    // endpoint authority (otherwise every bucket-scoped request is rejected
    // with SignatureDoesNotMatch).
    const SigningDialect& dialect = Dialect();
    const std::string host = Authority();
    const std::string datetime = CurrentAmzDate();
    const std::string payloadHash =
        (dialect.unsignedPayloadByDefault && payloadHashOverride_.empty())
            ? std::string("UNSIGNED-PAYLOAD")
            : PayloadHash();

    HeaderMap headers = headers_;
    headers[dialect.payloadHashHeader] = payloadHash;
    headers[dialect.dateHeader] = datetime;
    if (!config_->credentials.sessionToken.empty()) {
        headers[dialect.tokenHeader] = config_->credentials.sessionToken;
    }

    // Aliyun OSS derives the canonical headers from the request it actually
    // receives, while cpr/libcurl injects a default
    // "Content-Type: application/x-www-form-urlencoded" for every request it
    // treats as having a body (all PUT/POST here). Pin an explicit value so the
    // signed headers match what is sent on the wire.
    if (dialect.signDefaultHeadersOnly && headers.find("Content-Type") == headers.end() &&
        (method_ == HttpMethod::Put || method_ == HttpMethod::Post)) {
        headers["Content-Type"] = "application/octet-stream";
    }

    HeaderList headerList;
    headerList.reserve(headers.size());
    for (const auto& header : headers) {
        headerList.emplace_back(ToLowerAscii(header.first), TrimAscii(header.second));
    }

    if (sign_) {
        HeaderList canonicalHeaders;
        HeaderList additionalHeaders;  // OSS: signed headers that are not default-signed
        if (dialect.signDefaultHeadersOnly) {
            // OSS signs content-type / content-md5 / x-oss-* by default (host is not
            // signed); anything else may be declared as an additional header.
            for (const auto& header : headerList) {
                if (header.second.empty()) continue;
                if (IsDefaultSignedHeader(header.first)) canonicalHeaders.push_back(header);
                else additionalHeaders.push_back(header);
            }
            // The canonical request body carries the union of both groups.
            canonicalHeaders.insert(canonicalHeaders.end(), additionalHeaders.begin(),
                                    additionalHeaders.end());
        } else {
            canonicalHeaders.reserve(headerList.size() + 1);
            canonicalHeaders.emplace_back("host", host);
            for (const auto& header : headerList) canonicalHeaders.push_back(header);
        }

        const auto byName = [](const HeaderList::value_type& a, const HeaderList::value_type& b) {
            return a.first < b.first;
        };
        std::sort(canonicalHeaders.begin(), canonicalHeaders.end(), byName);
        std::sort(additionalHeaders.begin(), additionalHeaders.end(), byName);

        // AWS lists every signed header, OSS only the additional ones.
        const HeaderList& listedHeaders =
            dialect.signDefaultHeadersOnly ? additionalHeaders : canonicalHeaders;
        std::string nameList;
        for (const auto& header : listedHeaders) {
            if (!nameList.empty()) nameList.push_back(';');
            nameList += header.first;
        }

        headers["Authorization"] = BuildAuthorizationHeader(
            config_->signatureVersion, config_->credentials, config_->region, datetime,
            MethodToString(method_), SigningUri(),
            BuildCanonicalQuery(query_, dialect.emptyQueryValueHasEquals), canonicalHeaders, nameList,
            payloadHash);
    }

    HttpRequest request;
    request.method = method_;
    request.url = FullUrl();
    for (const auto& header : headers) request.headers[header.first] = header.second;
    request.body = body_;
    request.bodyFilePath = bodyFile_;
    request.bodyFileSize = bodyFileSize_;
    request.downloadToFile = downloadFile_;
    request.progress = progress_;

    request.connectTimeoutMs = config_->network.connectTimeoutMs;
    request.timeoutMs = config_->network.requestTimeoutMs;
    request.verifySsl = config_->network.verifySsl;
    request.caBundlePath = config_->network.caBundlePath;
    request.caPath = config_->network.caPath;
    request.proxy = config_->network.proxy;
    request.proxyUsername = config_->network.proxyUsername;
    request.proxyPassword = config_->network.proxyPassword;
    request.userAgent = config_->userAgent;
    request.verbose = config_->network.verbose;
    request.resolveEntries = config_->network.resolveEntries;
    return request;
}

// ---------------------------------------------------------------- presign

Result<std::string> MakePresignedUrl(const ClientConfig& config, HttpMethod method,
                                     const std::string& bucket, const std::string& key,
                                     const QueryList& query, const HeaderList& extraHeaders,
                                     const std::string& payloadHash, long expiresSeconds,
                                     bool forcePathStyle) {
    if (config.credentials.empty()) {
        return Error(ErrorCode::InvalidArgument, "presign requires configured credentials");
    }
    if (expiresSeconds <= 0 || expiresSeconds > 604800) {
        return Error(ErrorCode::InvalidArgument,
                     "presign expiry must be within 1..604800 seconds");
    }

    const SigningDialect& dialect = GetSigningDialect(config.signatureVersion);

    RequestBuilder builder(config, method);
    builder.SetBucket(bucket).SetKey(key).SetSigned(false).SetPathStyle(forcePathStyle);

    const std::string datetime = CurrentAmzDate();
    const std::string dateStamp = datetime.substr(0, 8);
    const std::string scope = dateStamp + "/" + config.region + "/" + dialect.product + "/" +
                              dialect.scopeTerminator;

    // Canonical headers and the name list differ per dialect:
    //  * AWS: every header plus host, listed in SignedHeaders.
    //  * OSS: only content-type/content-md5/x-oss-* go into the canonical headers,
    //         the remaining ones are "additional headers".
    HeaderList canonicalHeaders;
    HeaderList additionalHeaders;
    if (dialect.signDefaultHeadersOnly) {
        for (const auto& header : extraHeaders) {
            const std::string name = ToLowerAscii(header.first);
            const std::string value = TrimAscii(header.second);
            if (value.empty()) continue;
            if (IsDefaultSignedHeader(name)) canonicalHeaders.emplace_back(name, value);
            else additionalHeaders.emplace_back(name, value);
        }
    } else {
        canonicalHeaders.emplace_back("host", builder.Authority());
        for (const auto& header : extraHeaders) {
            canonicalHeaders.emplace_back(ToLowerAscii(header.first), TrimAscii(header.second));
        }
    }

    const auto byName = [](const HeaderList::value_type& a, const HeaderList::value_type& b) {
        return a.first < b.first;
    };
    std::sort(canonicalHeaders.begin(), canonicalHeaders.end(), byName);
    std::sort(additionalHeaders.begin(), additionalHeaders.end(), byName);

    if (dialect.signDefaultHeadersOnly && !additionalHeaders.empty()) {
        // The OSS canonical request carries the union of both lists.
        canonicalHeaders.insert(canonicalHeaders.end(), additionalHeaders.begin(),
                                additionalHeaders.end());
        std::sort(canonicalHeaders.begin(), canonicalHeaders.end(), byName);
    }

    std::string nameList;
    const HeaderList& listedHeaders =
        dialect.signDefaultHeadersOnly ? additionalHeaders : canonicalHeaders;
    for (const auto& header : listedHeaders) {
        if (!nameList.empty()) nameList.push_back(';');
        nameList += header.first;
    }

    QueryList allQuery = query;
    if (dialect.signDefaultHeadersOnly) {
        allQuery.push_back(QueryParam{"x-oss-signature-version", dialect.algorithm});
        allQuery.push_back(QueryParam{"x-oss-credential", config.credentials.accessKeyId + "/" + scope});
        allQuery.push_back(QueryParam{"x-oss-date", datetime});
        allQuery.push_back(QueryParam{"x-oss-expires", std::to_string(expiresSeconds)});
        if (!config.credentials.sessionToken.empty()) {
            allQuery.push_back(QueryParam{"x-oss-security-token", config.credentials.sessionToken});
        }
        if (!nameList.empty()) {
            allQuery.push_back(QueryParam{"x-oss-additional-headers", nameList});
        }
    } else {
        allQuery.push_back(QueryParam{"X-Amz-Algorithm", dialect.algorithm});
        allQuery.push_back(QueryParam{"X-Amz-Credential", config.credentials.accessKeyId + "/" + scope});
        allQuery.push_back(QueryParam{"X-Amz-Date", datetime});
        allQuery.push_back(QueryParam{"X-Amz-Expires", std::to_string(expiresSeconds)});
        if (!config.credentials.sessionToken.empty()) {
            allQuery.push_back(QueryParam{"X-Amz-Security-Token", config.credentials.sessionToken});
        }
        allQuery.push_back(QueryParam{"X-Amz-SignedHeaders", nameList});
    }

    const std::string effectivePayloadHash =
        payloadHash.empty() ? std::string("UNSIGNED-PAYLOAD") : payloadHash;
    const std::string canonicalQuery =
        BuildCanonicalQuery(allQuery, dialect.emptyQueryValueHasEquals);
    const std::string signingUri = builder.SigningUri();

    const std::string authorization = BuildAuthorizationHeader(
        config.signatureVersion, config.credentials, config.region, datetime, MethodToString(method),
        signingUri, canonicalQuery, canonicalHeaders, nameList, effectivePayloadHash);

    // Extract the signature from the Authorization header value.
    const std::string marker = "Signature=";
    const std::size_t pos = authorization.rfind(marker);
    if (pos == std::string::npos) {
        return Error(ErrorCode::InternalError, "failed to compute presigned signature");
    }
    const std::string signature = authorization.substr(pos + marker.size());

    const ParsedEndpoint endpoint = ParseEndpoint(config.endpoint);
    const char* signatureParam =
        dialect.signDefaultHeadersOnly ? "&x-oss-signature=" : "&X-Amz-Signature=";
    std::string url = endpoint.scheme + "://" + builder.Authority() + builder.CanonicalUri() + "?" +
                      canonicalQuery + signatureParam + signature;
    return url;
}

} // namespace r2::detail
