#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

#include "PrettyUtils/PrettyUtilsDefine.h"
#include "PrettyUtils/base/io/syncdb/syncdb.h"

namespace PrettyUtil {

  // Persisted account/session. Tokens are held here so the sync client can be
  // re-opened without touching the settings UI.
  struct SyncSession {
    std::string accountId;
    std::string email;
    std::string displayName;
    std::string accessToken;
    std::string refreshToken;
    /** Access-token expiry, milliseconds since the Unix epoch. */
    int64_t expiresAt = 0;
  };

  // Process-wide access to the local sync database and the signed-in session.
  // The database file is per account, so two accounts on one machine never share
  // a cursor, outbox, or local rows.
  class PRETTYTEXT_CLASS RemoteSyncDb
  {
  public:
    static RemoteSyncDb& Singleton();
    ~RemoteSyncDb();

    // Opens the local database for the persisted session (or the local-only
    // store when nobody is signed in). Idempotent.
    bool Init(std::string* error = nullptr);

    // Persists a signed-in session and re-opens the store for that account.
    // The first successful call wins for Init; SetSession always switches.
    bool SetSession(const std::string& serverOrigin, const SyncSession& session,
                    std::string* error = nullptr);

    // Signs out: stops sync, drops the persisted session, and re-opens the
    // local-only store. The account's database file is left on disk.
    void ClearSession();

    // Exchanges the refresh token for a new access token. Blocking; worker
    // threads only. Returns false and sets `error` on failure.
    bool RefreshAccessToken(std::string* error = nullptr);

    bool IsReady() const { return _ready; }
    bool HasServerConfig() const { return _hasServerConfig; }
    bool HasSession() const;

    SyncSession Session() const;
    std::string ServerUrl() const;

    // Applies a server url learned from the update service, preserving the
    // current session. Persists only; the new endpoint is adopted on the next
    // open so the UI thread never waits on a sync round.
    bool UpdateServerUrl(const std::string& serverUrl, std::string* error = nullptr);

    // Schedules the periodic background sync task when signed in.
    void EnsureBackgroundSync();

    const std::string& DbPath() const { return _dbPath; }
    syncdb::Client& Client() { return _client; }

  private:
    RemoteSyncDb() = default;
    RemoteSyncDb(const RemoteSyncDb&) = delete;
    RemoteSyncDb& operator=(const RemoteSyncDb&) = delete;

    bool OpenLocked(std::string* error);
    void StartBackgroundSync();
    // Stops the periodic sync scheduler. `waitForRound` must be false when the
    // caller is the running sync task itself (the 401 refresh path).
    void StopBackgroundSync(bool waitForRound);
    void ScheduleSyncTimer(uint64_t epoch, int delayMs);
    void OnSyncTimer(uint64_t epoch);
    void RunBackgroundSyncRound(uint64_t epoch);
    // Drops the session after the server rejected the refresh token, so the
    // UI stops reporting a signed-in account and asks for a fresh login.
    void ExpireSession();

    syncdb::Client _client;
    std::string    _dbPath;
    std::string    _serverUrl;
    SyncSession    _session;
    bool           _ready = false;
    bool           _hasServerConfig = false;

    std::mutex          _initMutex;
    mutable std::mutex  _sessionMutex;

    // Periodic sync is driven by a delayed UI task that posts a backend worker
    // task per round, so no dedicated sync/refresh threads are kept alive.
    int                     _syncPollIntervalMs = 5000;
    std::mutex              _syncTaskMutex;
    std::condition_variable _syncTaskCv;
    bool                    _syncActive = false;
    bool                    _syncRoundRunning = false;
    uint64_t                _syncEpoch = 0;
    int64_t                 _syncTimerId = 0;  // UI thread only
    // Serializes token refreshes triggered by concurrent 401 responses so a
    // rotated refresh token is never used twice.
    std::mutex              _refreshCallMutex;
  };

}  // namespace PrettyUtil
