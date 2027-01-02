#include "schema.h"

#include <sstream>

namespace syncdb::detail {

namespace {

std::string snapshotExpr(const std::string& p) {
  std::ostringstream s;
  s << "json_object(";
  bool first = true;
  for (const auto& col : businessColumns()) {
    if (!first) s << ",";
    first = false;
    s << "'" << col << "',";
    if (isJsonColumn(col)) s << "json(" << p << "." << quoteIdent(col) << ")";
    else s << p << "." << quoteIdent(col);
  }
  s << ")";
  return s.str();
}

std::string changedCond(const std::string& n, const std::string& o) {
  std::ostringstream s;
  s << "(";
  bool first = true;
  for (const auto& col : businessColumns()) {
    if (!first) s << " OR ";
    first = false;
    s << n << "." << quoteIdent(col) << " IS NOT " << o << "." << quoteIdent(col);
  }
  s << " OR " << n << ".deleted_at IS NOT " << o << ".deleted_at)";
  return s.str();
}

std::string businessTableDdl(const std::string& t) {
  std::ostringstream s;
  s << "CREATE TABLE IF NOT EXISTS " << t << " (\n"
    << "  id             TEXT PRIMARY KEY,\n"
    << "  version        INTEGER NOT NULL DEFAULT 0,\n"
    << "  device_id      TEXT NOT NULL DEFAULT '',\n"
    << "  created_at     INTEGER NOT NULL DEFAULT (" << kNowMs << "),\n"
    << "  updated_at     INTEGER NOT NULL DEFAULT (" << kNowMs << "),\n"
    << "  deleted_at     INTEGER,\n"
    << "  parent_id      TEXT,\n"
    << "  sort_key       TEXT NOT NULL DEFAULT '',\n"
    << "  depth          INTEGER NOT NULL DEFAULT 0,\n"
    << "  node_type      TEXT NOT NULL DEFAULT 'item',\n"
    << "  title          TEXT,\n"
    << "  description    TEXT,\n"
    << "  content        TEXT,\n"
    << "  status         TEXT,\n"
    << "  priority       INTEGER,\n"
    << "  tags           TEXT NOT NULL DEFAULT '[]',\n"
    << "  pinned         INTEGER NOT NULL DEFAULT 0,\n"
    << "  color          TEXT,\n"
    << "  icon           TEXT,\n"
    << "  schema_version INTEGER NOT NULL DEFAULT 1,\n"
    << "  extra          TEXT NOT NULL DEFAULT '{}',\n"
    << "  json           TEXT NOT NULL DEFAULT '{}'\n"
    << ");\n"
    << "CREATE INDEX IF NOT EXISTS idx_" << t << "_tree ON " << t << "(parent_id, sort_key, id);\n"
    << "CREATE INDEX IF NOT EXISTS idx_" << t << "_updated ON " << t << "(updated_at);\n";
  return s.str();
}

// Records a local change into the single sync table.
std::string insertSyncValues(const std::string& table, const std::string& idExpr,
                             const std::string& opExpr, const std::string& baseExpr,
                             const std::string& dataExpr) {
  std::ostringstream s;
  s << "INSERT INTO sync(entity_table,entity_id,op,base_version,data,client_change_id,"
       "device_id,client_ts,origin,status,created_at)\n"
    << "  VALUES('" << table << "', " << idExpr << ", " << opExpr << ", " << baseExpr << ", "
    << dataExpr << ", lower(hex(randomblob(16))), " << kDeviceIdExpr << ", " << kNowMs
    << ", 0, 0, " << kNowMs << ");";
  return s.str();
}

std::string triggersDdl(const std::string& table) {
  const std::string tq = quoteIdent(table);
  const std::string tp = "__syncdb_" + table + "_";
  const std::string snap = snapshotExpr("NEW");
  std::ostringstream s;

  // AFTER INSERT
  s << "CREATE TRIGGER IF NOT EXISTS " << quoteIdent(tp + "ai") << " AFTER INSERT ON " << tq
    << "\n"
    << "WHEN " << kInProgressExpr << " <> '1'\n"
    << "BEGIN\n  " << insertSyncValues(table, "NEW." + quoteIdent("id"), "'insert'", "0", snap)
    << "\nEND;\n";

  // AFTER UPDATE: soft delete (deleted_at NULL -> not NULL) as delete, otherwise update
  s << "CREATE TRIGGER IF NOT EXISTS " << quoteIdent(tp + "au") << " AFTER UPDATE ON " << tq
    << "\n"
    << "WHEN " << kInProgressExpr << " <> '1' AND " << changedCond("NEW", "OLD") << "\n"
    << "BEGIN\n  "
    << insertSyncValues(
           table, "NEW." + quoteIdent("id"),
           "CASE WHEN NEW.deleted_at IS NOT NULL AND OLD.deleted_at IS NULL THEN 'delete' ELSE "
           "'update' END",
           "OLD.version",
           "CASE WHEN NEW.deleted_at IS NOT NULL AND OLD.deleted_at IS NULL THEN NULL ELSE " + snap +
               " END")
    << "\nEND;\n";

  // AFTER DELETE: defensive support for physical deletes
  s << "CREATE TRIGGER IF NOT EXISTS " << quoteIdent(tp + "ad") << " AFTER DELETE ON " << tq
    << "\n"
    << "WHEN " << kInProgressExpr << " <> '1'\n"
    << "BEGIN\n  "
    << insertSyncValues(table, "OLD." + quoteIdent("id"), "'delete'", "OLD.version", "NULL")
    << "\nEND;\n";

  return s.str();
}

}  // namespace

bool ensureSchema(Db& db, const std::string& deviceId, std::string* err) {
  // idx_sync_pending serves the send queue; idx_sync_settled orders the pruning
  // pass that keeps the outbox from growing forever.
  std::ostringstream ddl;
  ddl << "CREATE TABLE IF NOT EXISTS sync_state (key TEXT PRIMARY KEY, value TEXT);\n"
      << "CREATE TABLE IF NOT EXISTS sync (\n"
         "  local_id         INTEGER PRIMARY KEY AUTOINCREMENT,\n"
         "  entity_table     TEXT    NOT NULL,\n"
         "  entity_id        TEXT    NOT NULL,\n"
         "  op               TEXT    NOT NULL,\n"
         "  base_version     INTEGER NOT NULL,\n"
         "  data             TEXT,\n"
         "  client_change_id TEXT    NOT NULL UNIQUE,\n"
         "  device_id        TEXT    NOT NULL,\n"
         "  client_ts        INTEGER NOT NULL,\n"
         "  origin           INTEGER NOT NULL,\n"
         "  status           INTEGER NOT NULL DEFAULT 0,\n"
         "  server_seq       INTEGER,\n"
         "  conflict_data    TEXT,\n"
         "  retry_count      INTEGER NOT NULL DEFAULT 0,\n"
         "  last_error       TEXT,\n"
         "  created_at       INTEGER NOT NULL\n"
         ");\n"
         "CREATE INDEX IF NOT EXISTS idx_sync_pending ON sync(origin, status, entity_table, "
         "entity_id);\n"
         "CREATE INDEX IF NOT EXISTS idx_sync_settled ON sync(status, created_at);\n";

  for (const auto& t : syncedTables()) {
    ddl << businessTableDdl(t);
    ddl << triggersDdl(t);
  }

  if (!db.exec(ddl.str(), err)) return false;

  if (!setState(db, "device_id", deviceId, err)) return false;
  if (!setState(db, "sync_in_progress", "0", err)) return false;
  // Initialize cursor only when missing so an existing progress is preserved.
  if (!db.exec("INSERT OR IGNORE INTO sync_state(key,value) VALUES('cursor','0')", err))
    return false;
  return true;
}

}  // namespace syncdb::detail
