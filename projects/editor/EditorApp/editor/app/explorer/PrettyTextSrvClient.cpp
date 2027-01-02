// ---------------------------------------------------------------------------
// PrettyTextSrvClient.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "PrettyTextSrvClient.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")

// Logging: use the project LOG(...) when built inside PrettyText; a plain
// fallback keeps this file unit-checkable on its own.
#ifndef PRETTYTEXT_SRV_STANDALONE_TEST
#include "chromium/base/logging.h"
#define PRETTYTEXT_SRV_LOG_ERROR(msg) LOG(ERROR) << (msg)
#define PRETTYTEXT_SRV_LOG_WARNING(msg) LOG(WARNING) << (msg)
#else
#define PRETTYTEXT_SRV_LOG_ERROR(msg) do { std::fprintf(stderr, "ERROR: %s\n", (msg).c_str()); } while (0)
#define PRETTYTEXT_SRV_LOG_WARNING(msg) do { std::fprintf(stderr, "WARN: %s\n", (msg).c_str()); } while (0)
#endif

namespace editor_app {

using namespace prettytext_srv_ipc;

namespace {

// Request ids are per connection; the stream has its own, so a plain counter works.
uint32_t nextRequestId() {
    static std::atomic<uint32_t> id{ 1 };
    return id.fetch_add(1);
}

// Status probe: one bounded wait for the state the service pushes when a connection is
// accepted (IndexState). The owner asks for it once, not on a timer.
constexpr int kProbeTimeoutMs = 5000;

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p = buf;
    const size_t s = p.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? std::wstring() : p.substr(0, s);
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool CurrentUserSid(std::wstring& sid) {
    HANDLE tok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    DWORD len = 0;
    ::GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    std::vector<unsigned char> buf(len);
    bool ok = len && ::GetTokenInformation(tok, TokenUser, buf.data(), len, &len);
    ::CloseHandle(tok);
    if (!ok) return false;
    LPWSTR s = nullptr;
    if (!::ConvertSidToStringSidW(((TOKEN_USER*)buf.data())->User.Sid, &s)) return false;
    sid = s;
    ::LocalFree(s);
    return true;
}

std::wstring DefaultDbDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    const DWORD n = ::GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    std::wstring base = (n && n < MAX_PATH) ? buf : ExeDir();
    // The instance suffix keeps two side-by-side builds (installed + developer) out of each
    // other's database; the installed layout has none, so its path stays as it was.
    return base + L"\\prettytext\\file_index" + prettytext_srv_ipc::instanceSuffix();
}

// Directory handed to prettytext_srv as its first argument: %APPDATA%\prettytext\file_index.
// Inside it the service keeps one `prettytext_srv.<serial>.db` per NTFS volume plus
// prettytext_srv.<serial>.usn / prettytext_srv.stop /
// prettytext_srv.log, and it indexes every NTFS volume on the machine.
//
// PRETTYTEXT_MMF_DB overrides the database location (debugging / moving the index to
// another disk); the directory part is what the service receives, so both sides always
// agree on where the generations are.
std::wstring DbDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    const DWORD n = ::GetEnvironmentVariableW(L"PRETTYTEXT_MMF_DB", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring path = buf;
        const size_t sep = path.find_last_of(L"\\/");
        if (sep != std::wstring::npos && sep >= 2) return path.substr(0, sep);
    }
    return DefaultDbDir();
}

void EnsureDir(const std::wstring& dir) {
    for (size_t i = 3; i <= dir.size(); ++i) {
        if (i < dir.size() && dir[i] != L'\\' && dir[i] != L'/') continue;
        ::CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
    }
}

} // namespace

// Directory the GUI loads every `prettytext_srv.<serial>.db` from; the service is launched with
// the same directory.
std::wstring IndexDir() { return DbDir(); }

// ---------------------------------------------------------------------------
// RequestIndexServiceShutdown - async continuation chain on the UI thread.
// ---------------------------------------------------------------------------
namespace {

// One shutdown handshake. Owned by the frame/close hooks and the watchdog tasks it posts
// (all of them run on the UI thread), so it needs no lock: it is only ever touched from
// the UI thread. Freed when the handshake finished and the last posted task ran.
struct ShutdownHandshake : std::enable_shared_from_this<ShutdownHandshake> {
    SrvIocpMessageChannel ch;
    std::function<void(bool, const std::string&)> done;   // UI thread, fires exactly once
    int64_t stateTimer  = 0;   // bounded wait for the state broadcast (1000 ms)
    int64_t closeTimer  = 0;   // bounded wait for the close after the request (500 ms)
    bool    ackSeen     = false;
    bool    wroteShutdown = false;
    bool    finished    = false;

    void Finish(bool ok, const std::string& err) {
        if (finished) return;
        finished = true;
        TaskManager::Singleton().CancelDelayTask(stateTimer);
        TaskManager::Singleton().CancelDelayTask(closeTimer);
        stateTimer = closeTimer = 0;
        // Drop the hooks first: they capture this shared_ptr, and without clearing them
        // the handshake (and its channel) would be kept alive forever by itself.
        ch.SetEventHandler(nullptr);
        ch.SetCloseHandler(nullptr);
        ch.Close();
        auto cb = std::move(done);
        done = nullptr;
        if (cb) cb(ok, err);
    }
};

} // namespace

void RequestIndexServiceShutdown(std::function<void(bool, const std::string&)> done) {
    if (!done) return;

    std::wstring sid;
    if (!CurrentUserSid(sid)) sid = L"user";

    // A short-lived connection of its own: the caller may have no Explorer tab open, so
    // there is no client object to borrow. The service pushes MSG_INDEX_STATE_ACK as soon as
    // it accepts, so the frame hook below fires on the UI thread once the connection is
    // accepted (a rejected one is closed without a reply, which the close hook reports).
    auto flow = std::make_shared<ShutdownHandshake>();
    flow->done = std::move(done);

    flow->ch.SetEventHandler([flow](const FrameHeader& hdr, const std::vector<u8>&) {
        if (flow->finished || flow->ackSeen) return true;
        // Only the accept-state frames interest this handshake; unrelated broadcasts
        // (e.g. a state refresh) are ignored and the wait continues.
        if (hdr.type != MSG_INDEX_STATE_ACK && hdr.type != MSG_ERROR) return true;
        flow->ackSeen = true;
        TaskManager::Singleton().CancelDelayTask(flow->stateTimer);
        flow->stateTimer = 0;

        // The connection is marked closing on the service side once the frame is dispatched,
        // so the state change the shutdown itself broadcasts is never written to it, and the
        // service drops the connection right after reading the request. That close is the
        // acknowledgement (see the close hook below): waiting for it also keeps this pipe
        // from being released while the write is still in flight.
        if (!flow->ch.Send(MSG_SHUTDOWN, nextRequestId(), nullptr, 0)) {
            flow->Finish(false, "shutdown request write failed (" +
                                std::to_string(flow->ch.lastError()) + ")");
            return true;
        }
        flow->wroteShutdown = true;
        // Bound the wait for the close that acknowledges the request.
        flow->closeTimer = TaskManager::Singleton().UpdateOrCreateDelayUITask(
            0, 500, [flow] {
                flow->Finish(false, "the service did not respond to the shutdown request");
            });
        return true;
    });

    flow->ch.SetCloseHandler([flow](DWORD error) {
        if (flow->finished) return;
        if (flow->wroteShutdown) {
            // The service read the request and closed the pipe: the request was delivered.
            flow->Finish(true, "");
        } else {
            // Connection dropped before the accept state arrived (rejected / dead service).
            flow->Finish(false, "no state broadcast from the service (" +
                                std::to_string(error) + ")");
        }
    });

    DWORD openError = 0;
    if (!flow->ch.Open(prettytext_srv_ipc::instanceName(sid), &openError)) {
        flow->Finish(false, "pipe open failed (" + std::to_string(openError) + ")");
        return;
    }
    // Bound the wait for the state broadcast the service pushes on accept.
    flow->stateTimer = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        0, 1000, [flow] {
            flow->Finish(false, "no state broadcast from the service");
        });
}

// ---------------------------------------------------------------------------
// PrettyTextSrvChangeStream
// ---------------------------------------------------------------------------
bool PrettyTextSrvChangeStream::Start(const std::wstring& pipeName,
                               const std::vector<PrettyTextSrvVolPos>& volumes,
                               std::function<void(uint32_t)> onResync,
                               std::function<void(uint32_t, uint64_t,
                                                  std::vector<pti::usn::Change>)> onChanges,
                               std::function<void(uint32_t holdSeconds)> onMaintenance,
                               std::function<void(uint32_t resyncMask)> onSubscribed,
                               std::string& err) {
    Stop();
    stop_.store(false);
    exited_.store(false);
    onResync_       = std::move(onResync);
    onChanges_      = std::move(onChanges);
    onMaintenance_  = std::move(onMaintenance);
    onSubscribed_   = std::move(onSubscribed);
    subs_.clear();
    subs_.reserve(volumes.size());
    for (const auto& v : volumes) {
        prettytext_srv_ipc::SubscribeVolume sv;
        sv.index     = v.index;
        sv.journalId = v.journalId;
        sv.lastUsn   = v.lastUsn;
        subs_.push_back(sv);
    }

        // No handshake any more: the data connection starts by subscribing.
    const std::wstring full = L"\\\\.\\pipe\\" + pipeName;
    h_ = ::CreateFileW(full.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                       nullptr);
    if (h_ == INVALID_HANDLE_VALUE) {
        err = "stream: pipe open failed (" + std::to_string(::GetLastError()) + ")";
        return false;
    }

    th_ = std::thread(&PrettyTextSrvChangeStream::Loop, this);
    return true;
}

void PrettyTextSrvChangeStream::Loop() {
    // The subscription runs here: blocking reads on the data connection must never happen
    // on the UI thread. There is no handshake any more - the service identifies the client
    // from the OS image path when the pipe is accepted, and pushes the current state on
    // accept (which this loop ignores, it is not MSG_SUBSCRIBE_ACK).
    const HANDLE h = h_;          // borrow: Loop never closes it

    do {
        const std::vector<u8> sub = prettytext_srv_ipc::EncodeSubscribe(subs_);
        if (!WriteFrame(h, MSG_SUBSCRIBE, nextRequestId(), sub.data(), (u32)sub.size())) break;

        while (!stop_.load()) {
            FrameHeader     fh{};
            std::vector<u8> rp;
            if (!ReadFrame(h, fh, rp)) break;          // aborted by Stop() or service gone

            if (fh.type == MSG_USN_BATCH) {
                prettytext_srv_ipc::UsnBatch batch = prettytext_srv_ipc::DecodeUsnBatch(rp.data(), rp.size());
                if (onChanges_ && !batch.changes.empty())
                    onChanges_(batch.volume, batch.updateVersion, std::move(batch.changes));
                continue;
            }
            if (fh.type == MSG_INDEX_READY) {
                // The service finished (re)building: volumes that did not exist when the
                // mappings were loaded are readable now, so reload them once.
                if (onResync_) onResync_(1);
                continue;
            }
            if (fh.type == MSG_SUBSCRIBE_ACK) {
                const uint32_t mask = prettytext_srv_ipc::DecodeSubscribeAck(rp.data(), rp.size());
                // Tell the owner first: from this moment on every applied change arrives as a
                // delta, so it may build its name-ordered index from the mapped file.
                if (onSubscribed_) onSubscribed_(mask);
                if (onResync_ && mask) onResync_(mask);
                continue;
            }
            if (fh.type == MSG_ERROR) break;
            if (fh.type == prettytext_srv_ipc::MSG_MAINTENANCE) {
                // The service needs the generation back: report it and leave the loop (the
                // caller closes this connection and reconnects once the rebuild is done).
                const uint32_t hold = prettytext_srv_ipc::decodeMaintenance(rp.data(), rp.size());
                if (onMaintenance_) onMaintenance_(hold);
                break;
            }
        }
    } while (false);

    exited_.store(true);
}

void PrettyTextSrvChangeStream::Stop() {
    stop_.store(true);
    if (th_.joinable()) {
        // The stream thread may be blocked in ReadFile. Closing the handle here would
        // race with that thread (double close / reading a closed handle raises
        // STATUS_INVALID_HANDLE), so abort its pending synchronous I/O instead and
        // retry until it reports exit.
        for (int i = 0; i < 200 && !exited_.load(); ++i) {
            ::CancelSynchronousIo(th_.native_handle());
            if (h_ != INVALID_HANDLE_VALUE) ::CancelIoEx(h_, nullptr);
            ::Sleep(5);
        }
        th_.join();
    }
    if (h_ != INVALID_HANDLE_VALUE) {
        ::CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
    }
}

PrettyTextSrvClient::PrettyTextSrvClient() {
    std::wstring sid;
    if (!CurrentUserSid(sid)) sid = L"user";
    pipeName_ = prettytext_srv_ipc::instanceName(sid);
    InstallFrameHandler();
}

void PrettyTextSrvClient::InstallFrameHandler() {
    // The message channel only carries broadcasts. Consuming them here (instead of leaving
    // them in a queue for a status poll) is what makes MSG_INDEX_READY usable as a reload
    // trigger: the state cache is already current when the callback runs.
    req_.SetEventHandler([this](const prettytext_srv_ipc::FrameHeader& hdr,
                                const std::vector<prettytext_srv_ipc::u8>& payload) {
        OnStateFrame(hdr, payload);
        return true;
    });
    // A dropped connection is news as well: the service stopped (or replaced the pipe), so the
    // owner must stop trusting the cached state and release what it maps. The channel posts
    // this to the UI thread, so no locking is needed around the callbacks.
    req_.SetCloseHandler([this](DWORD error) { OnMessageChannelClosed(error); });
}

void PrettyTextSrvClient::OnStateFrame(const prettytext_srv_ipc::FrameHeader& hdr,
                                       const std::vector<prettytext_srv_ipc::u8>& payload) {
    using namespace prettytext_srv_ipc;
    switch (hdr.type) {
    case MSG_INDEX_STATE_ACK: {
        Reader r(payload.data(), payload.size());
        const uint64_t generation = r.u64_();
        // [u32 ready] decides whether the generation files may be mapped (a mapped file
        // cannot be renamed over). Older services do not send it: keep the cached flag then.
        const bool hasReady   = r.ok && r.remain() >= 4;
        const bool fieldReady = hasReady ? (r.u32_() != 0) : false;
        if (!r.ok) break;
        generation_.store(generation);
        if (hasReady) ready_.store(fieldReady);
        const bool ready = ready_.load();

        IndexStateFn fn;
        {
            std::lock_guard<std::mutex> lk(_stateMutex);
            _stateSeen = true;
            fn         = _onIndexState;      // copy: the callback may replace it
            _stateCv.notify_all();
        }
        if (fn) fn(generation, ready);
        break;
    }
    case MSG_INDEX_READY: {
        // "A generation was published": the files are mappable, so treat it as ready even
        // when the preceding state broadcast was missed or came from an older service.
        ready_.store(true);
        IndexReadyFn fn = _onIndexReady;      // copy: the callback may replace it
        if (fn) fn();
        break;
    }
    case MSG_ERROR:
        break;
    default:
        break;
    }
}

void PrettyTextSrvClient::SetIndexReadyCallback(IndexReadyFn fn) {
    std::lock_guard<std::mutex> lk(_stateMutex);
    _onIndexReady = std::move(fn);
}

void PrettyTextSrvClient::SetIndexStateCallback(IndexStateFn fn) {
    std::lock_guard<std::mutex> lk(_stateMutex);
    _onIndexState = std::move(fn);
}

void PrettyTextSrvClient::SetDisconnectedCallback(DisconnectedFn fn) {
    std::lock_guard<std::mutex> lk(_stateMutex);
    _onDisconnected = std::move(fn);
}

void PrettyTextSrvClient::OnMessageChannelClosed(DWORD error) {
    // UI thread (posted by the channel). The cached state belonged to the connection that just
    // went away: a later EnsureConnected waits for the fresh push of the new one.
    ready_.store(false);
    DisconnectedFn fn;
    {
        std::lock_guard<std::mutex> lk(_stateMutex);
        _stateSeen = false;
        fn         = _onDisconnected;
    }
    PRETTYTEXT_SRV_LOG_WARNING("prettytext_srv: message channel closed (" +
                               std::to_string(error) + ")");
    if (fn) fn();
}

PrettyTextSrvClient::~PrettyTextSrvClient() { Close(); }

std::wstring PrettyTextSrvClient::FindHelper() {
    const std::wstring p = ExeDir() + L"\\prettytext_srv.exe";
    return (::GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) ? p : std::wstring();
}

void PrettyTextSrvClient::Close() {
    ready_.store(false);      // no connection, so no service readiness either
    {
        // A re-opened connection is pushed the state again, so WaitInitialState() must wait
        // for that push instead of accepting the previous connection's one.
        std::lock_guard<std::mutex> lk(_stateMutex);
        _stateSeen = false;
    }
    // Cancels pending IO and waits for the completion (milliseconds), so the caller - the
    // UI thread included - never blocks in a stuck read.
    req_.Close();
}

void PrettyTextSrvClient::SuspendForMaintenance(uint32_t seconds) {
    // The caller already unmapped the index and stopped the change stream, which is what the
    // service waits for (it only needs the mapping gone). The message connection deliberately
    // stays up: the service keeps broadcasting the state and announces MSG_INDEX_READY when
    // the rebuilt generation is published, so the GUI re-maps on that event instead of
    // a timer. Only new connects are held back for the rebuild window.
    const uint64_t hold = (uint64_t)(seconds ? seconds : 3) * 1000;
    suspendedUntil_.store(::GetTickCount64() + hold);
}

bool PrettyTextSrvClient::TryOpen(std::string& err) {
    if (suspended()) {                       // service is rebuilding: do not touch the pipe
        err = "index service is rebuilding";
        return false;
    }
    // Message connection: server -> GUI status broadcast only, so opening it is all the
    // handshake there is. The service verifies our image path and pushes the current
    // state immediately (see PipeServer::handleClient).
    {
        std::lock_guard<std::mutex> lk(_stateMutex);
        _stateSeen = false;               // only this connection's push counts
    }
    DWORD openError = 0;
    if (!req_.Open(pipeName_, &openError)) {
        err = "pipe open failed (" + std::to_string(openError) + ")";
        return false;
    }
    return true;
}

// Reads the state the service pushes as soon as the connection is accepted. There is no
// handshake any more: opening the message pipe is enough, so this only waits for that
// first MSG_INDEX_STATE_ACK and caches it.
bool PrettyTextSrvClient::WaitInitialState(std::string& err, int timeoutMs) {
    const int       waitMs = timeoutMs > 0 ? timeoutMs : kProbeTimeoutMs;
    std::unique_lock<std::mutex> lk(_stateMutex);
    // The service pushes the state on accept; the frame handler caches it and sets _stateSeen.
    if (!_stateCv.wait_for(lk, std::chrono::milliseconds(waitMs),
                           [this] { return _stateSeen || !req_.active(); })) {
        err = "no state broadcast";
        return false;
    }
    if (!_stateSeen) {
        err = "connection rejected";
        return false;
    }
    return true;
}

bool PrettyTextSrvClient::StartService(std::string& err) {
    // One elevation prompt per process: several callers (state query, change
    // stream, first search) may race to start the service, and Windows shows a
    // fresh UAC dialog for every ShellExecuteEx(runas).
    static std::atomic<bool> launchAttempted{ false };
    if (launchAttempted.exchange(true)) {
        err = "index service launch already attempted";
        return false;
    }

    const std::wstring exe = FindHelper();
    if (exe.empty()) {
        err = "prettytext_srv.exe not found next to the host executable";
        return false;
    }
    // The service takes the database directory plus the diagnostic switches. Inside the
    // directory it keeps one `prettytext_srv.<serial>.db` per NTFS volume; it also fixes the
    // volumes to index (all NTFS volumes) and the pipe name.
    //
    // Client identity checks stay on: the service only accepts the PrettyText.exe next to it
    // and a single client process (see service.h). The any-client debug mode is opt-in
    // through the PRETTYTEXT_SRV_ALLOW_ANY_CLIENT environment variable, never through this
    // launch path: the service runs elevated, so accepting arbitrary clients would let
    // any local process drive it.
    //
    // --console: mirror the service log to a terminal and log every applied file change
    // (create/modify/rename/delete with path, size and mtime). The service has no console of
    // its own, so it allocates one; that window belongs to the elevated service process.
    EnsureDir(DbDir());
    std::wstring args = L"\"" + DbDir() + L"\"";   // + L" --console"

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    // The console window created by AllocConsole follows this launch's show state, so a hidden
    // launch would hide the very log the service was asked to mirror. The service itself has no
    // window; SW_SHOWNORMAL only makes that console visible.
    //sei.nShow = SW_SHOWNORMAL;
    sei.nShow = SW_HIDE;
    if (!::ShellExecuteExW(&sei)) {
        const DWORD e = ::GetLastError();
        err = (e == ERROR_CANCELLED) ? "elevation declined by the user"
                                     : ("ShellExecuteEx(runas) failed (" + std::to_string(e) + ")");
        return false;
    }
    if (sei.hProcess) ::CloseHandle(sei.hProcess);
    return true;
}

bool PrettyTextSrvClient::EnsureConnectedLocked(int timeoutMs) {
    if (req_.active()) return true;
    if (suspended()) {
        // Never treat a maintenance window as "no service": that would end in the launch path
        // (and, with the single-instance mutex, in a pointless UAC prompt).
        lastError_ = "index service is rebuilding";
        return false;
    }

    std::string err;
    // A resident service is already up: reuse it. Never launch another instance on
    // top of it - the resident one owns the singleton and the new process would
    // exit immediately, so all a second launch is is another UAC prompt.
    if (TryOpen(err)) {
        if (WaitInitialState(err, timeoutMs)) return true;   // state pushed on accept
        // No state arrived: the connection is dead or the service speaks another protocol.
        // Replacing it is the only fix, so fall through to the launch below.
        Close();
    } else {
        Close();
    }

    // No service at all: this is the only case that may start it elevated. Only an
    // explicit user request may do this - ShellExecuteEx(runas) blocks on the UAC
    // prompt and would otherwise stall every provider call (and the UI state).
    if (!allowStart_) {
        lastError_ = "index service is not running";
        return false;
    }
    if (!StartService(err)) {
        lastError_ = err;
        PRETTYTEXT_SRV_LOG_ERROR(std::string("prettytext_srv: ") + err);
        return false;
    }

    const ULONGLONG deadline = ::GetTickCount64() + (ULONGLONG)(timeoutMs > 0 ? timeoutMs : 15000);
    for (;;) {
        if (TryOpen(err)) break;
        if (::GetTickCount64() >= deadline) {
            lastError_ = "service did not come up in time";
            PRETTYTEXT_SRV_LOG_ERROR(std::string("prettytext_srv: ") + lastError_);
            return false;
        }
        ::Sleep(200);
    }
    if (!WaitInitialState(err, timeoutMs)) {
        lastError_ = err;
        PRETTYTEXT_SRV_LOG_ERROR(std::string("prettytext_srv: ") + err);
        Close();
        return false;
    }
    return true;
}

bool PrettyTextSrvClient::EnsureConnected(int timeoutMs) {
    std::lock_guard<std::mutex> lk(mtx_);
    return EnsureConnectedLocked(timeoutMs);
}

void PrettyTextSrvClient::SetAllowStart(bool allow) {
    std::lock_guard<std::mutex> lk(mtx_);
    allowStart_ = allow;
}

bool PrettyTextSrvClient::IndexState(uint64_t& indexGeneration) {
    std::lock_guard<std::mutex> lk(mtx_);
    indexGeneration = 0;

    // One-shot query: connect only to an already running service (never launch it, which
    // would raise a UAC prompt out of nowhere) and read the state it pushes on accept. The
    // frame handler keeps the cache current afterwards - no periodic probe is needed.
    if (!req_.active()) {
        std::string err;
        if (!TryOpen(err) || !WaitInitialState(err, kProbeTimeoutMs)) {
            Close();
            return false;
        }
    }
    // The frame handler keeps the cache current, so this is just a read.
    indexGeneration = generation_.load();
    return true;
}

} // namespace editor_app
