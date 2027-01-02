#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace syncdb::detail {

// Rotates an expired access token on the calling thread. Returns the new token
// through `token`; false leaves the caller to report the 401.
using AuthRefresh = std::function<bool(std::string& token)>;

struct PushAck {
  std::string client_change_id;
  std::string status;  // accepted | conflict
  int64_t version = 0;
  int64_t seq = 0;
  int64_t server_ts = 0;
  std::string reason;  // stale_version | cycle
  bool has_server_data = false;
  nlohmann::json server_data;
};

struct ChangesResult {
  int64_t latest_seq = 0;
  bool has_more = false;
  std::vector<nlohmann::json> changes;
};

struct SnapshotResult {
  int64_t latest_seq = 0;
  std::vector<nlohmann::json> rows;
  /** The server has no `/snapshot`: the caller should fall back to replaying. */
  bool missing = false;
};

// POST <serverUrl>/push
bool pushChanges(const std::string& serverUrl, std::string& authToken,
                 const AuthRefresh& refresh, const std::string& deviceId,
                 const std::vector<nlohmann::json>& changes,
                 std::vector<PushAck>& acks, std::string& err);

// GET <serverUrl>/changes?since=&limit=
bool pullChanges(const std::string& serverUrl, std::string& authToken,
                 const AuthRefresh& refresh, int64_t since, int limit,
                 ChangesResult& out, std::string& err);

// GET <serverUrl>/snapshot?table=
bool fetchSnapshot(const std::string& serverUrl, std::string& authToken,
                   const AuthRefresh& refresh, const std::string& table,
                   SnapshotResult& out, std::string& err);

}  // namespace syncdb::detail
