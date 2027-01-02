#include "syncdb.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <sstream>

#include "engine.h"
#include "fraction.h"
#include "http_client.h"
#include "internal.h"
#include "schema.h"

namespace syncdb {

using detail::Db;
using detail::Stmt;

namespace {

// Converts the current Stmt row into JSON (json columns are parsed).
json rowToJson(Stmt& st) {
  json o = json::object();
  for (int i = 0; i < st.columnCount(); ++i) {
    const std::string name = st.columnName(i);
    const int type = st.columnType(i);
    if (type == SQLITE_NULL) {
      o[name] = nullptr;
      continue;
    }
    if (type == SQLITE_INTEGER) {
      o[name] = st.columnInt64(i);
      continue;
    }
    if (type == SQLITE_FLOAT) {
      o[name] = st.columnDouble(i);
      continue;
    }
    const std::string text = st.columnText(i);
    if (detail::isJsonColumn(name)) {
      json parsed = json::parse(text, nullptr, false);
      o[name] = parsed.is_discarded() ? json(text) : parsed;
    } else {
      o[name] = text;
    }
  }
  return o;
}

bool bindBizValue(Stmt& st, int idx, const std::string& col, const json& fields) {
  if (detail::isJsonColumn(col)) {
    std::string v;
    if (fields.contains(col) && !fields[col].is_null()) v = fields[col].dump();
    else v = (col == "tags") ? "[]" : "{}";
    return st.bindText(idx, v);
  }
  if (!fields.contains(col) || fields[col].is_null()) return st.bindNull(idx);
  const json& v = fields[col];
  if (v.is_boolean()) return st.bindInt(idx, v.get<bool>() ? 1 : 0);
  if (v.is_number_integer()) return st.bindInt(idx, v.get<int64_t>());
  if (v.is_number_unsigned()) return st.bindInt(idx, static_cast<int64_t>(v.get<uint64_t>()));
  if (v.is_number_float()) return st.bindDouble(idx, v.get<double>());
  if (v.is_string()) return st.bindText(idx, v.get<std::string>());
  return st.bindText(idx, v.dump());
}

}  // namespace

class Client::Impl {
public:
  Config cfg;
  Db db;
  std::string deviceId;
  bool inited = false;

  // Serializes access to the single sqlite3 connection between the UI thread and the
  // background sync task.
  std::mutex mu;
  // Serializes whole sync rounds (background timer and manual sync_now). Distinct
  // from `mu`: `mu` is only held for a round's short db sections, so local
  // readers never wait on the blocking network calls.
  std::mutex syncMu;
  // Guards cfg.auth_token: a 401 refresh task replaces it while a round runs.
  std::mutex tokenMu;
  std::vector<std::pair<SyncListenerId, SyncListener>> listeners_;
  SyncListenerId nextListenerId_ = 1;

  ~Impl() {
    db.close();
  }

  bool init(const Config& c, std::string* err) {
    cfg = c;
    // A re-open (account switch) must not leave the client usable against the
    // previous database if opening the new one fails.
    inited = false;
    if (!db.open(cfg.db_path, err)) return false;
    db.exec("PRAGMA journal_mode=WAL", nullptr);
    db.exec("PRAGMA synchronous=NORMAL", nullptr);
    db.exec("PRAGMA busy_timeout=5000", nullptr);
    db.exec("PRAGMA foreign_keys=OFF", nullptr);

    std::string did = cfg.device_id.empty() ? detail::uuidV7() : cfg.device_id;
    if (!detail::ensureSchema(db, did, err)) return false;
    // Prefer the device_id persisted in the db.
    std::string stored;
    if (detail::getState(db, "device_id", stored) && !stored.empty()) did = stored;
    deviceId = did;

    inited = true;
    // Housekeeping on open as well: a device that is still offline should not
    // accumulate settled outbox rows either.
    pruneHistoryLocked(cfg.history_retain_ms, nullptr);
    return true;
  }

  // ---------------- local writes ----------------

  bool parentDepth(const std::string& table, const std::string& parentId, int64_t& depth,
                   std::string* err) {
    depth = 0;
    if (parentId.empty()) return true;
    Stmt st;
    const std::string sql = "SELECT depth FROM " + detail::quoteIdent(table) + " WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindText(1, parentId);
    auto sr = st.step();
    if (sr == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    if (sr == Stmt::StepResult::Row) depth = st.columnInt64(0) + 1;
    return true;
  }

  // Computes the sort_key needed to insert at (parent, beforeId).
  bool computeSortKey(const std::string& table, const std::string& parentId,
                      const std::string& beforeId, std::string& key, std::string* err) {
    const std::string parentCond = parentId.empty() ? "parent_id IS NULL" : "parent_id = ?";
    try {
      if (beforeId.empty()) {
        Stmt st;
        const std::string sql = "SELECT sort_key FROM " + detail::quoteIdent(table) + " WHERE " +
                                parentCond +
                                " AND deleted_at IS NULL ORDER BY sort_key DESC, id DESC LIMIT 1";
        if (!st.prepare(db.handle(), sql, err)) return false;
        if (!parentId.empty()) st.bindText(1, parentId);
        std::string last;
        if (st.step() == Stmt::StepResult::Row) last = st.columnText(0);
        key = detail::keyAfter(last);
        return true;
      }

      std::string beforeKey;
      {
        Stmt st;
        const std::string sql =
            "SELECT sort_key FROM " + detail::quoteIdent(table) + " WHERE id=?";
        if (!st.prepare(db.handle(), sql, err)) return false;
        st.bindText(1, beforeId);
        auto sr = st.step();
        if (sr == Stmt::StepResult::Error) {
          if (err) *err = st.lastErr();
          return false;
        }
        if (sr != Stmt::StepResult::Row) {
          key = detail::keyAfter("");
          return true;
        }
        beforeKey = st.columnText(0);
      }

      Stmt st;
      std::string sql = "SELECT sort_key FROM " + detail::quoteIdent(table) + " WHERE " +
                        parentCond +
                        " AND deleted_at IS NULL AND (sort_key < ? OR (sort_key = ? AND id < ?)) "
                        "ORDER BY sort_key DESC, id DESC LIMIT 1";
      if (!st.prepare(db.handle(), sql, err)) return false;
      int idx = 1;
      if (!parentId.empty()) st.bindText(idx++, parentId);
      st.bindText(idx++, beforeKey);
      st.bindText(idx++, beforeKey);
      st.bindText(idx++, beforeId);
      std::string prev;
      if (st.step() == Stmt::StepResult::Row) prev = st.columnText(0);
      key = detail::keyBetween(prev, beforeKey);
      return true;
    } catch (const std::exception& ex) {
      if (err) *err = std::string("fractional index: ") + ex.what();
      return false;
    }
  }

  std::string insertNode(const std::string& table, const json& fields, const std::string& parentId,
                         const std::string& beforeId, std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return {};
    }
    std::lock_guard<std::mutex> lk(mu);
    const std::string id = fields.value("id", detail::uuidV7());
    std::string key;
    if (!computeSortKey(table, parentId, beforeId, key, err)) return {};
    int64_t depth = 0;
    if (!parentDepth(table, parentId, depth, err)) return {};

    std::vector<std::string> cols = {"id", "parent_id", "sort_key", "depth"};
    for (const auto& c : detail::businessColumns()) {
      if (c == "parent_id" || c == "sort_key" || c == "depth") continue;
      cols.push_back(c);
    }
    std::ostringstream colSql, phSql;
    for (size_t i = 0; i < cols.size(); ++i) {
      if (i) {
        colSql << ",";
        phSql << ",";
      }
      colSql << detail::quoteIdent(cols[i]);
      phSql << "?";
    }

    Stmt st;
    const std::string sql = "INSERT INTO " + detail::quoteIdent(table) + " (" + colSql.str() +
                            ") VALUES (" + phSql.str() + ")";
    if (!st.prepare(db.handle(), sql, err)) return {};
    int idx = 1;
    st.bindText(idx++, id);
    if (parentId.empty()) st.bindNull(idx++);
    else st.bindText(idx++, parentId);
    st.bindText(idx++, key);
    st.bindInt(idx++, depth);
    for (const auto& c : cols) {
      if (c == "id" || c == "parent_id" || c == "sort_key" || c == "depth") continue;
      if (!bindBizValue(st, idx++, c, fields)) {
        if (err) *err = "bind failed: " + c;
        return {};
      }
    }
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return {};
    }
    return id;
  }

  bool updateRow(const std::string& table, const std::string& id, const json& fields,
                 std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return false;
    }
    std::lock_guard<std::mutex> lk(mu);
    std::vector<std::string> cols;
    for (const auto& c : detail::businessColumns()) {
      if (c == "parent_id" || c == "sort_key" || c == "depth") continue;
      if (fields.contains(c)) cols.push_back(c);
    }
    if (cols.empty()) return true;

    std::ostringstream setSql;
    for (size_t i = 0; i < cols.size(); ++i) {
      if (i) setSql << ",";
      setSql << detail::quoteIdent(cols[i]) << "=?";
    }
    Stmt st;
    const std::string sql =
        "UPDATE " + detail::quoteIdent(table) + " SET " + setSql.str() + " WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return false;
    int idx = 1;
    for (const auto& c : cols) {
      if (!bindBizValue(st, idx++, c, fields)) {
        if (err) *err = "bind failed: " + c;
        return false;
      }
    }
    st.bindText(idx++, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  bool softDelete(const std::string& table, const std::string& id, std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return false;
    }
    std::lock_guard<std::mutex> lk(mu);
    Stmt st;
    const std::string sql = "UPDATE " + detail::quoteIdent(table) +
                            " SET deleted_at=? WHERE id=? AND deleted_at IS NULL";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindInt(1, detail::nowMs());
    st.bindText(2, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  std::vector<json> listDeleted(const std::string& table, std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    std::vector<json> out;
    if (!detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return out;
    }
    Stmt st;
    const std::string sql = "SELECT * FROM " + detail::quoteIdent(table) +
                            " WHERE deleted_at IS NOT NULL ORDER BY deleted_at DESC";
    if (!st.prepare(db.handle(), sql, err)) return out;
    while (st.step() == Stmt::StepResult::Row) out.push_back(rowToJson(st));
    return out;
  }

  bool restore(const std::string& table, const std::string& id, std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return false;
    }
    std::lock_guard<std::mutex> lk(mu);
    Stmt st;
    const std::string sql = "UPDATE " + detail::quoteIdent(table) +
                            " SET deleted_at=NULL WHERE id=? AND deleted_at IS NOT NULL";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindText(1, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  bool purge(const std::string& table, const std::string& id, std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return false;
    }
    std::lock_guard<std::mutex> lk(mu);
    Stmt st;
    const std::string sql =
        "DELETE FROM " + detail::quoteIdent(table) + " WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindText(1, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  bool isDescendant(const std::string& table, const std::string& ancestorId,
                    const std::string& nodeId, bool& result, std::string* err) {
    result = false;
    Stmt st;
    const std::string sql =
        "WITH RECURSIVE sub(id) AS (SELECT id FROM " + detail::quoteIdent(table) +
        " WHERE id=? UNION ALL SELECT n.id FROM " + detail::quoteIdent(table) +
        " n JOIN sub s ON n.parent_id=s.id) SELECT 1 FROM sub WHERE id=? LIMIT 1";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindText(1, ancestorId);
    st.bindText(2, nodeId);
    auto sr = st.step();
    if (sr == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    result = (sr == Stmt::StepResult::Row);
    return true;
  }

  bool moveNode(const std::string& table, const std::string& id, const std::string& newParentId,
                const std::string& beforeId, std::string* err) {
    if (!inited || !detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return false;
    }
    std::lock_guard<std::mutex> lk(mu);

    // Cycle guard: the new parent must not be self or a descendant.
    if (!newParentId.empty()) {
      if (newParentId == id) {
        if (err) *err = "cycle: parent is self";
        return false;
      }
      bool desc = false;
      if (!isDescendant(table, id, newParentId, desc, err)) return false;
      if (desc) {
        if (err) *err = "cycle: parent is a descendant";
        return false;
      }
    }

    std::string key;
    if (!computeSortKey(table, newParentId, beforeId, key, err)) return false;
    int64_t depth = 0;
    if (!parentDepth(table, newParentId, depth, err)) return false;

    Stmt st;
    const std::string sql = "UPDATE " + detail::quoteIdent(table) +
                            " SET parent_id=?, sort_key=?, depth=? WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return false;
    if (newParentId.empty()) st.bindNull(1);
    else st.bindText(1, newParentId);
    st.bindText(2, key);
    st.bindInt(3, depth);
    st.bindText(4, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  // ---------------- local queries ----------------

  json getRow(const std::string& table, const std::string& id, std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    if (!detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return json();
    }
    Stmt st;
    const std::string sql = "SELECT * FROM " + detail::quoteIdent(table) + " WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return json();
    st.bindText(1, id);
    auto sr = st.step();
    if (sr == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return json();
    }
    if (sr != Stmt::StepResult::Row) return json();
    return rowToJson(st);
  }

  std::vector<json> listChildren(const std::string& table, const std::string& parentId,
                                 std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    std::vector<json> out;
    if (!detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return out;
    }
    Stmt st;
    const std::string parentCond = parentId.empty() ? "parent_id IS NULL" : "parent_id=?";
    const std::string sql = "SELECT * FROM " + detail::quoteIdent(table) + " WHERE " + parentCond +
                            " AND deleted_at IS NULL ORDER BY sort_key ASC, id ASC";
    if (!st.prepare(db.handle(), sql, err)) return out;
    if (!parentId.empty()) st.bindText(1, parentId);
    while (st.step() == Stmt::StepResult::Row) out.push_back(rowToJson(st));
    return out;
  }

  std::vector<json> listSubtree(const std::string& table, const std::string& id,
                                std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    std::vector<json> out;
    if (!detail::isSyncedTable(table)) {
      if (err) *err = "invalid table";
      return out;
    }
    Stmt st;
    const std::string tq = detail::quoteIdent(table);
    const std::string sql =
        "WITH RECURSIVE sub(id) AS (SELECT id FROM " + tq +
        " WHERE id=? UNION ALL SELECT n.id FROM " + tq +
        " n JOIN sub s ON n.parent_id=s.id) SELECT t.* FROM " + tq +
        " t JOIN sub ON t.id=sub.id WHERE t.deleted_at IS NULL "
        "ORDER BY t.depth ASC, t.sort_key ASC, t.id ASC";
    if (!st.prepare(db.handle(), sql, err)) return out;
    st.bindText(1, id);
    while (st.step() == Stmt::StepResult::Row) out.push_back(rowToJson(st));
    return out;
  }

  std::vector<json> pendingConflicts(std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    std::vector<json> out;
    Stmt st;
    const std::string sql =
        "SELECT local_id, entity_table, entity_id, op, base_version, data, conflict_data, "
        "created_at FROM sync WHERE status=2 ORDER BY local_id ASC";
    if (!st.prepare(db.handle(), sql, err)) return out;
    while (st.step() == Stmt::StepResult::Row) {
      json o;
      o["local_id"] = st.columnInt64(0);
      o["entity_table"] = st.columnText(1);
      o["entity_id"] = st.columnText(2);
      o["op"] = st.columnText(3);
      o["base_version"] = st.columnInt64(4);
      o["data"] = st.columnIsNull(5) ? json(nullptr) : json(st.columnText(5));
      o["server_data"] = st.columnIsNull(6) ? json(nullptr) : json(st.columnText(6));
      o["created_at"] = st.columnInt64(7);
      out.push_back(std::move(o));
    }
    return out;
  }

  // ---------------- sync ----------------

  SyncStats sync() {
    // One round at a time, while `mu` inside the round only guards db sections.
    std::lock_guard<std::mutex> roundLock(syncMu);

    std::vector<SyncListener> listeners;
    {
      std::lock_guard<std::mutex> lk(mu);
      listeners.reserve(listeners_.size());
      for (auto& entry : listeners_) listeners.push_back(entry.second);
    }

    const SyncStats stats = syncRound();

    // Notify outside every lock: the callbacks belong to the UI layer.
    for (auto& listener : listeners) {
      if (listener) listener(stats);
    }
    return stats;
  }

  void setAuthToken(const std::string& token) {
    std::lock_guard<std::mutex> lk(tokenMu);
    cfg.auth_token = token;
  }

  void setSyncListener(SyncListener listener) {
    std::lock_guard<std::mutex> lk(mu);
    listeners_.clear();
    listeners_.emplace_back(nextListenerId_++, std::move(listener));
  }

  SyncListenerId addSyncListener(SyncListener listener) {
    std::lock_guard<std::mutex> lk(mu);
    const SyncListenerId id = nextListenerId_++;
    listeners_.emplace_back(id, std::move(listener));
    return id;
  }

  void removeSyncListener(SyncListenerId id) {
    std::lock_guard<std::mutex> lk(mu);
    for (auto it = listeners_.begin(); it != listeners_.end(); ++it) {
      if (it->first == id) {
        listeners_.erase(it);
        return;
      }
    }
  }

  // One pull+push round. `mu` is taken only around db work; the blocking network
  // calls run without it, so local readers are not stalled by a sync round.
  SyncStats syncRound() {
    SyncStats stats;
    std::string e;
    std::string token;
    {
      std::lock_guard<std::mutex> lk(tokenMu);
      token = cfg.auth_token;
    }
    if (!pullLoop(token, e, stats)) {
      stats.error = e;
      return stats;
    }
    if (!pushOnce(token, e, stats)) {
      stats.error = e;
      return stats;
    }
    // Housekeeping: the outbox only has to keep what nobody has settled yet.
    {
      std::lock_guard<std::mutex> lk(mu);
      stats.pruned = pruneHistoryLocked(cfg.history_retain_ms, nullptr);
    }
    stats.ok = true;
    return stats;
  }

  // Caller holds mu.
  int pruneHistoryLocked(int64_t retainMs, std::string* err) {
    const int64_t cutoff = detail::nowMs() - (retainMs > 0 ? retainMs : 0);
    const std::string sql = std::string("DELETE FROM sync WHERE status IN (") +
                            std::to_string(detail::kAcked) + "," +
                            std::to_string(detail::kApplied) + ") AND created_at < ?";
    Stmt st;
    if (!st.prepare(db.handle(), sql, err)) return 0;
    st.bindInt(1, cutoff);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return 0;
    }
    return sqlite3_changes(db.handle());
  }

  int pruneSyncHistory(int64_t retainMs, std::string* err) {
    std::lock_guard<std::mutex> lk(mu);
    return pruneHistoryLocked(retainMs, err);
  }

  // Adopts every synced table's snapshot and points the cursor at the position it
  // was taken. Returns false with `missing` set when the server has no /snapshot.
  bool bootstrapFromSnapshot(int64_t& cursor, bool& missing, std::string& err,
                             std::string& token) {
    missing = false;
    int64_t snapshotCursor = 0;
    bool first = true;

    for (const auto& table : detail::syncedTables()) {
      detail::SnapshotResult snap;
      if (!detail::fetchSnapshot(cfg.server_url, token, cfg.auth_refresh, table, snap, err)) {
        missing = snap.missing;
        return false;
      }
      int applied = 0;
      {
        std::lock_guard<std::mutex> lk(mu);
        if (!detail::applySnapshot(db, table, snap.rows, &applied, &err)) return false;
      }
      // The change log is shared by every table, so the *lowest* position is the
      // safe one: anything after it is re-applied from the log, and a
      // re-application is a no-op once the versions match.
      snapshotCursor = first ? snap.latest_seq : std::min(snapshotCursor, snap.latest_seq);
      first = false;
    }

    {
      std::lock_guard<std::mutex> lk(mu);
      if (!detail::setState(db, "cursor", std::to_string(snapshotCursor), &err)) return false;
    }
    cursor = snapshotCursor;
    return true;
  }

  bool pullLoop(std::string& token, std::string& err, SyncStats& stats) {
    int64_t cursor = 0;
    {
      std::lock_guard<std::mutex> lk(mu);
      cursor = detail::getStateInt(db, "cursor");
    }

    // A store that has never synced starts from the server's current state rather
    // than replaying its whole change log. A pre-`/snapshot` server falls back to
    // the replay below, which is what this loop does anyway.
    if (cursor == 0) {
      bool missing = false;
      std::string bootErr;
      if (bootstrapFromSnapshot(cursor, missing, bootErr, token)) {
        stats.bootstrapped = true;
      } else if (!missing) {
        err = bootErr;
        return false;
      }
    }

    while (true) {
      detail::ChangesResult r;
      if (!detail::pullChanges(cfg.server_url, token, cfg.auth_refresh, cursor, cfg.batch_limit, r,
                               err))
        return false;
      if (r.changes.empty()) break;

      const int64_t newCursor = r.changes.back().value("seq", cursor);
      detail::AppliedStats as;
      {
        std::lock_guard<std::mutex> lk(mu);
        if (!detail::applyRemoteBatch(db, r.changes, newCursor, &as, &err)) return false;
      }
      stats.pulled += static_cast<int>(r.changes.size());
      stats.echoed += as.echoed;
      stats.conflicts += as.conflicts;
      cursor = newCursor;
      if (!r.has_more) break;
    }
    return true;
  }

  bool pushOnce(std::string& token, std::string& err, SyncStats& stats) {
    std::vector<detail::PendingGroup> groups;
    {
      std::lock_guard<std::mutex> lk(mu);
      if (!detail::buildPendingGroups(db, cfg.batch_limit, groups, &err)) return false;
    }
    if (groups.empty()) return true;

    std::vector<json> changes;
    for (const auto& g : groups) {
      json c;
      c["entity_table"] = g.entity_table;
      c["entity_id"] = g.entity_id;
      c["op"] = g.op;
      c["base_version"] = g.base_version;
      if (g.op == "delete" || !g.has_data) c["data"] = nullptr;
      else c["data"] = json::parse(g.data_json, nullptr, false);
      c["client_change_id"] = g.client_change_id;
      c["client_ts"] = g.client_ts;
      changes.push_back(std::move(c));
    }

    std::vector<detail::PushAck> acks;
    if (!detail::pushChanges(cfg.server_url, token, cfg.auth_refresh, deviceId, changes, acks, err))
      return false;

    std::map<std::string, const detail::PushAck*> ackMap;
    for (const auto& a : acks) ackMap[a.client_change_id] = &a;

    std::lock_guard<std::mutex> lk(mu);
    if (!db.exec("BEGIN IMMEDIATE", &err)) return false;
    detail::setState(db, "sync_in_progress", "1", nullptr);
    for (const auto& g : groups) {
      auto it = ackMap.find(g.client_change_id);
      if (it == ackMap.end()) continue;
      const detail::PushAck& a = *it->second;
      const bool accepted = (a.status == "accepted");
      if (!detail::applyPushOutcome(db, g, accepted, a.version, a.seq, a.server_data, a.reason,
                                    &err)) {
        db.exec("ROLLBACK", nullptr);
        detail::setState(db, "sync_in_progress", "0", nullptr);
        return false;
      }
      if (accepted) stats.pushed++;
      else stats.conflicts++;
    }
    detail::setState(db, "sync_in_progress", "0", nullptr);
    if (!db.exec("COMMIT", &err)) {
      db.exec("ROLLBACK", nullptr);
      detail::setState(db, "sync_in_progress", "0", nullptr);
      return false;
    }
    return true;
  }

};

Client::Client() : impl_(std::make_unique<Impl>()) {}
Client::~Client() = default;

bool Client::init(const Config& cfg, std::string* error) { return impl_->init(cfg, error); }
std::string Client::insertNode(const std::string& t, const json& f, const std::string& p,
                               const std::string& b, std::string* e) {
  return impl_->insertNode(t, f, p, b, e);
}
bool Client::updateRow(const std::string& t, const std::string& id, const json& f, std::string* e) {
  return impl_->updateRow(t, id, f, e);
}
bool Client::softDelete(const std::string& t, const std::string& id, std::string* e) {
  return impl_->softDelete(t, id, e);
}
bool Client::moveNode(const std::string& t, const std::string& id, const std::string& p,
                      const std::string& b, std::string* e) {
  return impl_->moveNode(t, id, p, b, e);
}
json Client::getRow(const std::string& t, const std::string& id, std::string* e) {
  return impl_->getRow(t, id, e);
}
std::vector<json> Client::listChildren(const std::string& t, const std::string& p, std::string* e) {
  return impl_->listChildren(t, p, e);
}
std::vector<json> Client::listSubtree(const std::string& t, const std::string& id, std::string* e) {
  return impl_->listSubtree(t, id, e);
}
std::vector<json> Client::listDeleted(const std::string& t, std::string* e) {
  return impl_->listDeleted(t, e);
}
bool Client::restore(const std::string& t, const std::string& id, std::string* e) {
  return impl_->restore(t, id, e);
}
bool Client::purge(const std::string& t, const std::string& id, std::string* e) {
  return impl_->purge(t, id, e);
}
std::vector<json> Client::pendingConflicts(std::string* e) {
  return impl_->pendingConflicts(e);
}
int Client::pruneSyncHistory(int64_t retainMs, std::string* e) {
  return impl_->pruneSyncHistory(retainMs, e);
}
SyncStats Client::sync() { return impl_->sync(); }
void Client::SetAuthToken(const std::string& token) { impl_->setAuthToken(token); }
void Client::SetSyncListener(SyncListener listener) { impl_->setSyncListener(std::move(listener)); }
Client::SyncListenerId Client::AddSyncListener(SyncListener listener) {
  return impl_->addSyncListener(std::move(listener));
}
void Client::RemoveSyncListener(SyncListenerId id) { impl_->removeSyncListener(id); }
const std::string& Client::deviceId() const { return impl_->deviceId; }
bool Client::isOpen() const { return impl_->inited; }

}  // namespace syncdb
