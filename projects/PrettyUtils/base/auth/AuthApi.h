#pragma once
#include "nlohmann/json.hpp"
#include "PrettyUtils/base/webservice/HttpRequestMgr.h"

namespace prettytext_auth {

using json = nlohmann::json;

struct Result {
  bool ok = false;
  int status = 0;
  json body = json::object();
  std::string error;
};

inline std::string TrimTrailingSlash(std::string value) {
  while (!value.empty() && value.back() == '/') value.pop_back();
  return value;
}

/** "https://host/api/v1" -> "https://host" */
inline std::string AuthBaseFromSyncUrl(const std::string& syncUrl) {
  const std::string trimmed = TrimTrailingSlash(syncUrl);
  const std::string marker = "/api/v1";
  const auto pos = trimmed.find(marker);
  if (pos != std::string::npos) return trimmed.substr(0, pos);
  return trimmed;
}

/** "https://host" -> "https://host/api/v1" */
inline std::string SyncUrlFromAuthBase(const std::string& authBase) {
  return TrimTrailingSlash(authBase) + "/api/v1";
}

inline std::string JsonString(const json& object, const char* key) {
  if (!object.is_object()) return std::string();
  const auto it = object.find(key);
  return (it != object.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

/** ISO-8601 "2026-01-02T03:04:05.000Z" -> milliseconds since the Unix epoch. */
inline int64_t ParseIso8601Ms(const std::string& value) {
  if (value.size() < 19) return 0;
  std::tm tm{};
  tm.tm_year = std::atoi(value.substr(0, 4).c_str()) - 1900;
  tm.tm_mon = std::atoi(value.substr(5, 2).c_str()) - 1;
  tm.tm_mday = std::atoi(value.substr(8, 2).c_str());
  tm.tm_hour = std::atoi(value.substr(11, 2).c_str());
  tm.tm_min = std::atoi(value.substr(14, 2).c_str());
  tm.tm_sec = std::atoi(value.substr(17, 2).c_str());
  const std::time_t seconds = _mkgmtime(&tm);
  if (seconds <= 0) return 0;
  int64_t millis = value.size() >= 23 ? std::atoi(value.substr(20, 3).c_str()) : 0;
  return static_cast<int64_t>(seconds) * 1000 + millis;
}

inline Result Request(const char* method, const std::string& baseUrl, const std::string& path,
                      const json& body, const std::string& accessToken = std::string()) {
  PrettyUtil::HttpRequestParas paras;
  paras.reqType = (std::string(method) == "GET")
                      ? PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_GET
                      : PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_POST;
  paras.url = TrimTrailingSlash(baseUrl) + path;
  paras.headers["Accept"] = "application/json";
  paras.headers["Content-Type"] = "application/json";
  if (!accessToken.empty()) paras.headers["Authorization"] = "Bearer " + accessToken;
  if (paras.reqType != PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_GET) {
    paras.body = body.is_null() ? std::string("{}") : body.dump();
  }
  paras.timeout = 20000;

  PrettyUtil::HttpResponse response;
  const bool sent = PrettyUtil::HttpRequestMgr::Singleton().SendRequestSync(paras, response);

  Result out;
  out.status = response.httpStatus;
  out.ok = sent && response.errorCode == PrettyUtil::ErrorCode::OK &&
           response.httpStatus >= 200 && response.httpStatus < 300;

  if (!response.response.empty()) {
    json parsed = json::parse(response.response, nullptr, false);
    if (!parsed.is_discarded()) out.body = std::move(parsed);
  }

  if (!out.ok) {
    const std::string code = JsonString(out.body, "error");
    if (!code.empty()) out.error = code;
    else if (!response.errorMessage.empty()) out.error = response.errorMessage;
    else out.error = "request failed";
  }
  return out;
}

inline Result Register(const std::string& baseUrl, const std::string& email,
                       const std::string& password, const std::string& displayName) {
  json body = { { "email", email }, { "password", password } };
  if (!displayName.empty()) body["display_name"] = displayName;
  return Request("POST", baseUrl, "/auth/register", body);
}

inline Result Login(const std::string& baseUrl, const std::string& email,
                    const std::string& password, const std::string& deviceId) {
  json body = { { "email", email }, { "password", password } };
  if (!deviceId.empty()) body["device_id"] = deviceId;
  return Request("POST", baseUrl, "/auth/login", body);
}

inline Result Refresh(const std::string& baseUrl, const std::string& refreshToken) {
  return Request("POST", baseUrl, "/auth/refresh", { { "refresh_token", refreshToken } });
}

inline Result Logout(const std::string& baseUrl, const std::string& refreshToken) {
  return Request("POST", baseUrl, "/auth/logout", { { "refresh_token", refreshToken } });
}

inline Result ForgotPassword(const std::string& baseUrl, const std::string& email) {
  return Request("POST", baseUrl, "/auth/password/forgot", { { "email", email } });
}

inline Result ResetPassword(const std::string& baseUrl, const std::string& token,
                            const std::string& newPassword) {
  return Request("POST", baseUrl, "/auth/password/reset",
                 { { "token", token }, { "new_password", newPassword } });
}

inline Result Me(const std::string& baseUrl, const std::string& accessToken) {
  return Request("GET", baseUrl, "/auth/me", json(), accessToken);
}

}  // namespace prettytext_auth
