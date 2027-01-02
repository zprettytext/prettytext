#include "engine.h"

#include <sstream>

namespace syncdb::detail {

namespace {

std::string bizColumnList() {
  std::ostringstream s;
  bool first = true;
  for (const auto& c : businessColumns()) {
    if (!first) s << ",";
    first = false;
    s << quoteIdent(c);
  }
  return s.str();
}

bool bindBizValue(Stmt& st, int idx, const std::string& col, const nlohmann::json& data) {
  if (isJsonColumn(col)) {
    std::string v;
    if (data.contains(col) && !data[col].is_null()) v = data[col].dump();
    else v = (col == "tags") ? "[]" : "{}";
    return st.bindText(idx, v);
  }
  if (!data.contains(col) || data[col].is_null()) return st.bindNull(idx);
  const nlohmann::json& v = data[col];
  if (v.is_boolean()) return st.bindInt(idx, v.get<bool>() ? 1 : 0);
  if (v.is_number_integer()) return st.bindInt(idx, v.get<int64_t>());
  if (v.is_number_unsigned()) return st.bindInt(idx, static_cast<int64_t>(v.get<uint64_t>()));
  if (v.is_number_float()) return st.bindDouble(idx, v.get<double>());
  if (v.is_string()) return st.bindText(idx, v.get<std::string>());
  return st.bindText(idx, v.dump());
}

bool rowVersion(Db& db, const std::string& table, const std::string& id, int64_t& version,
                bool& exists, std::string* err) {
  exists = false;
  version = 0;
  Stmt st;
  const std::string sql = "SELECT version FROM " + quoteIdent(table) + " WHERE id=?";
  if (!st.prepare(db.handle(), sql, err)) return false;
  st.bindText(1, id);
  auto sr = st.step();
  if (sr == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  if (sr == Stmt::StepResult::Row) {
    exists = true;
    version = st.columnInt64(0);
  }
  return true;
}

bool applyRemoteInsertOrUpdate(Db& db, const std::string& table, const std::string& id,
                               int64_t version, const nlohmann::json& data, int64_t createdTs,
                               int64_t updatedTs, const std::string& deviceId, std::string* err) {
  bool exists = false;
  int64_t localVersion = 0;
  if (!rowVersion(db, table, id, localVersion, exists, err)) return false;
  if (exists && localVersion >= version) return true;  // local is not older, ignore

  const std::string tq = quoteIdent(table);
  const int64_t depth = data.value("depth", static_cast<int64_t>(0));

  if (!exists) {
    std::ostringstream sql;
    sql << "INSERT INTO " << tq
        << " (id,version,device_id,created_at,updated_at,deleted_at,depth," << bizColumnList()
        << ") VALUES (?,?,?,?,?,NULL,?";
    for (size_t i = 0; i < businessColumns().size(); ++i) sql << ",?";
    sql << ")";

    Stmt st;
    if (!st.prepare(db.handle(), sql.str(), err)) return false;
    int idx = 1;
    st.bindText(idx++, id);
    st.bindInt(idx++, version);
    st.bindText(idx++, deviceId);
    st.bindInt(idx++, createdTs);
    st.bindInt(idx++, updatedTs);
    st.bindInt(idx++, depth);
    for (const auto& col : businessColumns()) {
      if (!bindBizValue(st, idx++, col, data)) {
        if (err) *err = "bind failed: " + col;
        return false;
      }
    }
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
  } else {
    std::ostringstream sql;
    sql << "UPDATE " << tq << " SET version=?,device_id=?,updated_at=?,deleted_at=NULL,depth=?";
    for (const auto& col : businessColumns()) sql << "," << quoteIdent(col) << "=?";
    sql << " WHERE id=?";

    Stmt st;
    if (!st.prepare(db.handle(), sql.str(), err)) return false;
    int idx = 1;
    st.bindInt(idx++, version);
    st.bindText(idx++, deviceId);
    st.bindInt(idx++, updatedTs);
    st.bindInt(idx++, depth);
    for (const auto& col : businessColumns()) {
      if (!bindBizValue(st, idx++, col, data)) {
        if (err) *err = "bind failed: " + col;
        return false;
      }
    }
    st.bindText(idx++, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
  }
  return true;
}

bool applyRemoteDelete(Db& db, const std::string& table, const std::string& id, int64_t version,
                       int64_t serverTs, const std::string& deviceId, std::string* err) {
  bool exists = false;
  int64_t localVersion = 0;
  if (!rowVersion(db, table, id, localVersion, exists, err)) return false;
  if (!exists || localVersion >= version) return true;  // no local row or local not older

  Stmt st;
  const std::string sql = "UPDATE " + quoteIdent(table) +
                          " SET deleted_at=?, version=?, updated_at=?, device_id=? WHERE id=?";
  if (!st.prepare(db.handle(), sql, err)) return false;
  st.bindInt(1, serverTs);
  st.bindInt(2, version);
  st.bindInt(3, serverTs);
  st.bindText(4, deviceId);
  st.bindText(5, id);
  if (st.step() == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

// One row of a server snapshot: the whole row, tombstones included. Differs from
// a change-log row in that the tombstone is a value (`deleted_at`) rather than an
// `op`, and the row carries its own timestamps.
bool applySnapshotRow(Db& db, const std::string& table, const nlohmann::json& row,
                      std::string* err) {
  const std::string id = row.value("id", std::string());
  if (id.empty()) return true;
  const int64_t version = row.value("version", static_cast<int64_t>(0));

  bool exists = false;
  int64_t localVersion = 0;
  if (!rowVersion(db, table, id, localVersion, exists, err)) return false;
  if (exists && localVersion >= version) return true;  // local is not older, ignore

  // `deleted_at` is null (not a number) on live rows, so it needs an explicit
  // check: json::value() would throw on a null rather than fall back.
  int64_t deletedAt = 0;
  const auto deletedIt = row.find("deleted_at");
  if (deletedIt != row.end() && deletedIt->is_number_integer()) {
    deletedAt = deletedIt->get<int64_t>();
  }

  if (deletedAt > 0) {
    // A tombstone for a row this device never had is not worth storing.
    if (!exists) return true;
    Stmt st;
    const std::string sql = "UPDATE " + quoteIdent(table) +
                            " SET deleted_at=?,version=?,updated_at=?,device_id=? WHERE id=?";
    if (!st.prepare(db.handle(), sql, err)) return false;
    st.bindInt(1, deletedAt);
    st.bindInt(2, version);
    st.bindInt(3, row.value("updated_at", deletedAt));
    st.bindText(4, row.value("device_id", std::string()));
    st.bindText(5, id);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
    return true;
  }

  const int64_t createdTs = row.value("created_at", nowMs());
  const int64_t updatedTs = row.value("updated_at", createdTs);
  return applyRemoteInsertOrUpdate(db, table, id, version, row, createdTs, updatedTs,
                                   row.value("device_id", std::string()), err);
}

struct PendingRow {
  int64_t local_id = 0;
  std::string client_change_id;
  int64_t base_version = 0;
  int64_t retry_count = 0;
};

std::vector<PendingRow> pendingRowsFor(Db& db, const std::string& table, const std::string& id) {
  std::vector<PendingRow> out;
  Stmt st;
  std::string e;
  const std::string sql =
      "SELECT local_id, client_change_id, base_version, retry_count FROM sync "
      "WHERE entity_table=? AND entity_id=? AND origin=0 AND status=0 ORDER BY local_id ASC";
  if (!st.prepare(db.handle(), sql, &e)) return out;
  st.bindText(1, table);
  st.bindText(2, id);
  while (st.step() == Stmt::StepResult::Row) {
    PendingRow p;
    p.local_id = st.columnInt64(0);
    p.client_change_id = st.columnText(1);
    p.base_version = st.columnInt64(2);
    p.retry_count = st.columnInt64(3);
    out.push_back(std::move(p));
  }
  return out;
}

// True when `ccid` belongs to a change this store wrote. The push may have
// acked the outbox row already, so every status counts, not just pending.
bool isOwnChangeId(Db& db, const std::string& ccid) {
  Stmt st;
  std::string e;
  if (!st.prepare(db.handle(), "SELECT 1 FROM sync WHERE client_change_id=? LIMIT 1", &e))
    return false;
  st.bindText(1, ccid);
  return st.step() == Stmt::StepResult::Row;
}

int64_t maxRetryCount(Db& db, const std::string& table, const std::string& id) {
  Stmt st;
  std::string e;
  const std::string sql =
      "SELECT COALESCE(MAX(retry_count),0) FROM sync "
      "WHERE entity_table=? AND entity_id=? AND origin=0 AND status=0";
  if (!st.prepare(db.handle(), sql, &e)) return 0;
  st.bindText(1, table);
  st.bindText(2, id);
  if (st.step() == Stmt::StepResult::Row) return st.columnInt64(0);
  return 0;
}

// Points the local row at the server's version without touching its content, so
// the requeued change is recorded against the base the server will accept. The
// update cannot fire the sync trigger: `version` is not a business column.
bool rebaseEntityVersion(Db& db, const std::string& table, const std::string& id,
                         int64_t version, std::string* err) {
  Stmt st;
  const std::string sql = "UPDATE " + quoteIdent(table) + " SET version=? WHERE id=?";
  if (!st.prepare(db.handle(), sql, err)) return false;
  st.bindInt(1, version);
  st.bindText(2, id);
  if (st.step() == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

// Resolves the unsent local changes of one entity. `requeue` puts them back in
// the send queue against the server's version; otherwise they are parked as a
// conflict record. Either way the server snapshot that beat them is kept in
// conflict_data, so a parked edit is never lost without a trace.
bool settleLocalChanges(Db& db, const std::string& table, const std::string& id,
                        int64_t serverVersion, const std::string& serverData, bool requeue,
                        std::string* err) {
  Stmt st;
  const std::string sql = std::string("UPDATE sync SET status=") + (requeue ? "0" : "2") +
                          ", retry_count=retry_count+1, base_version=?, conflict_data=? "
                          "WHERE entity_table=? AND entity_id=? AND origin=0 AND status=0";
  if (!st.prepare(db.handle(), sql, err)) return false;
  st.bindInt(1, serverVersion);
  st.bindText(2, serverData);
  st.bindText(3, table);
  st.bindText(4, id);
  if (st.step() == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

// A newer version of the entity reached the server, so parked conflicts for it
// are superseded: mark them acked so the outbox can reclaim their rows.
bool clearSupersededConflicts(Db& db, const std::string& table, const std::string& id,
                              int64_t serverSeq, std::string* err) {
  Stmt st;
  const std::string sql =
      "UPDATE sync SET status=1, server_seq=? "
      "WHERE entity_table=? AND entity_id=? AND origin=0 AND status=2";
  if (!st.prepare(db.handle(), sql, err)) return false;
  st.bindInt(1, serverSeq);
  st.bindText(2, table);
  st.bindText(3, id);
  if (st.step() == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

bool applyOneRemote(Db& db, const nlohmann::json& ch, AppliedStats* out, std::string* err) {
  const std::string table = ch.value("entity_table", "");
  if (!isSyncedTable(table)) return true;  // unregistered table, skip
  const std::string id = ch.value("entity_id", "");
  const std::string op = ch.value("op", "");
  const int64_t version = ch.value("version", static_cast<int64_t>(0));
  const std::string ccid = ch.value("client_change_id", "");
  const int64_t serverTs = ch.value("server_ts", nowMs());
  const std::string deviceId = ch.value("device_id", "");
  const nlohmann::json data =
      (ch.contains("data") && !ch["data"].is_null()) ? ch["data"] : nlohmann::json();

  const std::vector<PendingRow> pending = pendingRowsFor(db, table, id);
  bool own = false;
  int64_t maxBase = 0;
  int64_t maxRetries = 0;
  for (const auto& p : pending) {
    if (p.client_change_id == ccid) own = true;
    if (p.base_version > maxBase) maxBase = p.base_version;
    if (p.retry_count > maxRetries) maxRetries = p.retry_count;
  }

  // A change carrying our own client id is the server echoing a local write
  // back, even when the push already settled the outbox row.
  const bool ownEcho = own || (!ccid.empty() && isOwnChangeId(db, ccid));

  // Local unsent edit + newer remote => conflict. The local edit is kept (that
  // is the policy) and rebased onto the server's version so the next push can
  // win. Once the retry budget is spent it is parked as a record and the
  // server's snapshot is applied, so the entity still converges instead of
  // staying split forever.
  if (!pending.empty() && !own && version > maxBase) {
    const std::string snapshot = data.is_null() ? std::string() : data.dump();
    if (out) out->conflicts++;
    if (maxRetries >= kMaxLocalPushRetries) {
      if (!settleLocalChanges(db, table, id, version, snapshot, false, err)) return false;
      if (op == "delete") {
        return applyRemoteDelete(db, table, id, version, serverTs, deviceId, err);
      }
      return applyRemoteInsertOrUpdate(db, table, id, version, data, serverTs, serverTs, deviceId,
                                       err);
    }
    if (!rebaseEntityVersion(db, table, id, version, err)) return false;
    return settleLocalChanges(db, table, id, version, snapshot, true, err);
  }

  bool changed = false;
  if (op == "delete") {
    if (!applyRemoteDelete(db, table, id, version, serverTs, deviceId, err)) return false;
  } else {
    if (!applyRemoteInsertOrUpdate(db, table, id, version, data, serverTs, serverTs, deviceId, err))
      return false;
  }
  changed = true;

  if (own) {
    // Own change echoed back: mark acked.
    Stmt st;
    std::string e;
    if (!st.prepare(db.handle(), "UPDATE sync SET status=1, server_seq=? WHERE client_change_id=?",
                    &e)) {
      if (err) *err = e;
      return false;
    }
    st.bindInt(1, ch.value("seq", static_cast<int64_t>(0)));
    st.bindText(2, ccid);
    if (st.step() == Stmt::StepResult::Error) {
      if (err) *err = st.lastErr();
      return false;
    }
  }
  if (out && changed) {
    out->applied++;
    if (ownEcho) out->echoed++;
  }
  return true;
}

}  // namespace

bool applyRemoteBatch(Db& db, const std::vector<nlohmann::json>& changes, int64_t newCursor,
                      AppliedStats* out, std::string* err) {
  if (out) {
    out->applied = 0;
    out->conflicts = 0;
    out->echoed = 0;
  }

  std::string e;
  if (!db.exec("BEGIN IMMEDIATE", &e)) {
    if (err) *err = e;
    return false;
  }
  setState(db, "sync_in_progress", "1", nullptr);

  for (const auto& ch : changes) {
    if (!applyOneRemote(db, ch, out, &e)) {
      db.exec("ROLLBACK", nullptr);
      setState(db, "sync_in_progress", "0", nullptr);
      if (err) *err = e;
      return false;
    }
  }

  if (!setState(db, "cursor", std::to_string(newCursor), &e)) {
    db.exec("ROLLBACK", nullptr);
    setState(db, "sync_in_progress", "0", nullptr);
    if (err) *err = e;
    return false;
  }

  setState(db, "sync_in_progress", "0", nullptr);
  if (!db.exec("COMMIT", &e)) {
    db.exec("ROLLBACK", nullptr);
    setState(db, "sync_in_progress", "0", nullptr);
    if (err) *err = e;
    return false;
  }
  return true;
}

bool applySnapshot(Db& db, const std::string& table, const std::vector<nlohmann::json>& rows,
                   int* applied, std::string* err) {
  if (applied) *applied = 0;

  std::string e;
  if (!db.exec("BEGIN IMMEDIATE", &e)) {
    if (err) *err = e;
    return false;
  }
  setState(db, "sync_in_progress", "1", nullptr);

  for (const auto& row : rows) {
    if (!applySnapshotRow(db, table, row, &e)) {
      db.exec("ROLLBACK", nullptr);
      setState(db, "sync_in_progress", "0", nullptr);
      if (err) *err = e;
      return false;
    }
    if (applied) *applied += 1;
  }

  setState(db, "sync_in_progress", "0", nullptr);
  if (!db.exec("COMMIT", &e)) {
    db.exec("ROLLBACK", nullptr);
    setState(db, "sync_in_progress", "0", nullptr);
    if (err) *err = e;
    return false;
  }
  return true;
}

bool buildPendingGroups(Db& db, int maxGroups, std::vector<PendingGroup>& out, std::string* err) {
  out.clear();
  Stmt st;
  const std::string sql =
      "SELECT local_id, entity_table, entity_id, op, base_version, data, client_ts, "
      "client_change_id FROM sync WHERE origin=0 AND status=0 ORDER BY local_id ASC";
  if (!st.prepare(db.handle(), sql, err)) return false;

  auto sr = st.step();
  while (sr == Stmt::StepResult::Row) {
    // Keep insertion order; grouping is done with a linear scan.
    const int64_t localId = st.columnInt64(0);
    const std::string table = st.columnText(1);
    const std::string id = st.columnText(2);
    const std::string op = st.columnText(3);
    const int64_t baseVersion = st.columnInt64(4);
    const bool hasData = !st.columnIsNull(5);
    const std::string data = hasData ? st.columnText(5) : "";
    const int64_t clientTs = st.columnInt64(6);
    const std::string ccid = st.columnText(7);

    size_t pos = out.size();
    bool found = false;
    for (size_t i = 0; i < out.size(); ++i) {
      if (out[i].entity_table == table && out[i].entity_id == id) {
        pos = i;
        found = true;
        break;
      }
    }
    if (!found) {
      if (static_cast<int>(out.size()) >= maxGroups) break;  // batch full
      PendingGroup g;
      g.entity_table = table;
      g.entity_id = id;
      g.base_version = baseVersion;
      out.push_back(std::move(g));
      pos = out.size() - 1;
    }
    PendingGroup& g = out[pos];
    if (baseVersion < g.base_version) g.base_version = baseVersion;
    // Latest change wins for op/data/ccid/client_ts.
    g.op = op;
    g.has_data = hasData;
    g.data_json = data;
    g.client_change_id = ccid;
    g.client_ts = clientTs;
    g.local_ids.push_back(localId);

    sr = st.step();
  }
  if (sr == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

bool applyPushOutcome(Db& db, const PendingGroup& g, bool accepted, int64_t newVersion,
                      int64_t serverSeq, const nlohmann::json& serverData,
                      const std::string& reason, std::string* err) {
  if (accepted) {
    // Update the local row version; the caller suppresses the trigger inside its transaction.
    Stmt up;
    const std::string sql =
        "UPDATE " + quoteIdent(g.entity_table) + " SET version=?, updated_at=? WHERE id=?";
    if (!up.prepare(db.handle(), sql, err)) return false;
    up.bindInt(1, newVersion);
    up.bindInt(2, nowMs());
    up.bindText(3, g.entity_id);
    if (up.step() == Stmt::StepResult::Error) {
      if (err) *err = up.lastErr();
      return false;
    }

    Stmt mark;
    if (!mark.prepare(db.handle(), "UPDATE sync SET status=1, server_seq=? WHERE local_id=?", err))
      return false;
    for (int64_t id : g.local_ids) {
      mark.reset();
      mark.bindInt(1, serverSeq);
      mark.bindInt(2, id);
      if (mark.step() == Stmt::StepResult::Error) {
        if (err) *err = mark.lastErr();
        return false;
      }
    }
    // The entity is in sync again, so older conflict records for it are moot.
    return clearSupersededConflicts(db, g.entity_table, g.entity_id, serverSeq, err);
  }

  // Rejected. A tree/ordering rejection never becomes acceptable by retrying, so
  // only version races are retried; retrying keeps the local content by rebasing
  // the row onto the server's version and putting the change back in the queue.
  const std::string snapshot = serverData.is_null() ? std::string() : serverData.dump();
  const bool retryable = reason.empty() || reason == "stale_version";
  if (retryable && maxRetryCount(db, g.entity_table, g.entity_id) < kMaxLocalPushRetries) {
    if (!rebaseEntityVersion(db, g.entity_table, g.entity_id, newVersion, err)) return false;
    return settleLocalChanges(db, g.entity_table, g.entity_id, newVersion, snapshot, true, err);
  }

  // Budget spent: park the edit as a record and leave the row version alone, so
  // the next pull still sees the server's snapshot as newer and applies it.
  return settleLocalChanges(db, g.entity_table, g.entity_id, newVersion, snapshot, false, err);
}

}  // namespace syncdb::detail
