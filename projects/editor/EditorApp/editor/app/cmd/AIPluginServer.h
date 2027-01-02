#pragma once
// ---------------------------------------------------------------------------
// PiPluginServer.h - pi plugin named-pipe server.
//
// Built on the process-wide completion port (ZwIocpPipe / ZwIocpPipeManager), so
// it needs no thread of its own: accepting, reading and disconnecting all run as
// overlapped operations whose completions are dispatched by
// ZwCompletionPort::RunAsyn() (the same thread that serves the prettytext_srv
// channels). Callbacks only copy bytes, reassemble one frame and post the payload
// to the UI thread; they never block.
//
// Every frame carries the WT_SESSION of the terminal it belongs to. Nothing is
// cached here: each message is posted to the UI thread, which walks the open apps
// and compares their EditorAppGetCmd_SessionId, so a closed or re-created CmdApp
// can never leave a stale routing entry behind.
//
// Instance policy: exactly one *spare* pipe instance waits for a client. As soon
// as a client connects, that instance becomes busy and a fresh spare is created,
// so the next plugin can connect immediately. When a client disconnects its
// instance is retired (the pipe is deleted on the UI thread) and a new spare is
// armed - instances are never reused.
//
// Lifecycle: Start() from AppImpl::Init (UI thread), Stop() from ~AppImpl. Neither
// may be called from a pipe callback (DeletePipe waits for the in-flight
// completion it would be running in).
// ---------------------------------------------------------------------------
namespace editor_app {

class AIPluginServer {
public:
    AIPluginServer();
    ~AIPluginServer();
    AIPluginServer(const AIPluginServer&) = delete;
    AIPluginServer& operator=(const AIPluginServer&) = delete;

    // Starts accepting plugin connections. Idempotent.
    void Start();
    // Cancels pending IO and releases every pipe instance. Idempotent; call it
    // from the UI thread only.
    void Stop();

private:
    struct Connection;

    // Creates an instance and posts its first ConnectNamedPipe. Caller holds
    // _mutex.
    Connection* CreateConnectionLocked();

    // Makes sure one instance is waiting for a client. Caller must NOT hold
    // _mutex.
    void EnsureSpare();

    // Queues EnsureSpare() on the UI thread after a failure delay.
    void ScheduleEnsureSpare();

    // Detaches `conn`'s pipe and deletes it on the UI thread (DeletePipe waits
    // for the in-flight completion, so it must not run on the port's thread).
    void RetireConnection(Connection& conn, const char* why);

    // Extracts every complete frame from `conn`'s accumulation buffer and routes
    // it. Returns false when the stream turned out to be corrupt.
    bool DrainFrames(Connection& conn);

    void RouteFrame(const std::wstring& session, uint16_t type, const std::string& payload);

    // Implementation of the pipe callbacks (one per instance).
    void HandleConnect(Connection& conn, bool success);
    void HandleRead(Connection& conn, const void* data, intptr_t len);
    void HandleDisconnect(Connection& conn);

    std::mutex                              _mutex;
    std::vector<std::unique_ptr<Connection>> _connections;
    std::atomic<bool>                       _stopping{false};
    // Pending "re-arm the accept queue" timer (guarded by _mutex).
    int64_t                                 _retryTask = 0;

    static constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\PrettyTextPi";
};

}  // namespace editor_app