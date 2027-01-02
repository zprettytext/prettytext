#include "stdafx.h"
#include "CalendarHandlers.h"
#include "TauriEventBridge.h"

#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace calendar {

namespace {

constexpr const char* kTable = "calendars";

std::mutex g_initMutex;
std::mutex g_syncStateMutex;
bool g_hasSynced = false;
syncdb::Client::SyncListenerId g_syncListenerId = 0;
std::string g_lastSyncAt;
std::string g_lastError;
std::string g_lastDirection = "push";

std::string StrField(const json& object, const char* key) {
  auto it = object.find(key);
  if (it == object.end() || !it->is_string()) return std::string();
  return it->get<std::string>();
}

int64_t IntField(const json& object, const char* key) {
  auto it = object.find(key);
  if (it == object.end() || !it->is_number_integer()) return 0;
  return it->get<int64_t>();
}

bool BoolField(const json& object, const char* key, bool fallback = false) {
  auto it = object.find(key);
  if (it == object.end() || !it->is_boolean()) return fallback;
  return it->get<bool>();
}

std::string MsToIso(int64_t ms) {
  if (ms <= 0) return std::string();
  const std::time_t seconds = static_cast<std::time_t>(ms / 1000);
  const int millis = static_cast<int>(ms % 1000);
  std::tm tm = {};
  if (gmtime_s(&tm, &seconds) != 0) return std::string();
  char buffer[48] = {};
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                tm.tm_sec, millis);
  return std::string(buffer);
}

std::string NowIso() {
  const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
  return MsToIso(ms);
}

// Auto sync runs on a background thread, so the page is told through a native
// event instead of polling. The payload carries the round's stats, letting the
// page decide whether a reload is worth it.
constexpr const char* kSyncRoundEvent = "syncRound";

void OnSyncRound(const syncdb::SyncStats& stats) {
  json payload = json::object();
  payload["ok"] = stats.ok;
  payload["error"] = stats.error;
  payload["pulled"] = stats.pulled;
  payload["pushed"] = stats.pushed;
  payload["conflicts"] = stats.conflicts;
  payload["pruned"] = stats.pruned;
  // A round that adopted the server's snapshot moved data without any change-log
  // entry, so the page has to reload anyway.
  payload["reloaded"] = stats.bootstrapped;
  TauriEventBridge::Emit(kSyncRoundEvent, payload);
}

// Opens the shared store on first use. RemoteSyncDb::Init is not reentrant, so
// the whole check-and-open runs under one lock.
bool EnsureReady(std::string* error) {
  std::lock_guard<std::mutex> lock(g_initMutex);
  auto& store = PrettyUtil::RemoteSyncDb::Singleton();
  if (!store.IsReady() && !store.Init(error)) return false;
  // No-op when no server is configured, and idempotent otherwise.
  store.EnsureBackgroundSync();
  return true;
}

json RowToEvent(const json& row) {
  json extra = json::object();
  auto extraIt = row.find("extra");
  if (extraIt != row.end() && extraIt->is_object()) extra = *extraIt;

  const std::string rrule = StrField(extra, "rrule");
  const std::string start = StrField(extra, "start");

  json event = json::object();
  event["id"] = StrField(row, "id");
  event["kind"] = StrField(row, "node_type");
  if (event["kind"].get<std::string>().empty()) event["kind"] = "timed";
  event["title"] = StrField(row, "title");
  event["description_html"] = StrField(row, "content");
  event["start"] = start;
  event["end"] = StrField(extra, "end");
  event["rrule"] = rrule;

  auto exdatesIt = extra.find("exdates");
  event["exdates"] =
      (exdatesIt != extra.end() && exdatesIt->is_array()) ? *exdatesIt : json::array();

  // Per-occurrence completion for recurring events: the occurrence start times
  // that have been checked off. Non-recurring events use `status` instead.
  auto doneDatesIt = extra.find("doneDates");
  event["doneDates"] =
      (doneDatesIt != extra.end() && doneDatesIt->is_array()) ? *doneDatesIt : json::array();

  event["occurrenceStart"] = start;
  event["recurring"] = !rrule.empty();
  // Completion lives in the sync table's `status` column.
  event["done"] = StrField(row, "status") == "done";
  event["created_at"] = MsToIso(IntField(row, "created_at"));
  event["updated_at"] = MsToIso(IntField(row, "updated_at"));

  auto attachmentsIt = extra.find("attachments");
  event["attachments"] = (attachmentsIt != extra.end() && attachmentsIt->is_array())
                             ? *attachmentsIt
                             : json::array();
  return event;
}

// Maps the page's flat payload onto the sync table's fixed columns. Everything
// that has no dedicated column (times, recurrence, attachment metadata) rides in
// `extra`, which syncs verbatim.
json BuildFields(const json& payload) {
  json exdates = json::array();
  auto exdatesIt = payload.find("exdates");
  if (exdatesIt != payload.end() && exdatesIt->is_array()) exdates = *exdatesIt;

  json attachments = json::array();
  auto attachmentsIt = payload.find("attachments");
  if (attachmentsIt != payload.end() && attachmentsIt->is_array()) {
    attachments = *attachmentsIt;
  }

  json extra = json::object();
  extra["start"] = StrField(payload, "start");
  extra["end"] = StrField(payload, "end");
  extra["rrule"] = StrField(payload, "rrule");
  extra["exdates"] = exdates;
  extra["attachments"] = attachments;

  json doneDates = json::array();
  auto doneDatesIt = payload.find("doneDates");
  if (doneDatesIt != payload.end() && doneDatesIt->is_array()) doneDates = *doneDatesIt;
  extra["doneDates"] = doneDates;

  json fields = json::object();
  fields["title"] = StrField(payload, "title");
  fields["content"] = StrField(payload, "description_html");
  fields["node_type"] = StrField(payload, "kind");
  fields["status"] = BoolField(payload, "done") ? "done" : "";
  fields["extra"] = extra;
  // syncdb binds NULL for absent columns and the insert lists every business
  // column, so the NOT NULL/default columns have to be named explicitly.
  fields["pinned"] = 0;
  fields["schema_version"] = 1;
  return fields;
}

syncdb::Client& Store(std::string* error) {
  if (!EnsureReady(error)) {
    throw std::runtime_error(error && !error->empty() ? *error : "calendar store unavailable");
  }
  return PrettyUtil::RemoteSyncDb::Singleton().Client();
}

json LoadEvent(syncdb::Client& client, const std::string& id, std::string* error) {
  const json row = client.getRow(kTable, id, error);
  if (error && !error->empty()) throw std::runtime_error(*error);
  if (row.is_null()) throw std::runtime_error("event not found");
  return RowToEvent(row);
}

}  // namespace

void RegisterCalendarHandlers(TauriBridge& bridge) {
  // Registered before the store is opened, so even the first background round is
  // reported to the page. Re-registering drops the previous handle so a page
  // created twice does not stack duplicate callbacks.
  auto& client = PrettyUtil::RemoteSyncDb::Singleton().Client();
  if (g_syncListenerId != 0) client.RemoveSyncListener(g_syncListenerId);
  g_syncListenerId = client.AddSyncListener(OnSyncRound);

  bridge.RegisterHandler("calendar_list_events", [](const json&) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::vector<json> rows = client.listChildren(kTable, "", &error);
    if (!error.empty()) throw std::runtime_error(error);
    json out = json::array();
    for (const auto& row : rows) out.push_back(RowToEvent(row));
    return out;
  });

  bridge.RegisterHandler("calendar_get_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = StrField(payload, "id");
    if (id.empty()) throw std::runtime_error("missing id");
    return LoadEvent(client, id, &error);
  });

  bridge.RegisterHandler("calendar_create_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = client.insertNode(kTable, BuildFields(payload), "", "", &error);
    if (id.empty()) throw std::runtime_error(error.empty() ? "create failed" : error);
    return LoadEvent(client, id, &error);
  });

  bridge.RegisterHandler("calendar_update_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = StrField(payload, "id");
    if (id.empty()) throw std::runtime_error("missing id");
    if (!client.updateRow(kTable, id, BuildFields(payload), &error)) {
      throw std::runtime_error(error.empty() ? "update failed" : error);
    }
    return LoadEvent(client, id, &error);
  });

  bridge.RegisterHandler("calendar_delete_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = StrField(payload, "id");
    if (id.empty()) throw std::runtime_error("missing id");
    if (!client.softDelete(kTable, id, &error)) {
      throw std::runtime_error(error.empty() ? "delete failed" : error);
    }
    return true;
  });

  // Trash: soft-deleted rows, plus restore / permanent delete.
  bridge.RegisterHandler("calendar_list_deleted", [](const json&) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::vector<json> rows = client.listDeleted(kTable, &error);
    if (!error.empty()) throw std::runtime_error(error);
    json out = json::array();
    for (const auto& row : rows) out.push_back(RowToEvent(row));
    return out;
  });

  bridge.RegisterHandler("calendar_restore_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = StrField(payload, "id");
    if (id.empty()) throw std::runtime_error("missing id");
    if (!client.restore(kTable, id, &error)) {
      throw std::runtime_error(error.empty() ? "restore failed" : error);
    }
    return true;
  });

  bridge.RegisterHandler("calendar_purge_event", [](const json& payload) -> json {
    std::string error;
    syncdb::Client& client = Store(&error);
    const std::string id = StrField(payload, "id");
    if (id.empty()) throw std::runtime_error("missing id");
    if (!client.purge(kTable, id, &error)) {
      throw std::runtime_error(error.empty() ? "purge failed" : error);
    }
    return true;
  });

  bridge.RegisterHandler("calendar_sync_status", [](const json&) -> json {
    std::string error;
    EnsureReady(&error);  // Best effort: status is still meaningful when unopened.
    auto& store = PrettyUtil::RemoteSyncDb::Singleton();

    std::lock_guard<std::mutex> lock(g_syncStateMutex);
    json status = json::object();
    status["configured"] = store.HasServerConfig();
    status["lastPushAt"] = g_hasSynced ? json(g_lastSyncAt) : json(nullptr);
    status["lastPullAt"] = g_hasSynced ? json(g_lastSyncAt) : json(nullptr);
    status["lastError"] = g_lastError.empty() ? json(nullptr) : json(g_lastError);
    status["lastSyncDirection"] = g_hasSynced ? json(g_lastDirection) : json(nullptr);
    return status;
  });

  // Blocking HTTP against the sync server: pull then push in one round.
  bridge.RegisterAsyncHandler("calendar_sync_now", [](const JsCallInfo& callInfo) {
    // Serial lane: the sync database/client behind RemoteSyncDb is a singleton and two sync
    // rounds must never overlap.
    TaskManager::Singleton().PostSerialWorkerTask([callInfo]() {
      json result = json::object();
      std::string error;
      if (!EnsureReady(&error)) {
        result["ok"] = false;
        result["error"] = error.empty() ? "calendar store unavailable" : error;
        result["pulled"] = 0;
        result["pushed"] = 0;
        result["conflicts"] = 0;
      } else {
        const syncdb::SyncStats stats = PrettyUtil::RemoteSyncDb::Singleton().Client().sync();
        result["ok"] = stats.ok;
        result["error"] = stats.error;
        result["pulled"] = stats.pulled;
        result["pushed"] = stats.pushed;
        result["conflicts"] = stats.conflicts;
        // Nothing came through the change log, but the store adopted the server's
        // snapshot: the page still has to reload.
        result["reloaded"] = stats.bootstrapped;

        std::lock_guard<std::mutex> lock(g_syncStateMutex);
        g_hasSynced = true;
        g_lastSyncAt = NowIso();
        g_lastError = stats.ok ? std::string() : stats.error;
        g_lastDirection = "push";
      }

      TaskManager::Singleton().PostUITask([callInfo, result]() {
        JsCallParser::InvokeTauriCallback(callInfo, result);
      });
    });
  });
}

}  // namespace calendar
