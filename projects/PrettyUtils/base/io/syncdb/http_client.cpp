#include "stdafx.h"
#include "http_client.h"

#include "PrettyUtils/base/webservice/HttpRequestMgr.h"

namespace syncdb::detail {

namespace {

std::string joinUrl(const std::string& base, const std::string& suffix) {
  std::string b = base;
  while (!b.empty() && b.back() == '/') b.pop_back();
  return b + suffix;
}

// Blocking HTTP call through the shared PrettyUtil::HttpRequestMgr.
// `isPost` selects POST (with body) or GET. A 401 rotates the token on the
// calling thread and retries once; `authToken` is updated so later requests in
// the same sync round use the new token too.
bool doRequest(bool isPost, const std::string& url, std::string& authToken,
               const AuthRefresh& refresh, const std::string& body,
               int& status, std::string& respBody, std::string& err) {
  auto send = [&]() {
    PrettyUtil::HttpRequestParas paras;
    paras.reqType = isPost ? PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_POST
                           : PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_GET;
    paras.url     = url;
    paras.body    = body;
    paras.timeout = 30000;
    paras.headers["Accept"] = "application/json";
    if (isPost) {
      paras.headers["Content-Type"] = "application/json";
    }
    if (!authToken.empty()) {
      paras.headers["Authorization"] = "Bearer " + authToken;
    }

    PrettyUtil::HttpResponse response;
    if (!PrettyUtil::HttpRequestMgr::Singleton().SendRequestSync(paras, response)) {
      err = "http request failed: " + response.errorMessage;
      return false;
    }

    status   = response.httpStatus;
    respBody = std::move(response.response);
    return true;
  };

  if (!send()) return false;
  if (status == 401 && refresh) {
    std::string refreshed;
    if (!refresh(refreshed) || refreshed.empty()) {
      err = "unauthorized (token refresh failed)";
      return false;
    }
    authToken = refreshed;
    if (!send()) return false;
  }
  return true;
}

}  // namespace

bool pushChanges(const std::string& serverUrl, std::string& authToken,
                 const AuthRefresh& refresh, const std::string& deviceId,
                 const std::vector<nlohmann::json>& changes,
                 std::vector<PushAck>& acks, std::string& err) {
  nlohmann::json body;
  body["device_id"] = deviceId;
  body["changes"] = changes;

  int status = 0;
  std::string resp;
  if (!doRequest(true, joinUrl(serverUrl, "/push"), authToken, refresh, body.dump(), status, resp,
                 err))
    return false;
  if (status != 200) {
    err = "push HTTP " + std::to_string(status) + ": " + resp;
    return false;
  }

  nlohmann::json j = nlohmann::json::parse(resp, nullptr, false);
  if (j.is_discarded() || !j.contains("results")) {
    err = "push: invalid JSON response: " + resp;
    return false;
  }
  for (const auto& r : j["results"]) {
    PushAck a;
    a.client_change_id = r.value("client_change_id", "");
    a.status = r.value("status", "");
    a.version = r.value("version", (int64_t)0);
    a.seq = r.value("seq", (int64_t)0);
    a.server_ts = r.value("server_ts", (int64_t)0);
    a.reason = r.value("reason", "");
    if (r.contains("server_data") && !r["server_data"].is_null()) {
      a.has_server_data = true;
      a.server_data = r["server_data"];
    }
    acks.push_back(std::move(a));
  }
  return true;
}

bool pullChanges(const std::string& serverUrl, std::string& authToken,
                 const AuthRefresh& refresh, int64_t since, int limit,
                 ChangesResult& out, std::string& err) {
  const std::string url = joinUrl(
      serverUrl, "/changes?since=" + std::to_string(since) + "&limit=" + std::to_string(limit));

  int status = 0;
  std::string resp;
  if (!doRequest(false, url, authToken, refresh, "", status, resp, err)) return false;
  if (status != 200) {
    err = "changes HTTP " + std::to_string(status) + ": " + resp;
    return false;
  }

  nlohmann::json j = nlohmann::json::parse(resp, nullptr, false);
  if (j.is_discarded() || !j.contains("changes")) {
    err = "changes: invalid JSON response: " + resp;
    return false;
  }
  out.latest_seq = j.value("latest_seq", (int64_t)0);
  out.has_more = j.value("has_more", false);
  for (const auto& c : j["changes"]) out.changes.push_back(c);
  return true;
}

bool fetchSnapshot(const std::string& serverUrl, std::string& authToken,
                   const AuthRefresh& refresh, const std::string& table,
                   SnapshotResult& out, std::string& err) {
  const std::string url = joinUrl(serverUrl, "/snapshot?table=" + table);

  int status = 0;
  std::string resp;
  if (!doRequest(false, url, authToken, refresh, "", status, resp, err)) return false;
  // An older server has no /snapshot; that is a fallback, not a failure.
  if (status == 404 || status == 400) {
    out.missing = true;
    return false;
  }
  if (status != 200) {
    err = "snapshot HTTP " + std::to_string(status) + ": " + resp;
    return false;
  }

  nlohmann::json j = nlohmann::json::parse(resp, nullptr, false);
  if (j.is_discarded() || !j.contains("rows")) {
    err = "snapshot: invalid JSON response: " + resp;
    return false;
  }
  out.latest_seq = j.value("latest_seq", (int64_t)0);
  for (const auto& r : j["rows"]) out.rows.push_back(r);
  return true;
}

}  // namespace syncdb::detail
