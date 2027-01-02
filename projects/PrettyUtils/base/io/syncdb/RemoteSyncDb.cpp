#include "stdafx.h"
#include "RemoteSyncDb.h"

#include <cstdlib>
#include <exception>

#include "PrettyUtils/base/auth/AuthApi.h"
#include "PrettyUtils/base/auth/AuthSession.h"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/io/PrettyUtilsDb.h"

namespace PrettyUtil {

  namespace {

    const char* kServerUrlKey = "sync.server_url";
    const char* kAccountIdKey = "sync.account_id";
    const char* kEmailKey     = "sync.account_email";
    const char* kNameKey      = "sync.account_name";
    const char* kAccessKey    = "sync.access_token";
    const char* kRefreshKey   = "sync.refresh_token";
    const char* kExpiresKey   = "sync.access_expires_at";

    const char* kDefaultServerUrl = "https://prettytext.cc/api/v1";

    // The settings page stores values through the JSON property bridge, which
    // serializes them (a string arrives quoted); native writes store them raw.
    std::string ReadStoredString(const char* key) {
      std::string value;
      if (!PrettyUtilsDb::Singleton().GetProperty(key, value)) return std::string();
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        nlohmann::json parsed = nlohmann::json::parse(value, nullptr, false);
        if (parsed.is_string()) return parsed.get<std::string>();
      }
      return value;
    }

    std::string SanitizeAccountId(const std::string& id) {
      std::string out;
      out.reserve(id.size());
      for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_';
        out.push_back(ok ? c : '_');
      }
      return out.empty() ? "local" : out;
    }

    void LoadPersisted(std::string& serverUrl, SyncSession& session) {
      serverUrl = ReadStoredString(kServerUrlKey);
      if (serverUrl.empty()) serverUrl = kDefaultServerUrl;

      session.accountId  = ReadStoredString(kAccountIdKey);
      session.email      = ReadStoredString(kEmailKey);
      session.displayName = ReadStoredString(kNameKey);
      session.accessToken  = ReadStoredString(kAccessKey);
      session.refreshToken = ReadStoredString(kRefreshKey);

      const std::string expires = ReadStoredString(kExpiresKey);
      session.expiresAt = expires.empty() ? 0 : std::strtoll(expires.c_str(), nullptr, 10);
    }

    void PersistSession(const std::string& serverUrl, const SyncSession& session) {
      auto& db = PrettyUtilsDb::Singleton();
      db.SetProperty(kServerUrlKey, serverUrl);
      db.SetProperty(kAccountIdKey, session.accountId);
      db.SetProperty(kEmailKey, session.email);
      db.SetProperty(kNameKey, session.displayName);
      db.SetProperty(kAccessKey, session.accessToken);
      db.SetProperty(kRefreshKey, session.refreshToken);
      db.SetProperty(kExpiresKey, std::to_string(session.expiresAt));
    }

    void ClearPersistedSession() {
      auto& db = PrettyUtilsDb::Singleton();
      db.SetProperty(kAccountIdKey, std::string());
      db.SetProperty(kEmailKey, std::string());
      db.SetProperty(kNameKey, std::string());
      db.SetProperty(kAccessKey, std::string());
      db.SetProperty(kRefreshKey, std::string());
      db.SetProperty(kExpiresKey, std::string());
    }

  }  // namespace

  RemoteSyncDb& RemoteSyncDb::Singleton() {
    static RemoteSyncDb sInstance;
    return sInstance;
  }

  RemoteSyncDb::~RemoteSyncDb() {
    // This runs as a dynamic atexit destructor during DLL_PROCESS_DETACH, under
    // the loader lock, after ExitProcess has already terminated the worker
    // threads: waiting for an in-flight round here would hang forever.
    StopBackgroundSync(false);
  }

  bool RemoteSyncDb::Init(std::string* error) {
    std::lock_guard<std::mutex> lock(_initMutex);
    if (_ready) return true;

    std::string serverUrl;
    SyncSession session;
    LoadPersisted(serverUrl, session);
    {
      std::lock_guard<std::mutex> sessionLock(_sessionMutex);
      _serverUrl = serverUrl;
      _session = session;
      _hasServerConfig = !_serverUrl.empty() && !_session.accessToken.empty();
    }
    return OpenLocked(error);
  }

  bool RemoteSyncDb::OpenLocked(std::string* error) {
    const SyncSession session = Session();
    const std::string account = SanitizeAccountId(session.accountId);

    auto dbDir = GetAppDataFolderSubPath(L"db", true);
    if (dbDir.empty()) {
      if (error) *error = "app data db folder unavailable";
      return false;
    }
    _dbPath = ZW_W2UTF(dbDir) + "\\remote_sync_" + account + ".db";

    syncdb::Config cfg;
    cfg.db_path          = _dbPath;
    cfg.server_url       = ServerUrl();
    cfg.auth_token       = session.accessToken;
    cfg.poll_interval_ms = _syncPollIntervalMs;
    cfg.auth_refresh = [this](std::string& token) {
      if (!RefreshAccessToken()) return false;
      token = Session().accessToken;
      return true;
    };

    _ready = _client.init(cfg, error);
    return _ready;
  }

  bool RemoteSyncDb::SetSession(const std::string& serverOrigin, const SyncSession& session,
                                std::string* error) {
    // Stop the scheduler and wait for an in-flight round before re-opening the
    // store; do not hold the init lock while waiting: the round may call back
    // into RefreshAccessToken.
    StopBackgroundSync(true);

    std::lock_guard<std::mutex> lock(_initMutex);
    bool configured = false;
    {
      std::lock_guard<std::mutex> sessionLock(_sessionMutex);
      _serverUrl = prettytext_auth::SyncUrlFromAuthBase(
          prettytext_auth::AuthBaseFromSyncUrl(serverOrigin));
      _session = session;
      _hasServerConfig = !_serverUrl.empty() && !_session.accessToken.empty();
      configured = _hasServerConfig;
      PersistSession(_serverUrl, _session);
    }

    if (!OpenLocked(error)) {
      std::lock_guard<std::mutex> sessionLock(_sessionMutex);
      _session = SyncSession{};
      _hasServerConfig = false;
      configured = false;
      ClearPersistedSession();
      return false;
    }

    if (configured && _ready) {
      StartBackgroundSync();
    }
    return true;
  }

  void RemoteSyncDb::ClearSession() {
    StopBackgroundSync(true);

    std::lock_guard<std::mutex> lock(_initMutex);
    {
      std::lock_guard<std::mutex> sessionLock(_sessionMutex);
      _session = SyncSession{};
      _serverUrl = kDefaultServerUrl;
      _hasServerConfig = false;
      ClearPersistedSession();
    }
    OpenLocked(nullptr);
  }

  bool RemoteSyncDb::HasSession() const {
    std::lock_guard<std::mutex> lock(_sessionMutex);
    return !_session.accountId.empty() && !_session.accessToken.empty();
  }

  SyncSession RemoteSyncDb::Session() const {
    std::lock_guard<std::mutex> lock(_sessionMutex);
    return _session;
  }

  std::string RemoteSyncDb::ServerUrl() const {
    std::lock_guard<std::mutex> lock(_sessionMutex);
    return _serverUrl;
  }

  bool RemoteSyncDb::UpdateServerUrl(const std::string& serverUrl, std::string* error) {
    if (serverUrl.empty()) {
      if (error) *error = "empty server url";
      return false;
    }
    // Persist only: this runs on the UI thread while the sync thread may be
    // mid-request, and joining it would freeze the window until it returns.
    std::lock_guard<std::mutex> lock(_sessionMutex);
    _serverUrl = serverUrl;
    PersistSession(_serverUrl, _session);
    return true;
  }

  bool RemoteSyncDb::RefreshAccessToken(std::string* error) {
    std::lock_guard<std::mutex> refreshLock(_refreshCallMutex);
    SyncSession session;
    std::string serverUrl;
    {
      std::lock_guard<std::mutex> lock(_sessionMutex);
      session = _session;
      serverUrl = _serverUrl;
    }

    if (session.refreshToken.empty()) {
      if (error) *error = "no refresh token";
      return false;
    }

    const std::string authBase = prettytext_auth::AuthBaseFromSyncUrl(serverUrl);
    const prettytext_auth::Result result =
        prettytext_auth::Refresh(authBase, session.refreshToken);
    if (!result.ok) {
      if (error) *error = result.error;
      if (result.status == 401 || result.error == "unauthorized" ||
          result.error == "invalid_token") {
        ExpireSession();
      }
      return false;
    }

    const std::string access = prettytext_auth::JsonString(result.body, "access_token");
    const std::string refresh = prettytext_auth::JsonString(result.body, "refresh_token");
    if (access.empty() || refresh.empty()) {
      if (error) *error = "refresh response is incomplete";
      return false;
    }

    const int64_t expiresAt =
        prettytext_auth::ParseIso8601Ms(prettytext_auth::JsonString(result.body, "expires_at"));
    {
      std::lock_guard<std::mutex> lock(_sessionMutex);
      _session.accessToken = access;
      _session.refreshToken = refresh;
      _session.expiresAt = expiresAt;
      PersistSession(_serverUrl, _session);
    }

    _client.SetAuthToken(access);
    return true;
  }

  void RemoteSyncDb::ExpireSession() {
    {
      std::lock_guard<std::mutex> lock(_sessionMutex);
      if (_session.refreshToken.empty() && _session.accessToken.empty()) return;
      _session = SyncSession{};
      _hasServerConfig = false;
      ClearPersistedSession();
    }
    _client.SetAuthToken(std::string());
    // Running inside the sync task's 401 refresh path: do not wait on ourselves.
    StopBackgroundSync(false);
    prettytext_auth::PublishAuthChanged(false, std::string(), std::string());
  }

  void RemoteSyncDb::StartBackgroundSync() {
    bool configured = false;
    {
      std::lock_guard<std::mutex> lock(_sessionMutex);
      configured = _hasServerConfig;
    }
    if (!_ready || !configured) return;

    uint64_t epoch = 0;
    {
      std::lock_guard<std::mutex> lock(_syncTaskMutex);
      if (_syncActive) return;
      _syncActive = true;
      epoch = ++_syncEpoch;
    }
    ScheduleSyncTimer(epoch, _syncPollIntervalMs);
  }

  void RemoteSyncDb::StopBackgroundSync(bool waitForRound) {
    {
      std::unique_lock<std::mutex> lock(_syncTaskMutex);
      _syncActive = false;
      ++_syncEpoch;
      if (waitForRound) {
        _syncTaskCv.wait(lock, [this]() { return !_syncRoundRunning; });
      }
    }
    // Cancelling the timer must happen on the UI thread, like every other
    // TaskSyncWindow timer operation.
    TaskManager::Singleton().PostUITask([this]() {
      {
        std::lock_guard<std::mutex> lock(_syncTaskMutex);
        // A newer session may already have scheduled its own timer.
        if (_syncActive) return;
      }
      if (_syncTimerId != 0) {
        TaskManager::Singleton().CancelDelayTask(_syncTimerId);
        _syncTimerId = 0;
      }
    });
  }

  void RemoteSyncDb::ScheduleSyncTimer(uint64_t epoch, int delayMs) {
    TaskManager::Singleton().PostUITask([this, epoch, delayMs]() {
      {
        std::lock_guard<std::mutex> lock(_syncTaskMutex);
        if (!_syncActive || _syncEpoch != epoch) return;
      }
      _syncTimerId = TaskManager::Singleton().UpdateOrCreateDelayUITask(
          _syncTimerId, delayMs, [this, epoch]() {
            _syncTimerId = 0;
            OnSyncTimer(epoch);
          });
    });
  }

  void RemoteSyncDb::OnSyncTimer(uint64_t epoch) {
    {
      std::lock_guard<std::mutex> lock(_syncTaskMutex);
      if (!_syncActive || _syncEpoch != epoch || _syncRoundRunning) return;
    }
    TaskManager::Singleton().PostWorkerTask([this, epoch]() { RunBackgroundSyncRound(epoch); });
  }

  void RemoteSyncDb::RunBackgroundSyncRound(uint64_t epoch) {
    {
      std::lock_guard<std::mutex> lock(_syncTaskMutex);
      // The task may already be stale if the session was changed while it was
      // queued; in that case it must not touch the reopened client.
      if (!_syncActive || _syncEpoch != epoch || _syncRoundRunning) return;
      _syncRoundRunning = true;
    }

    try {
      _client.sync();
    } catch (const std::exception& e) {
      LOG(WARNING) << "[sync] background round threw: " << e.what();
    } catch (...) {
      LOG(WARNING) << "[sync] background round threw an unknown exception";
    }

    bool reschedule = false;
    int delayMs = 0;
    {
      std::lock_guard<std::mutex> lock(_syncTaskMutex);
      _syncRoundRunning = false;
      reschedule = _syncActive && _syncEpoch == epoch;
      delayMs = _syncPollIntervalMs;
    }
    _syncTaskCv.notify_all();
    if (reschedule) {
      ScheduleSyncTimer(epoch, delayMs);
    }
  }

  void RemoteSyncDb::EnsureBackgroundSync() {
    StartBackgroundSync();
  }

}  // namespace PrettyUtil
