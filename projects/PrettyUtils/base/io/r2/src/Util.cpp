#include "Internal.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace r2::detail {

// ---------------------------------------------------------------- strings

bool CaseInsensitiveLess::operator()(const std::string& a, const std::string& b) const noexcept {
    return std::lexicographical_compare(
        a.begin(), a.end(), b.begin(), b.end(),
        [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
}

std::string UriEncode(const std::string& value, bool encodeSlash) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (unsigned char c : value) {
        const bool unreserved = std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved || (c == '/' && !encodeSlash)) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string UriDecode(const std::string& value) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            const int hi = hexVal(value[i + 1]);
            const int lo = hexVal(value[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

std::string ToLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string TrimAscii(const std::string& value) {
    std::size_t b = 0;
    std::size_t e = value.size();
    while (b < e && std::isspace(static_cast<unsigned char>(value[b])) != 0) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(value[e - 1])) != 0) --e;
    return value.substr(b, e - b);
}

bool StartsWith(const std::string& value, const std::string& prefix) {
    return value.size() >= prefix.size() && value.compare(0, prefix.size(), prefix) == 0;
}

std::string HexEncode(const unsigned char* data, std::size_t len) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

std::string SanitizeXml(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            case '\r': break; // XML 1.0 forbids a bare CR
            default:
                if (static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\t') break;
                out.push_back(c);
        }
    }
    return out;
}

std::string StripQuotes(std::string value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

std::string QuoteEtagConstraint(const std::string& value) {
    if (value.empty() || value == "*") return value;
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') return value;
    return "\"" + value + "\"";
}

std::uint64_t ParseUint64(const std::string& value) {
    if (value.empty()) return 0;
    return static_cast<std::uint64_t>(std::strtoull(value.c_str(), nullptr, 10));
}

// ---------------------------------------------------------------- hashing

const char* const kEmptySha256 =
    "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";

std::string Sha256Hex(const void* data, std::size_t len) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx == nullptr) return {};
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, data, len);
    EVP_DigestFinal_ex(ctx, digest, &digestLen);
    EVP_MD_CTX_free(ctx);
    return HexEncode(digest, digestLen);
}

std::string Sha256Hex(const std::string& data) { return Sha256Hex(data.data(), data.size()); }

std::string Sha256HexFile(const std::string& path, bool& ok) {
    ok = false;
    // The path is UTF-8; a narrow ifstream would use the ANSI code page and fail
    // to open non-ASCII names on Windows, signing an empty payload by mistake.
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return {};

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx == nullptr) return {};
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);

    std::vector<char> buffer(64 * 1024);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) EVP_DigestUpdate(ctx, buffer.data(), static_cast<std::size_t>(got));
    }
    const bool failed = in.bad();
    EVP_DigestFinal_ex(ctx, digest, &digestLen);
    EVP_MD_CTX_free(ctx);
    if (failed) return {};
    ok = true;
    return HexEncode(digest, digestLen);
}

std::string HmacSha256Raw(const std::string& key, const std::string& data) {
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int outLen = 0;
    HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(data.data()), data.size(), out, &outLen);
    return std::string(reinterpret_cast<char*>(out), outLen);
}

std::string HmacSha256Hex(const std::string& key, const std::string& data) {
    const std::string raw = HmacSha256Raw(key, data);
    return HexEncode(reinterpret_cast<const unsigned char*>(raw.data()), raw.size());
}

std::string Base64Encode(const unsigned char* data, std::size_t len) {
    if (len == 0) return {};
    const std::size_t outLen = 4 * ((len + 2) / 3);
    std::string out(outLen, '\0');
    const int written = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data,
                                        static_cast<int>(len));
    out.resize(static_cast<std::size_t>(written));
    return out;
}

std::string Md5Base64(const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    EVP_Digest(data.data(), data.size(), digest, &digestLen, EVP_md5(), nullptr);
    return Base64Encode(digest, digestLen);
}

// ---------------------------------------------------------------- time

namespace {
std::tm UtcNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    return tm;
}
} // namespace

std::string CurrentAmzDate() {
    const std::tm tm = UtcNow();
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%04d%02d%02dT%02d%02d%02dZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buffer;
}

std::string CurrentDateStamp() {
    const std::tm tm = UtcNow();
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%04d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday);
    return buffer;
}

// ---------------------------------------------------------------- url

ParsedEndpoint ParseEndpoint(const std::string& endpoint) {
    ParsedEndpoint parsed;
    std::string rest = TrimAscii(endpoint);
    if (rest.empty()) {
        throw std::invalid_argument("r2: ClientConfig::endpoint is empty");
    }

    const std::size_t schemePos = rest.find("://");
    if (schemePos != std::string::npos) {
        parsed.scheme = ToLowerAscii(rest.substr(0, schemePos));
        rest = rest.substr(schemePos + 3);
    }

    const std::size_t slashPos = rest.find('/');
    std::string authority = slashPos == std::string::npos ? rest : rest.substr(0, slashPos);
    std::string path = slashPos == std::string::npos ? std::string{} : rest.substr(slashPos);

    // strip query / fragment accidentally present in the configured endpoint
    for (const char sep : {'?', '#'}) {
        const std::size_t pos = authority.find(sep);
        if (pos != std::string::npos) authority = authority.substr(0, pos);
    }
    while (!authority.empty() && authority.back() == '/') authority.pop_back();

    if (!authority.empty() && authority.front() == '[') { // IPv6 literal
        const std::size_t end = authority.find(']');
        if (end != std::string::npos) {
            parsed.host = authority.substr(0, end + 1);
            if (end + 1 < authority.size() && authority[end + 1] == ':') {
                parsed.port = authority.substr(end + 2);
            }
        } else {
            parsed.host = authority;
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            parsed.host = authority.substr(0, colon);
            parsed.port = authority.substr(colon + 1);
        } else {
            parsed.host = authority;
        }
    }

    // Drop default ports so that the signed Host header always matches what
    // libcurl actually sends.
    if ((parsed.scheme == "http" && parsed.port == "80") ||
        (parsed.scheme == "https" && parsed.port == "443")) {
        parsed.port.clear();
    }
    parsed.authority = parsed.host + (parsed.port.empty() ? std::string{} : ":" + parsed.port);

    // normalise base path
    while (!path.empty() && path.front() == '/') path.erase(path.begin());
    while (!path.empty() && path.back() == '/') path.pop_back();
    parsed.basePath = path;
    return parsed;
}

const char* MethodToString(HttpMethod method) noexcept {
    switch (method) {
        case HttpMethod::Get: return "GET";
        case HttpMethod::Post: return "POST";
        case HttpMethod::Put: return "PUT";
        case HttpMethod::Head: return "HEAD";
        case HttpMethod::Delete: return "DELETE";
    }
    return "GET";
}

} // namespace r2::detail
