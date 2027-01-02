#pragma once
// ---------------------------------------------------------------------------
// PrettyTextSrvClient.h - PrettyText side of the file-search index service.
//
// Responsibilities:
//   * locate prettytext_srv.exe next to the host executable
//   * launch it elevated (runas) on first use and connect over a named pipe
//   * expose blocking status calls (callers run them off the UI thread) and read
//     the resulting page out of the connection's shared memory segment
//
// Two connections, deliberately different in shape:
//   * message channel - server -> GUI status broadcast (MSG_INDEX_STATE_ACK), served by
//     the process-wide completion port (see SrvIocpMessageChannel.h). The only frame the
//     GUI sends on it is MSG_SHUTDOWN (Help -> Exit Index Service).
//   * data channel (USN batches) - PrettyTextSrvChangeStream below keeps its own
//     blocking connection and thread; it is intentionally not part of the IOCP migration.
//
// The service is a resident singleton shared by all PrettyText instances of the
// same user; the pipe name is per-user and the pipe DACL is restricted to that
// user. The service authenticates the client by its OS image path, so there is no
// token file and no HELLO handshake.
// ---------------------------------------------------------------------------
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

#include "PrettyTextSrvProtocol.h"
#include "SrvIocpMessageChannel.h"

namespace editor_app {

// One row of a result page. The page itself lives in the connection's shared
// segment, which the next query reuses, so every row is copied out under the
// query lock (two page fetches may run concurrently: a user fetch and its
// neighbour prefetch).
struct PrettyTextSrvPageRow {
    uint64_t     size = 0;
    int64_t      mtime = 0;
    uint32_t     attrs = 0;
    std::wstring path;
};


// One database volume position the GUI's index copy currently sits at.
struct PrettyTextSrvVolPos {
    uint32_t index = 0;
    uint64_t journalId = 0;
    int64_t  lastUsn = 0;
};

// Change stream: a second pipe connection that only carries USN batches (the
// query connection stays request/response). Callbacks fire on the stream thread.
class PrettyTextSrvChangeStream {
public:
    PrettyTextSrvChangeStream() = default;
    ~PrettyTextSrvChangeStream() { Stop(); }
    PrettyTextSrvChangeStream(const PrettyTextSrvChangeStream&) = delete;
    PrettyTextSrvChangeStream& operator=(const PrettyTextSrvChangeStream&) = delete;

    // `onSubscribed` fires once per accepted subscription (with the volume resync mask), so a
    // caller can do its first query only after the delta stream is live.
    bool Start(const std::wstring& pipeName,
               const std::vector<PrettyTextSrvVolPos>& volumes,
               std::function<void(uint32_t resyncMask)> onResync,
               std::function<void(uint32_t volume, uint64_t updateVersion,
                                  std::vector<pti::usn::Change>)> onChanges,
               std::function<void(uint32_t holdSeconds)> onMaintenance,
               std::function<void(uint32_t resyncMask)> onSubscribed,
               std::string& err);
    void Stop();
    // False once the stream thread returned (service gone) or the handle was closed.
    bool active() const { return h_ != INVALID_HANDLE_VALUE && !exited_.load(); }

private:
    void Loop();

    // The handle is written only by Start()/Stop() (both on the owning thread); the
    // stream thread borrows a copy, so Stop() can abort its read and close the handle
    // after join() without racing it.
    HANDLE                     h_ = INVALID_HANDLE_VALUE;
    std::thread                th_;
    std::atomic<bool>          stop_{ false };
    std::atomic<bool>          exited_{ false };
    std::vector<prettytext_srv_ipc::SubscribeVolume> subs_;
    std::function<void(uint32_t)> onResync_;
    std::function<void(uint32_t, uint64_t, std::vector<pti::usn::Change>)> onChanges_;
    // Service asks the GUI to release the generation it has mapped (see MSG_MAINTENANCE).
    // Fires on the stream thread; the stream thread returns right after it.
    std::function<void(uint32_t holdSeconds)> onMaintenance_;
    // MSG_SUBSCRIBE_ACK: the service accepted the subscription.
    std::function<void(uint32_t resyncMask)> onSubscribed_;
};

// Directory that holds the index: one `prettytext_srv.<serial>.db` per volume. It is what the
// service is launched with, and the GUI loads every generation found in it. Honours
// PRETTYTEXT_MMF_DB (the directory part of that path) so tests can point elsewhere; otherwise
// it is %APPDATA%\prettytext\file_index plus the side-by-side suffix of this build (see
// ipc::instanceSuffix()), so an installed and a developer build never share one database.
std::wstring IndexDir();

// Asks the resident index service to exit (MSG_SHUTDOWN). The request travels over a
// short-lived pipe connection that is opened for this one handshake, so it needs neither
// an existing connection of the caller nor a running Explorer tab.
//
// Runs without blocking any thread: the handshake is driven by the channel's frame /
// close hooks, which the channel posts to the UI thread (see SrvIocpMessageChannel).
// `done(ok, err)` runs on the UI thread once the request was acknowledged (ok=true) or
// the bounded handshake failed (ok=false, `err` says why). The service itself exits
// asynchronously afterwards.
void RequestIndexServiceShutdown(std::function<void(bool, const std::string&)> done);

class PrettyTextSrvClient {
public:
    PrettyTextSrvClient();
    ~PrettyTextSrvClient();
    PrettyTextSrvClient(const PrettyTextSrvClient&) = delete;
    PrettyTextSrvClient& operator=(const PrettyTextSrvClient&) = delete;

    // Absolute path of prettytext_srv.exe next to the host executable ("" if absent).
    static std::wstring FindHelper();

    // Connect to the resident service. When `allowStart` is false only an
    // already running service is used, so a background call never triggers the
    // elevated launch (which blocks on the UAC prompt).
    bool EnsureConnected(int timeoutMs);
    // Lets EnsureConnected start the elevated service on demand.
    void SetAllowStart(bool allow);

    // Ensures the message connection is up and returns the last state the service
    // broadcast on it. False when the service is not reachable.
    //
    // The message channel is server -> GUI apart from MSG_SHUTDOWN: there is no request to
    // send, the service pushes MSG_INDEX_STATE_ACK to every connection as soon as it is
    // accepted and again whenever the state changes. `indexGeneration` therefore reports the
    // most recent broadcast, or 0 when nothing arrived yet.
    bool IndexState(uint64_t& indexGeneration);

    // Fired on the UI thread when the service broadcasts MSG_INDEX_READY, i.e.
    // when a volume finished (re)building and its generation is published.
    using IndexReadyFn = std::function<void()>;
    void SetIndexReadyCallback(IndexReadyFn fn);

    // The service pushes MSG_INDEX_STATE_ACK when a connection is accepted and again on every
    // state change: `generation` is the published index generation, `ready` says whether the
    // generation files may be mapped right now. Fired on the UI thread, after the cached state
    // was updated - this is what makes the status probe a periodic call unnecessary.
    using IndexStateFn = std::function<void(uint64_t generation, bool ready)>;
    void SetIndexStateCallback(IndexStateFn fn);

    // Fired on the UI thread when the message connection was dropped (service stopped, pipe
    // broken, protocol mismatch). The cached state is cleared first, so ServiceReady() is
    // already false when it runs.
    using DisconnectedFn = std::function<void()>;
    void SetDisconnectedCallback(DisconnectedFn fn);

    const std::string& lastError() const { return lastError_; }
    void Close();

    // Subscribes on the data connection (see PrettyTextSrvChangeStream).
    // `onSubscribed` runs on the stream thread once the service accepted the subscription.
    bool StartChangeStream(const std::vector<PrettyTextSrvVolPos>& volumes,
                           std::function<void(uint32_t)> onResync,
                           std::function<void(uint32_t, uint64_t,
                                              std::vector<pti::usn::Change>)> onChanges,
                           std::function<void(uint32_t holdSeconds)> onMaintenance,
                           std::function<void(uint32_t)> onSubscribed,
                           std::string& err) {
        return stream_.Start(pipeName_, volumes, std::move(onResync),
                             std::move(onChanges), std::move(onMaintenance),
                             std::move(onSubscribed), err);
    }
    bool ChangeStreamActive() const { return stream_.active(); }
    // Stops feeding changes without touching the request/response connection: the caller is
    // releasing the mapped index because the service may be about to replace a generation file.
    void StopChangeStream() { stream_.Stop(); }

    // True when the service reported that it is not replacing a generation file, i.e. when the
    // GUI may map the database files. A mapped file cannot be renamed over, so mapping while a
    // publish is pending is what used to leave a volume unindexed.
    bool ServiceReady() const { return ready_.load(); }

    // The service is about to rebuild a generation. The caller unmaps the index and stops the
    // data stream; the message connection stays connected (the service keeps broadcasting the
    // state and announces MSG_INDEX_READY when the new generation is published), so only new
    // connects are held back for `seconds`.
    void SuspendForMaintenance(uint32_t seconds);
    bool suspended() const { return ::GetTickCount64() < suspendedUntil_.load(); }

private:
    bool EnsureConnectedLocked(int timeoutMs);
    bool TryOpen(std::string& err);
    // Turns the channel's frames into the cached state: MSG_INDEX_STATE_ACK updates
    // generation_/ready_, MSG_INDEX_READY calls the registered callback. Runs on the
    // UI thread (the channel posts every frame there, see SrvIocpMessageChannel.h).
    void InstallFrameHandler();
    void OnStateFrame(const prettytext_srv_ipc::FrameHeader& hdr,
                      const std::vector<prettytext_srv_ipc::u8>& payload);
    // The peer closed the message channel (posted to the UI thread by the channel): drops the
    // cached state and reports it, so the owner reacts without probing for it.
    void OnMessageChannelClosed(DWORD error);
    // Waits (bounded) for the state the service pushes when the connection is accepted.
    // There is no handshake any more, so this only reads that first broadcast.
    bool WaitInitialState(std::string& err, int timeoutMs);
    bool StartService(std::string& err);

    std::wstring pipeName_;
    // Message connection (IOCP, server -> GUI broadcast only). The change stream keeps its
    // own blocking connection (stream_ below).
    SrvIocpMessageChannel req_;
    std::string  lastError_;
    bool         allowStart_ = false;
    std::mutex   mtx_;
    // Tick until which the client must not touch the pipe (MSG_MAINTENANCE).
    std::atomic<uint64_t> suspendedUntil_{ 0 };
    // Last state the service broadcast on the message channel. Updated from the channel's
    // frame hook the moment the broadcast arrives, so a reader never sees a stale "not ready"
    // just because it did not drain a queue first.
    std::atomic<uint64_t> generation_{ 0 };
    // True while the service reports it is not replacing a generation file, i.e. when the
    // GUI may map the database files. False until a broadcast says otherwise, and after the
    // connection is closed.
    std::atomic<bool> ready_{ false };
    // Bumped/notified by every MSG_INDEX_STATE_ACK; WaitInitialState() waits for the first one.
    std::mutex              _stateMutex;
    std::condition_variable _stateCv;
    bool                    _stateSeen = false;
    // Installed once on the message channel (see InstallFrameHandler).
    IndexReadyFn            _onIndexReady;
    IndexStateFn            _onIndexState;
    DisconnectedFn          _onDisconnected;


    PrettyTextSrvChangeStream stream_;
};

} // namespace editor_app
