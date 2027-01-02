#include "stdafx.h"
#include "AIPluginServer.h"
#include "AIPluginProtocol.h"
#include "editor/app/cmd/CmdApp.h"

namespace editor_app {

using namespace pi_plugin;

namespace {

// Pipe buffer sizes handed to CreateNamedPipe. The payload cap below is what
// really bounds a frame; these only size the kernel buffers.
constexpr int      kPipeBufferBytes     = 64 * 1024;
constexpr size_t   kMaxFrameBytes       = 64 * 1024;
constexpr uint16_t kMaxSessionBytes     = 256;
// A stream that never produces a complete frame is dropped instead of growing
// without bound (a buggy or hostile client).
constexpr size_t   kMaxAccumulatedBytes = 4 * kMaxFrameBytes;
// Delay before re-arming the accept queue after a failure, so a broken handle
// cannot spin on the completion port.
constexpr int      kRetryDelayMs        = 1000;

}  // namespace

// ---------------------------------------------------------------------------
// One pipe instance, owned by the server through a unique_ptr. A completion can
// never find a freed object: the instance is only destroyed on the UI thread,
// after DeletePipe() drained its in-flight operation.
// ---------------------------------------------------------------------------
struct AIPluginServer::Connection : ZwIocpPipeClient {
    enum class State {
        Idle,     // created, nothing posted yet
        Waiting,  // ConnectNamedPipe posted, waiting for a client
        Busy,     // a client is connected and Read() is armed
        Closed    // retired: pipe detached, object awaits deletion
    };

    AIPluginServer* owner = nullptr;
    ZwIocpPipe*     pipe  = nullptr;
    State           state = State::Idle;
    std::string     acc;          // partial frame bytes

    void OnConnect(OverlappedPipe*, bool success) override {
        if (owner != nullptr) owner->HandleConnect(*this, success);
    }
    void OnDisConnect(OverlappedPipe*, DWORD error) override {
        if (owner != nullptr) owner->HandleDisconnect(*this);
    }
    void OnRead(OverlappedPipe*, void* buffer, intptr_t len) override {
        if (owner != nullptr) owner->HandleRead(*this, buffer, len);
    }
};

AIPluginServer::AIPluginServer() = default;

AIPluginServer::~AIPluginServer() {
    //Stop();
}

void AIPluginServer::Start() {
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_connections.empty()) return;      // already running
    }
    _stopping.store(false);
    EnsureSpare();
}

void AIPluginServer::Stop() {
    if (_stopping.exchange(true)) return;

    std::vector<ZwIocpPipe*> pipes;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_retryTask != 0) {
            TaskManager::Singleton().CancelDelayTask(_retryTask);
            _retryTask = 0;
        }
        for (auto& conn : _connections) {
            if (conn->pipe != nullptr) {
                pipes.push_back(conn->pipe);
                conn->pipe = nullptr;           // callbacks now bail out early
            }
            conn->state = Connection::State::Closed;
        }
    }
    // CancelIoEx aborts the pending ConnectNamedPipe / ReadFile, so DeletePipe
    // drains in milliseconds. Never called from a completion callback.
    for (ZwIocpPipe* pipe : pipes) {
        ZwIocpPipeManager::Singleton().DeletePipe(pipe);
    }
    std::lock_guard<std::mutex> lock(_mutex);
    _connections.clear();
}

AIPluginServer::Connection* AIPluginServer::CreateConnectionLocked() {
    auto conn = std::make_unique<Connection>();
    conn->owner = this;

    ZwIocpPipe* pipe = ZwIocpPipeManager::Singleton().CreateByte(
        conn.get(), kPipeName, kPipeBufferBytes, kPipeBufferBytes);
    if (pipe == nullptr) {
        LOG(ERROR) << "[pi-plugin] CreateNamedPipe failed: " << ::GetLastError();
        return nullptr;
    }
    conn->pipe  = pipe;
    conn->state = Connection::State::Waiting;
    if (!pipe->Connect()) {
        LOG(ERROR) << "[pi-plugin] ConnectNamedPipe failed: " << pipe->LastError();
    }
    return _connections.emplace_back(std::move(conn)).get();
}

void AIPluginServer::EnsureSpare() {
    if (_stopping.load()) return;

    std::lock_guard<std::mutex> lock(_mutex);
    if (_stopping.load()) return;

    // Exactly one instance may be waiting for a client. Retired instances are
    // never reused (they are being deleted), so a spare always means a new pipe.
    for (auto& conn : _connections) {
        if (conn->state == Connection::State::Waiting) return;
    }
    CreateConnectionLocked();
}

void AIPluginServer::ScheduleEnsureSpare() {
    if (_stopping.load()) return;
    std::lock_guard<std::mutex> lock(_mutex);
    _retryTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _retryTask, kRetryDelayMs, [this] {
            {
                std::lock_guard<std::mutex> guard(_mutex);
                _retryTask = 0;
            }
            EnsureSpare();
        });
}

// Detaches `conn`'s pipe and hands the destruction to the UI thread: DeletePipe()
// waits for the in-flight completion, so it must not run on the port's thread.
void AIPluginServer::RetireConnection(Connection& conn, const char* why) {
    ZwIocpPipe* dead = nullptr;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        dead = conn.pipe;
        conn.pipe = nullptr;
        conn.state = Connection::State::Closed;
    }
    if (dead == nullptr) return;
    LOG(INFO) << "[pi-plugin] releasing pipe instance: " << why;

    // The pipe is detached from the connection now, so Stop() will not collect it:
    // this task owns its deletion even when a shutdown races us.
    Connection* target  = &conn;
    const bool  stopping = _stopping.load();
    TaskManager::Singleton().PostUITask([this, target, dead, stopping]() {
        ZwIocpPipeManager::Singleton().DeletePipe(dead);
        if (stopping) return;              // the list is being cleared by Stop()
        std::lock_guard<std::mutex> lock(_mutex);
        for (auto it = _connections.begin(); it != _connections.end(); ++it) {
            if (it->get() == target) {
                _connections.erase(it);
                break;
            }
        }
    });
}

void AIPluginServer::HandleConnect(Connection& conn, bool success) {
    if (_stopping.load()) return;

    if (!success) {
        // The instance is unusable (client vanished mid-handshake, or the handle
        // is broken): drop it and arm a fresh one, rate-limited so a persistent
        // failure cannot spin on the completion port.
        LOG(WARNING) << "[pi-plugin] accept failed ("
                     << (conn.pipe != nullptr ? conn.pipe->LastError() : 0) << ")";
        RetireConnection(conn, "accept failed");
        ScheduleEnsureSpare();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_mutex);
        conn.acc.clear();
        conn.state = Connection::State::Busy;
    }
    if (conn.pipe != nullptr) {
        conn.pipe->Read();              // arm the first read; never blocks
    }
    // The client took this instance: put a fresh one in the accept queue so the
    // next plugin can connect immediately.
    EnsureSpare();
}

void AIPluginServer::HandleRead(Connection& conn, const void* data, intptr_t len) {
    if (_stopping.load() || conn.pipe == nullptr) return;

    if (len > 0) {
        conn.acc.append(static_cast<const char*>(data), static_cast<size_t>(len));
        if (!DrainFrames(conn)) {
            LOG(WARNING) << "[pi-plugin] malformed frame from a plugin; dropping the stream";
            conn.acc.clear();
            conn.pipe->Disconnect();     // OnDisConnect retires the instance
            return;
        }
        if (conn.acc.size() > kMaxAccumulatedBytes) {
            LOG(WARNING) << "[pi-plugin] no complete frame after " << conn.acc.size()
                         << " bytes; dropping the stream";
            conn.acc.clear();
            conn.pipe->Disconnect();
            return;
        }
    }
    conn.pipe->Read();                  // re-arm for the next chunk
}

void AIPluginServer::HandleDisconnect(Connection& conn) {
    if (_stopping.load()) return;
    // The client is gone: this instance is finished. Drop it and accept again on
    // a fresh one.
    RetireConnection(conn, "client disconnected");
    EnsureSpare();
}

bool AIPluginServer::DrainFrames(Connection& conn) {
    size_t consumed = 0;
    for (;;) {
        const size_t avail = conn.acc.size() - consumed;
        if (avail < sizeof(MsgHeader)) break;

        MsgHeader hdr{};
        std::memcpy(&hdr, conn.acc.data() + consumed, sizeof(hdr));
        if (hdr.magic != kMagic || hdr.version != kVersion) return false;
        if (hdr.session_len > kMaxSessionBytes || hdr.payload_len > kMaxFrameBytes) {
            return false;
        }

        const size_t total = sizeof(MsgHeader) + hdr.session_len + hdr.payload_len;
        if (avail < total) break;       // wait for the rest of the frame

        const char* body = conn.acc.data() + consumed + sizeof(MsgHeader);

        std::wstring session;
        if (hdr.session_len >= sizeof(wchar_t)) {
            session.assign(reinterpret_cast<const wchar_t*>(body),
                           hdr.session_len / sizeof(wchar_t));
        }
        const std::string payload(body + hdr.session_len, hdr.payload_len);

        RouteFrame(session, hdr.type, payload);
        consumed += total;
    }
    if (consumed != 0) conn.acc.erase(0, consumed);
    return true;
}

// ---------------------------------------------------------------------------
// Routing: the app list may only be walked on the UI thread, and the message is
// already handed over there, so nothing is cached on this side.
// ---------------------------------------------------------------------------
void AIPluginServer::RouteFrame(const std::wstring& session, uint16_t type,
                                const std::string& payload) {
    if (session.empty()) return;
    TaskManager::Singleton().PostUITask([session, type, payload]() {
        CmdApp* target = nullptr;
        AppImpl::Singleton().GetAppMgr().IterateALlEditorApp([&target, &session](BaseApp* app) {
            if (app == nullptr || app->GetAppType() != EditorAppType_Cmd) return true;
            const std::any id = app->GetCmd(EditorAppGetCmd_SessionId);
            if (id.type() != typeid(std::wstring)) return true;
            if (std::any_cast<const std::wstring&>(id) != session) return true;
            target = static_cast<CmdApp*>(app);
            return false;
        });
        if (target != nullptr) target->OnAIMessage(type, payload);
    });
}

}  // namespace editor_app