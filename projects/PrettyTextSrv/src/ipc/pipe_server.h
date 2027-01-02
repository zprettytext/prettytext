#pragma once
// ---------------------------------------------------------------------------
// ipc/pipe_server.h - named-pipe server exposing the file index.
//
// Security: the pipe is created with a DACL limited to the current user (and
// LocalSystem) plus a Medium mandatory label so that the non-elevated GUI can
// connect to this elevated process. There is no HELLO handshake: the server
// verifies the OS image path of every connecting process (GetNamedPipeClientProcessId)
// instead, so a client cannot spoof its identity.
//
// The GUI opens two connections of the same pipe: a message connection (status
// broadcasts only) and a data connection (USN stream). The server does not need to
// tell them apart: status broadcasts go to every connection, USN batches only to
// subscribed ones. setAllowAnyClient() is the debug switch that turns the
// image-path check and the single-client-process limit off.
// ---------------------------------------------------------------------------
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "ipc/protocol.h"

namespace cleanup { struct CategoryDef; }

namespace pti {
namespace ipc {

class PipeServer {
public:
    // What the service reports about its index. Supplied by the owner so this class
    // stays independent of the storage layer (EVCM1 mapping or anything later).
    struct VolumeState {
        u32 serial        = 0;      // volume serial: the key used in MSG_USN_BATCH / SUBSCRIBE
        u64 updateVersion = 0;      // that volume's published version
    };
    struct State {
        u64 records    = 0;
        u32 volumes    = 0;
        u64 generation = 0;
        std::vector<VolumeState> vol;   // one entry per indexed volume
    };
    using StateFn = std::function<State()>;

    PipeServer() = default;
    ~PipeServer() { stop(); }
    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    void setStateProvider(StateFn fn) { state_ = std::move(fn); }

    // Called on a client thread when an accepted client sends MSG_SHUTDOWN. The owner
    // turns it into its own shutdown path; without a handler the request is logged and
    // ignored.
    void setShutdownRequestHandler(std::function<void()> fn) { onShutdown_ = std::move(fn); }

    // `pipeName` is the short name (without the \\.\pipe\ prefix). No handshake:
    // the OS image path check (setExpectedClientPath) is the only gate.
    bool start(const std::wstring& pipeName, std::string& err);
    void stop();

    void setReady(bool r) { ready_.store(r); }
    bool ready() const { return ready_.load(); }

    // Send a frame to every connected client (used for INDEX_READY etc).
    void broadcast(u16 type, u32 reqId, const std::vector<u8>& payload);
    // MSG_INDEX_STATE_ACK payload for the current state. The owner broadcasts it whenever the
    // service state changes; it is also what a fresh connection is sent on accept.
    std::vector<u8> statePayload() const;

    // True while at least one client is connected. Not the maintenance barrier - a rebuild
    // only waits for hasSubscribedClient(), so an always-on message channel does not block it.
    bool hasClient();
    // True while a connection that subscribed to the USN stream is still alive, i.e. while a
    // GUI may still map a generation file. The message connection never subscribes, so an
    // always-on status channel does not hold back a rebuild.
    bool hasSubscribedClient();
    // Drops every subscribed connection (maintenance timeout fallback: a GUI that never got
    // around to releasing the mapping must not wedge the rebuild forever).
    void dropSubscribedClients();
    // Blocks new connections and keeps doing so until endMaintenance(): the service uses it
    // while it replaces a generation, and asks the connected clients to leave with
    // MSG_MAINTENANCE. False when a maintenance round is already running.
    bool beginMaintenance();
    void endMaintenance();

    // Path of the executable allowed to connect. The image path is verified from the
    // OS (GetNamedPipeClientProcessId), so it cannot be spoofed. Must be set before
    // start(); without it every client is rejected.
    void setExpectedClientPath(const std::wstring& path) { expectedClientPath_ = path; }
    // Debug only: any client process may connect and several client processes may be
    // connected at the same time. Must be set before start(). The DACL is unchanged, so
    // the client still has to be the same user.
    void setAllowAnyClient(bool allow) { allowAnyClient_ = allow; }
    // Forwards the changes the monitor just applied to every subscribed client.
    // `volume` is the volume serial (u32), the key the client routes on.
    void publishChanges(u32 volume, const std::vector<usn::Change>& changes,
                        u64 updateVersion = 0);

private:
    struct Client {
        HANDLE h = INVALID_HANDLE_VALUE;
        std::mutex w;        // serialises writers on h and guards `closing`
        std::mutex joinMtx;  // serialises join() between stop() and reapFinished()
        std::thread th;
        std::atomic<bool> done{ false };
        std::atomic<bool> closing{ false };
        u32 id = 0;
        // OS-derived PID of the client process (GetNamedPipeClientProcessId), used
        // to allow only one client process at a time.
        u32 pid = 0;
        // Set by MSG_SUBSCRIBE, read by publishChanges() on the worker thread while this
        // connection's own thread is still parsing frames: it must be atomic (a plain bool is a
        // data race, and on a weakly ordered CPU the publisher could keep seeing `false`).
        std::atomic<bool> subscribed{ false };
        // Set when MSG_CLEANUP_HELLO matched this user and profile: only then may
        // this connection submit cleanup jobs.
        std::atomic<bool> cleanupHelloOk{ false };
    };

    void acceptLoop();
    void handleClient(std::shared_ptr<Client> c);
    void reapFinished();
    void dispatch(std::shared_ptr<Client> c, const FrameHeader& hdr, const std::vector<u8>& payload);
    bool sendTo(Client& c, u16 type, u32 reqId, const std::vector<u8>& payload);
    void dropClient(Client* c);
    // Resolves the connecting process through the pipe handle: PID via
    // GetNamedPipeClientProcessId, then its image path via OpenProcess +
    // QueryFullProcessImageNameW. Fails closed.
    bool verifyClientProcess(HANDLE pipe, u32& pid, std::wstring& imagePath) const;
    bool clientPathAllowed(const std::wstring& imagePath) const;
    // Clears ownerPid_ when the owner process has no live connection left.
    // Requires clientsMtx_.
    void refreshOwnerLocked();

    // --- disk cleanup job (one at a time, process-wide) ---
    void handleCleanupHello(const std::shared_ptr<Client>& c, u32 reqId, const std::vector<u8>& payload);
    void handleCleanupJob(const std::shared_ptr<Client>& c, u32 reqId, const std::vector<u8>& payload);
    void handleCleanupCancel(const std::shared_ptr<Client>& c, u32 reqId, const std::vector<u8>& payload);
    void runCleanupJob(std::shared_ptr<Client> owner, u32 reqId, std::string jobId,
                       std::vector<const cleanup::CategoryDef*> categories,
                       u64 minAgeMs, u64 protectRecentMs);
    void cancelCleanupForClient(u32 clientId);

    std::mutex        cleanupMtx_;
    std::thread       cleanupThread_;
    std::atomic<bool> cleanupRunning_{ false };
    std::atomic<bool> cleanupCancel_{ false };
    std::string       cleanupJobId_;       // guarded by cleanupMtx_
    u32               cleanupOwnerId_ = 0; // guarded by cleanupMtx_
    u32               cleanupOwnerPid_ = 0; // guarded by cleanupMtx_

    State state() const { return state_ ? state_() : State{}; }

    StateFn state_;
    std::function<void()> onShutdown_;

    std::wstring fullName_;
    std::wstring expectedClientPath_;
    bool         allowAnyClient_ = false;   // debug: no path/single-client checks
    std::atomic<bool> stop_{ false };
    std::atomic<bool> tornDown_{ false };
    std::atomic<bool> ready_{ false };
    std::thread acceptThread_;
    std::mutex clientsMtx_;
    std::vector<std::shared_ptr<Client>> clients_;
    // PID of the one client process allowed to be connected; guarded by clientsMtx_.
    u32 ownerPid_ = 0;
    bool maintenance_ = false;
    std::atomic<u32> nextClientId_{ 1 };
    // Rate limit for the "rejected client" line; acceptLoop() is its only writer.
    ULONGLONG lastRejectLog_ = 0;
    u64       rejectedSinceLog_ = 0;
    // Rate limit for the "published to no subscriber" line; publishChanges() only runs on the
    // worker thread, so a plain member is enough.
    ULONGLONG lastNoSubscriberLog_ = 0;
};

} // namespace ipc
} // namespace pti
