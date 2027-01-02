#pragma once

#include <sqlite3.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace syncdb::detail {

// ---- synced tables and columns ---------------------------------------------

// Business tables participating in sync; each table owns one tree.
inline const std::vector<std::string>& syncedTables() {
  static const std::vector<std::string> t = {"calendars", "apps"};
  return t;
}
inline bool isSyncedTable(const std::string& t) {
  for (const auto& s : syncedTables())
    if (s == t) return true;
  return false;
}

// Business columns, aligned with the server protocol. tags/extra/json are JSON text.
inline const std::vector<std::string>& businessColumns() {
  static const std::vector<std::string> c = {
      "parent_id", "sort_key",   "node_type", "title",    "description",
      "content",   "status",     "priority",  "tags",     "pinned",
      "color",     "icon",       "schema_version", "extra", "json"};
  return c;
}
inline bool isJsonColumn(const std::string& c) {
  return c == "tags" || c == "extra" || c == "json";
}

enum SyncStatus { kPending = 0, kAcked = 1, kConflict = 2, kApplied = 3 };
enum SyncOrigin { kLocal = 0, kRemote = 1 };

// A local edit that lost a race against a newer server version is rebased onto
// that version and pushed again. After this many losses it is parked as a
// conflict record instead, so two devices editing one row cannot fight forever.
inline constexpr int64_t kMaxLocalPushRetries = 3;

// ---- RAII sqlite3 wrapper ---------------------------------------------------

class Db {
public:
  Db() = default;
  ~Db() { close(); }
  Db(const Db&) = delete;
  Db& operator=(const Db&) = delete;

  bool open(const std::string& path, std::string* err = nullptr) {
    close();
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
      if (err) *err = db_ ? sqlite3_errmsg(db_) : "sqlite3_open failed";
      if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
      }
      return false;
    }
    return true;
  }
  void close() {
    if (db_) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
  }
  sqlite3* handle() const { return db_; }

  bool exec(const std::string& sql, std::string* err = nullptr) {
    char* emsg = nullptr;
    if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &emsg) != SQLITE_OK) {
      if (err) *err = emsg ? emsg : "exec failed";
      sqlite3_free(emsg);
      return false;
    }
    return true;
  }

private:
  sqlite3* db_ = nullptr;
};

class Stmt {
public:
  Stmt() = default;
  ~Stmt() { finalize(); }
  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;

  bool prepare(sqlite3* db, const std::string& sql, std::string* err = nullptr) {
    finalize();
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt_, nullptr) != SQLITE_OK) {
      if (err) *err = sqlite3_errmsg(db);
      return false;
    }
    return true;
  }
  void finalize() {
    if (stmt_) {
      sqlite3_finalize(stmt_);
      stmt_ = nullptr;
    }
  }

  bool bindInt(int i, sqlite3_int64 v) { return sqlite3_bind_int64(stmt_, i, v) == SQLITE_OK; }
  bool bindDouble(int i, double v) { return sqlite3_bind_double(stmt_, i, v) == SQLITE_OK; }
  bool bindText(int i, const std::string& v) {
    return sqlite3_bind_text(stmt_, i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT) ==
           SQLITE_OK;
  }
  bool bindNull(int i) { return sqlite3_bind_null(stmt_, i) == SQLITE_OK; }

  enum class StepResult { Row, Done, Error };

  StepResult step() {
    int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) return StepResult::Row;
    if (rc == SQLITE_DONE) return StepResult::Done;
    lastErr_ = sqlite3_errmsg(sqlite3_db_handle(stmt_));
    return StepResult::Error;
  }
  const std::string& lastErr() const { return lastErr_; }

  sqlite3_int64 columnInt64(int i) const { return sqlite3_column_int64(stmt_, i); }
  double columnDouble(int i) const { return sqlite3_column_double(stmt_, i); }
  int columnType(int i) const { return sqlite3_column_type(stmt_, i); }
  std::string columnText(int i) const {
    const unsigned char* t = sqlite3_column_text(stmt_, i);
    if (!t) return "";
    return std::string(reinterpret_cast<const char*>(t), sqlite3_column_bytes(stmt_, i));
  }
  bool columnIsNull(int i) const { return sqlite3_column_type(stmt_, i) == SQLITE_NULL; }
  int columnCount() const { return sqlite3_column_count(stmt_); }
  std::string columnName(int i) const {
    const char* n = sqlite3_column_name(stmt_, i);
    return n ? n : "";
  }
  void reset() {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
  }

private:
  sqlite3_stmt* stmt_ = nullptr;
  std::string lastErr_;
};

// ---- helpers ----------------------------------------------------------------

inline std::string quoteIdent(const std::string& s) {
  std::string r = "\"";
  for (char c : s) {
    if (c == '"') r += "\"\"";
    else r += c;
  }
  r += "\"";
  return r;
}

inline int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// UUIDv7: 48-bit unix ms + random, time-ordered.
inline std::string uuidV7() {
  uint64_t ms = static_cast<uint64_t>(nowMs());
  std::random_device rd;
  uint8_t b[16];
  for (int i = 0; i < 16; ++i) b[i] = static_cast<uint8_t>(rd() & 0xff);
  b[0] = static_cast<uint8_t>((ms >> 40) & 0xff);
  b[1] = static_cast<uint8_t>((ms >> 32) & 0xff);
  b[2] = static_cast<uint8_t>((ms >> 24) & 0xff);
  b[3] = static_cast<uint8_t>((ms >> 16) & 0xff);
  b[4] = static_cast<uint8_t>((ms >> 8) & 0xff);
  b[5] = static_cast<uint8_t>(ms & 0xff);
  b[6] = static_cast<uint8_t>((b[6] & 0x0f) | 0x70);  // version 7
  b[8] = static_cast<uint8_t>((b[8] & 0x3f) | 0x80);  // variant
  char out[37];
  std::snprintf(out, sizeof(out),
                "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0],
                b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12],
                b[13], b[14], b[15]);
  return std::string(out);
}

// ---- sync_state access ------------------------------------------------------

inline bool getState(Db& db, const std::string& key, std::string& out) {
  Stmt st;
  std::string err;
  if (!st.prepare(db.handle(), "SELECT value FROM sync_state WHERE key=?", &err)) return false;
  st.bindText(1, key);
  if (st.step() == Stmt::StepResult::Row) {
    out = st.columnText(0);
    return true;
  }
  return false;
}

inline bool setState(Db& db, const std::string& key, const std::string& value,
                     std::string* err = nullptr) {
  Stmt st;
  if (!st.prepare(db.handle(), "INSERT OR REPLACE INTO sync_state(key,value) VALUES(?,?)", err))
    return false;
  st.bindText(1, key);
  st.bindText(2, value);
  if (st.step() == Stmt::StepResult::Error) {
    if (err) *err = st.lastErr();
    return false;
  }
  return true;
}

inline int64_t getStateInt(Db& db, const std::string& key) {
  std::string v;
  if (!getState(db, key, v) || v.empty()) return 0;
  try {
    return std::stoll(v);
  } catch (...) {
    return 0;
  }
}

// Expressions used inside triggers.
// NOTE: unixepoch() requires SQLite >= 3.38, and its 'subsec' modifier >= 3.42;
// the bundled sqlite3.dll is 3.47.
inline constexpr const char* kNowMs = "CAST(unixepoch('subsec')*1000 AS INTEGER)";
inline constexpr const char* kDeviceIdExpr =
    "(SELECT value FROM sync_state WHERE key='device_id')";
inline constexpr const char* kInProgressExpr =
    "(SELECT value FROM sync_state WHERE key='sync_in_progress')";

}  // namespace syncdb::detail
