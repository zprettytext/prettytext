#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "PrettyUtils/PrettyUtilsDefine.h"

namespace syncdb {

using json = nlohmann::json;

struct Config {
  // Local SQLite file path.
  std::string db_path = "remote_sync_app.db";
  // Sync service base url, e.g. http://127.0.0.1:3103/api/v1
  std::string server_url;
  // Bearer token mapping to a server account.
  std::string auth_token;
  // Called on HTTP 401 from the sync thread to rotate `auth_token` in place.
  std::function<bool(std::string& token)> auth_refresh;
  // Device id; auto-generated and persisted when empty.
  std::string device_id;
  // Per-batch pull/push limit.
  int batch_limit = 500;
  // Interval between scheduled background sync rounds in milliseconds.
  int poll_interval_ms = 5000;
  // Settled outbox rows older than this are dropped after a successful round.
  int64_t history_retain_ms = 7LL * 24 * 60 * 60 * 1000;
};

struct SyncStats {
  bool ok = false;
  std::string error;
  int pulled = 0;     // remote changes applied in this run
  // Of `pulled`: changes written here and sent back by the server. A UI that
  // follows remote edits compares `pulled > echoed`.
  int echoed = 0;
  int pushed = 0;     // local changes accepted by the server in this run
  int conflicts = 0;  // version races met (local edit rebased and retried)
  int pruned = 0;     // settled outbox rows removed in this run
  // The store adopted the server's snapshot instead of replaying history. Nothing
  // came through the change log, so a UI following these rounds still has to
  // reload: `pulled` is 0 in that case.
  bool bootstrapped = false;
};

// Multi-device sync client.
//
// - Business tables `calendars` / `apps` share a schema; each owns one tree.
// - All local writes are recorded into the single `sync` table by SQLite triggers
//   (origin=local, status=pending).
// - Applying remote changes sets sync_in_progress=1 to suppress triggers.
// - Conflict policy: optimistic version, no field merge in v1. An unsent local
//   edit that meets a newer server version is rebased onto it and pushed again a
//   few times; once that budget is spent it is parked as a conflict record
//   (see pendingConflicts) and the server's snapshot wins, so a row always
//   converges instead of being stuck as an unpushable local change.
//
// Local queries (getRow/listChildren/listSubtree) only touch local SQLite.
class PRETTYTEXT_CLASS Client {
public:
  Client();
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  // Opens the local db and creates tables/sync/triggers/state (idempotent).
  bool init(const Config& cfg, std::string* error = nullptr);

  // ---------------- local writes (triggers record into sync) ----------------

  // Inserts a node. Empty parent_id => root; empty before_id => append at the end.
  // Returns the new node id (UUIDv7), or an empty string on failure.
  std::string insertNode(const std::string& table, const json& fields,
                         const std::string& parent_id = "", const std::string& before_id = "",
                         std::string* error = nullptr);

  // Updates business fields (excluding id/version/created_at/updated_at/parent_id/sort_key/depth).
  bool updateRow(const std::string& table, const std::string& id, const json& fields,
                 std::string* error = nullptr);

  // Soft delete: sets deleted_at; the trigger records op=delete.
  bool softDelete(const std::string& table, const std::string& id, std::string* error = nullptr);

  // Moves a node under new_parent_id before before_id (empty => append at the end).
  bool moveNode(const std::string& table, const std::string& id,
                const std::string& new_parent_id, const std::string& before_id = "",
                std::string* error = nullptr);

  // ---------------- local queries ----------------

  json getRow(const std::string& table, const std::string& id, std::string* error = nullptr);
  // Direct children, ordered by (sort_key, id), excluding deleted rows.
  std::vector<json> listChildren(const std::string& table, const std::string& parent_id,
                                 std::string* error = nullptr);
  // Subtree including the node itself, via recursive CTE.
  std::vector<json> listSubtree(const std::string& table, const std::string& id,
                                std::string* error = nullptr);
  // Soft-deleted rows (deleted_at set), most recently deleted first.
  std::vector<json> listDeleted(const std::string& table, std::string* error = nullptr);
  // Clears deleted_at, bringing the row back into the normal lists.
  bool restore(const std::string& table, const std::string& id, std::string* error = nullptr);
  // Physically removes a row (used to purge from the trash view).
  bool purge(const std::string& table, const std::string& id, std::string* error = nullptr);
  // Pending conflicts (sync.status = conflict).
  std::vector<json> pendingConflicts(std::string* error = nullptr);

  // Drops outbox rows that settled at least `retainMs` ago, so the outbox does
  // not grow forever. Parked conflicts are kept: they are the only record of an
  // edit that lost a race. Returns the number of rows removed.
  int pruneSyncHistory(int64_t retainMs, std::string* error = nullptr);

  // ---------------- sync (pull then push) ----------------
  SyncStats sync();

  // Replaces the access token used by the next network round. Safe to call
  // while the background loop is running.
  void SetAuthToken(const std::string& token);

  // Notified after every sync round, manual or background, with that round's
  // stats. Fired on the sync thread outside the client lock, so the callback
  // must be short and must not call back into this client. Several features
  // can listen at once; each holds the handle returned by AddSyncListener.
  using SyncListener   = std::function<void(const SyncStats&)>;
  using SyncListenerId = uint64_t;

  // Keeps a listener for every sync round, returning a handle for removal.
  SyncListenerId AddSyncListener(SyncListener listener);
  void RemoveSyncListener(SyncListenerId id);

  // Replaces every registered listener with the given one.
  void SetSyncListener(SyncListener listener);

  const std::string& deviceId() const;
  bool isOpen() const;

private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace syncdb
