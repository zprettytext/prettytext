// ---------------------------------------------------------------------------
// ipc/pipe_server.cpp
// ---------------------------------------------------------------------------
#include "ipc/pipe_server.h"
#include "CleanupPolicy.h"

#include <algorithm>

#include <sddl.h>
#include <shared_mutex>

#pragma comment(lib, "advapi32.lib")

namespace pti {
namespace ipc {

namespace {

// DACL limited to the current user + LocalSystem, with a Medium mandatory
// label so the non-elevated GUI (Medium IL) can open the pipe.
std::wstring buildSddl() {
    HANDLE tok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok)) return {};

    std::wstring userSid;
    DWORD        len = 0;
    ::GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    std::vector<u8> buf(len);
    if (len && ::GetTokenInformation(tok, TokenUser, buf.data(), len, &len)) {
        PSID   sid = ((TOKEN_USER*)buf.data())->User.Sid;
        LPWSTR s   = nullptr;
        if (::ConvertSidToStringSidW(sid, &s)) {
            userSid = s;
            ::LocalFree(s);
        }
    }
    ::CloseHandle(tok);
    // Never fall back to Everyone: without the SID there is no safe DACL.
    if (userSid.empty()) return {};
    return L"D:(A;;GA;;;" + userSid + L")(A;;GA;;;SY)S:(ML;;NW;;;ME)";
}

// Full, long-name form so 8.3 spellings, '.' and '..' cannot make the same file
// compare unequal. A path that cannot be resolved is used as-is.
std::wstring normalizePath(const std::wstring& path) {
    if (path.empty()) return {};
    const DWORD need = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (need == 0) return path;
    std::wstring full(need, L'\0');
    const DWORD n = ::GetFullPathNameW(path.c_str(), need, full.data(), nullptr);
    if (n == 0 || n >= need) return path;
    full.resize(n);

    const DWORD longNeed = ::GetLongPathNameW(full.c_str(), nullptr, 0);
    if (longNeed > 0) {
        std::wstring longName(longNeed, L'\0');
        const DWORD ln = ::GetLongPathNameW(full.c_str(), longName.data(), longNeed);
        if (ln > 0 && ln < longNeed) {
            longName.resize(ln);
            return longName;
        }
    }
    return full;
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

} // namespace

bool PipeServer::start(const std::wstring& pipeName, std::string& err) {
    if (expectedClientPath_.empty() && !allowAnyClient_) {
        err = "no allowed client executable configured";
        return false;
    }
    fullName_ = L"\\\\.\\pipe\\" + pipeName;
    // Shared result pages live in the local (per-session) namespace, next to the pipe.

    // Validate the SDDL now so configuration errors surface at startup.
    const std::wstring sddl = buildSddl();
    if (sddl.empty()) {
        err = "cannot determine the current user SID for the pipe DACL";
        return false;
    }
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        err = "invalid pipe security descriptor: " + lastErrorText(::GetLastError());
        return false;
    }
    ::LocalFree(sd);

    stop_.store(false);
    acceptThread_ = std::thread(&PipeServer::acceptLoop, this);
    return true;
}

namespace {

// Joins a thread and turns a failure into a log line. A join can fail when the
// same std::thread object is joined from two places at once (the loser sees an
// already-closed handle); leaving that to std::thread would abort the process.
bool joinLogged(std::thread& t, const char* site, unsigned id = 0) {
    if (!t.joinable()) return true;
    try {
        t.join();
        return true;
    } catch (const std::exception& e) {
        logErr("[serve] join failed at %s (client %u): %s\n", site, id, e.what());
        return false;
    }
}

} // namespace

namespace {

// The pipe instance is opened with FILE_FLAG_OVERLAPPED so that no thread can be
// stuck in ReadFile/WriteFile: every operation waits on its own event with a
// bound, and a client that stops reading is cancelled and dropped instead of
// blocking the USN monitor (which would also block shutdown).
struct OverlappedOp {
    OVERLAPPED ov{};
    HANDLE     ev = INVALID_HANDLE_VALUE;
    OverlappedOp() {
        ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ov.hEvent = ev;
    }
    ~OverlappedOp() {
        if (ev != INVALID_HANDLE_VALUE) ::CloseHandle(ev);
    }
    OverlappedOp(const OverlappedOp&) = delete;
    OverlappedOp& operator=(const OverlappedOp&) = delete;
};

bool waitIo(HANDLE h, OverlappedOp& op, DWORD timeoutMs, DWORD& got) {
    got = 0;
    if (::WaitForSingleObject(op.ev, timeoutMs) != WAIT_OBJECT_0) {
        ::CancelIoEx(h, &op.ov);
        ::WaitForSingleObject(op.ev, 2000);
        ::GetOverlappedResult(h, &op.ov, &got, FALSE);
        return false;
    }
    return ::GetOverlappedResult(h, &op.ov, &got, FALSE) != 0;
}

bool writeTimed(HANDLE h, const void* data, size_t n, DWORD timeoutMs) {
    const u8* p = (const u8*)data;
    while (n > 0) {
        const DWORD chunk = (DWORD)((n > (1u << 20)) ? (1u << 20) : n);
        OverlappedOp op;
        if (op.ev == INVALID_HANDLE_VALUE) return false;
        if (!::WriteFile(h, p, chunk, nullptr, &op.ov)) {
            if (::GetLastError() != ERROR_IO_PENDING) return false;
        }
        DWORD got = 0;
        if (!waitIo(h, op, timeoutMs, got) || got == 0) return false;
        p += got;
        n -= got;
    }
    return true;
}

bool readTimed(HANDLE h, void* buf, DWORD n, DWORD& got, DWORD timeoutMs) {
    OverlappedOp op;
    if (op.ev == INVALID_HANDLE_VALUE) return false;
    got = 0;
    if (!::ReadFile(h, buf, n, nullptr, &op.ov)) {
        if (::GetLastError() != ERROR_IO_PENDING) return false;
    }
    return waitIo(h, op, timeoutMs, got) && got > 0;
}

// One "rejected client" report per interval (see acceptLoop): a GUI of another build retries
// forever, and a path mismatch must not bury the log it is supposed to explain.
constexpr ULONGLONG kRejectLogMs = 30000;

} // namespace

void PipeServer::stop() {
    stop_.store(true);
    // Teardown must run exactly once even when `stop_` is already set, otherwise
    // client threads (and their joinable std::thread objects) outlive the server and
    // std::terminate fires.
    if (tornDown_.exchange(true)) return;

    // The accept loop waits for a connection with an overlapped ConnectNamedPipe that
    // is polled every 200 ms, so it notices `stop_` without a wake connection. Its
    // listening handle is owned by that loop; closing it here would race with the
    // hand-off of a just-connected handle and could recycle the value into a thread
    // handle (which made join() fail with "no such process" and aborted the process).
    joinLogged(acceptThread_, "accept");
    // Stop a running cleanup job before the connections go away.
    cleanupCancel_.store(true);
    {
        std::lock_guard<std::mutex> lk(cleanupMtx_);
        joinLogged(cleanupThread_, "cleanup");
    }

    // Client threads poll (PeekNamedPipe + Sleep) and exit when stop_ is set; they
    // close their own handle. Joining them here instead of closing handles from
    // this thread removes the "close a handle another thread is blocked on" race
    // that crashed the process with STATUS_STACK_BUFFER_OVERRUN on shutdown.
    std::vector<std::shared_ptr<Client>> snapshot;
    {
        std::lock_guard<std::mutex> lk(clientsMtx_);
        snapshot = clients_;
    }
    for (auto& c : snapshot) {
        std::lock_guard<std::mutex> jl(c->joinMtx);
        joinLogged(c->th, "stop", c->id);
    }
    {
        // Every handler closed its own pipe handle in dropClient() before exiting;
        // do not close handles from this thread (that is what used to recycle a
        // handle value into a fresh thread handle).
        std::lock_guard<std::mutex> lk(clientsMtx_);
        clients_.clear();
        clients_.clear();
        ownerPid_ = 0;
    }
}

void PipeServer::acceptLoop() {
    int createFailures = 0;
    while (!stop_.load()) {
        const std::wstring sddl = buildSddl();
        if (sddl.empty()) {
            logErr("[serve] cannot determine the current user SID; no pipe is created\n");
            if (++createFailures > 50) {
                logErr("[serve] cannot create the pipe; exiting to release the singleton\n");
                ::ExitProcess(1);
            }
            ::Sleep(200);
            continue;
        }

        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
                sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
            logErr("[serve] invalid pipe security descriptor: %s\n",
                   lastErrorText(::GetLastError()).c_str());
            if (++createFailures > 50) {
                logErr("[serve] cannot create the pipe; exiting to release the singleton\n");
                ::ExitProcess(1);
            }
            ::Sleep(200);
            continue;
        }
        SECURITY_ATTRIBUTES sa{};
        sa.nLength              = sizeof(sa);
        sa.bInheritHandle       = FALSE;
        sa.lpSecurityDescriptor = sd;

        HANDLE h = ::CreateNamedPipeW(
            fullName_.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            1 << 16, 1 << 16, 0, &sa);
        ::LocalFree(sd);

        if (h == INVALID_HANDLE_VALUE) {
            if (!stop_.load()) {
                logErr("[serve] CreateNamedPipe failed: %s\n",
                       lastErrorText(::GetLastError()).c_str());
                // This process holds the singleton mutex: without a listener it is a
                // zombie that no client can talk to and no later instance can replace.
                if (++createFailures > 50) {        // ~10 s of retries
                    logErr("[serve] cannot create the pipe; exiting to release the singleton\n");
                    ::ExitProcess(1);
                }
            }
            ::Sleep(200);
            continue;
        }
        createFailures = 0;

        // Overlapped ConnectNamedPipe returns ERROR_IO_PENDING; wait in slices so a
        // shutdown request is noticed even when no client ever connects.
        OverlappedOp acceptOp;
        BOOL connected = ::ConnectNamedPipe(h, &acceptOp.ov);
        DWORD e = ::GetLastError();
        if (!connected && e == ERROR_IO_PENDING) {
            for (;;) {
                if (::WaitForSingleObject(acceptOp.ev, 200) == WAIT_OBJECT_0) {
                    DWORD got = 0;
                    connected = ::GetOverlappedResult(h, &acceptOp.ov, &got, FALSE);
                    e = connected ? ERROR_SUCCESS : ::GetLastError();
                    break;
                }
                if (stop_.load()) {
                    ::CancelIoEx(h, &acceptOp.ov);
                    ::WaitForSingleObject(acceptOp.ev, 2000);
                    DWORD got = 0;
                    ::GetOverlappedResult(h, &acceptOp.ov, &got, FALSE);
                    connected = FALSE;
                    e = ERROR_OPERATION_ABORTED;
                    break;
                }
            }
        }
        if (!connected && e != ERROR_PIPE_CONNECTED) {
            ::CloseHandle(h);
            if (stop_.load()) break;
            continue;
        }

        // Only the configured GUI may connect, and only one client process at a time.
        // The PID and image path come from the OS (pipe handle -> process), not from
        // HELLO, so a client cannot spoof them. A rejected connection is closed without
        // a reply: the real GUI retries through its normal reconnect path.
        // allowAnyClient_ (debug) drops both checks and keeps the logging only.
        u32          clientPid = 0;
        std::wstring clientPath;
        if (!verifyClientProcess(h, clientPid, clientPath) && !allowAnyClient_) {
            ::CloseHandle(h);
            continue;
        }
        if (!allowAnyClient_ && !clientPathAllowed(clientPath)) {
            // A GUI of another build keeps retrying (its status poll reconnects every few
            // seconds), so this is rate limited: one line per kRejectLogMs with the number of
            // rejections it stands for. Without that a path mismatch buries the whole log.
            const ULONGLONG now = ::GetTickCount64();
            if (now - lastRejectLog_ >= kRejectLogMs) {
                if (rejectedSinceLog_)
                    logErr("[serve] rejected client pid %u (%ls): only %ls may connect "
                           "(%llu more rejection(s) since the last line)\n",
                           clientPid, clientPath.c_str(), expectedClientPath_.c_str(),
                           (unsigned long long)rejectedSinceLog_);
                else
                    logErr("[serve] rejected client pid %u (%ls): only %ls may connect\n",
                           clientPid, clientPath.c_str(), expectedClientPath_.c_str());
                lastRejectLog_    = now;
                rejectedSinceLog_ = 0;
            } else {
                ++rejectedSinceLog_;
            }
            ::CloseHandle(h);
            continue;
        }
        if (allowAnyClient_) {
            logMsg("[serve] client pid %u (%ls) accepted [any-client debug mode]\n", clientPid,
                   clientPath.empty() ? L"image unknown" : clientPath.c_str());
        }

        auto c = std::make_shared<Client>();
        c->h = h;
        c->id = nextClientId_.fetch_add(1);
        c->pid = clientPid;
        {
            std::lock_guard<std::mutex> lk(clientsMtx_);
            if (maintenance_) {
                // The connection lands after accept, so it cannot be told to leave with
                // MSG_MAINTENANCE while the rebuild runs: close it here.
                ::CloseHandle(h);
                continue;
            }
            if (!allowAnyClient_ && ownerPid_ != 0 && ownerPid_ != clientPid) {
                ::CloseHandle(h);
                logErr("[serve] rejected client pid %u: already serving pid %u\n",
                       clientPid, ownerPid_);
                continue;
            }
            ownerPid_ = clientPid;
            clients_.push_back(c);
        }
        c->th = std::thread(&PipeServer::handleClient, this, c);
        reapFinished();
    }

    // Leaving the loop without a shutdown request must not keep the process alive: it
    // still owns the singleton mutex, so every later instance would be locked out
    // ("process running, pipe missing"). Exit instead.
    if (!stop_.load()) {
        logErr("[serve] accept loop exited unexpectedly; exiting to release the singleton\n");
        ::ExitProcess(1);
    }
}

void PipeServer::dropClient(Client* raw) {
    cancelCleanupForClient(raw->id);
    std::lock_guard<std::mutex> lk(clientsMtx_);
    for (auto& c : clients_) {
        if (c.get() != raw) continue;
        if (c->h != INVALID_HANDLE_VALUE) {
            ::CloseHandle(c->h);
            c->h = INVALID_HANDLE_VALUE;
        }
        c->closing.store(true);
        // The handler thread owns this object's std::thread: it must not be
        // destroyed while still joinable, so the entry stays in `clients_` until
        // reapFinished()/stop() joins it.
        c->done.store(true);
        // Another connection of the same GUI process (the change stream) may still
        // be live; only release the single-client slot when the last one is gone.
        refreshOwnerLocked();
        return;
    }
}

void PipeServer::reapFinished() {
    std::vector<std::shared_ptr<Client>> finished;
    {
        std::lock_guard<std::mutex> lk(clientsMtx_);
        for (auto it = clients_.begin(); it != clients_.end();) {
            if ((*it)->done.load()) {
                finished.push_back(*it);
                it = clients_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& c : finished) {
        std::lock_guard<std::mutex> jl(c->joinMtx);
        joinLogged(c->th, "reap", c->id);
    }
}

bool PipeServer::sendTo(Client& c, u16 type, u32 reqId, const std::vector<u8>& payload) {
    if (payload.size() > kMaxPayload) return false;

    // One contiguous buffer per frame so the overlapped write is a single
    // operation (and therefore a single bounded wait).
    std::vector<u8> frame(sizeof(FrameHeader) + payload.size());
    const FrameHeader hdr{ kMagic, kProtoVer, type, reqId, (u32)payload.size() };
    std::memcpy(frame.data(), &hdr, sizeof(hdr));
    if (!payload.empty())
        std::memcpy(frame.data() + sizeof(hdr), payload.data(), payload.size());

    std::lock_guard<std::mutex> lk(c.w);
    if (c.h == INVALID_HANDLE_VALUE || c.closing.load()) return false;
    if (!writeTimed(c.h, frame.data(), frame.size(), 1000)) {
        logErr("[serve] client %u: write timed out; dropping the connection\n", c.id);
        c.closing.store(true);
        return false;
    }
    return true;
}

void PipeServer::broadcast(u16 type, u32 reqId, const std::vector<u8>& payload) {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    for (auto& c : clients_) {
        if (c->h == INVALID_HANDLE_VALUE || c->closing.load()) continue;
        sendTo(*c, type, reqId, payload);
    }
}

bool PipeServer::verifyClientProcess(HANDLE pipe, u32& pid, std::wstring& imagePath) const {
    ULONG clientPid = 0;
    if (!::GetNamedPipeClientProcessId(pipe, &clientPid)) {
        logErr("[serve] GetNamedPipeClientProcessId failed: %s\n",
               lastErrorText(::GetLastError()).c_str());
        return false;
    }
    pid = (u32)clientPid;

    HANDLE proc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) {
        logErr("[serve] cannot open client pid %u: %s\n", pid,
               lastErrorText(::GetLastError()).c_str());
        return false;
    }
    std::wstring path(32768, L'\0');
    DWORD        len = (DWORD)path.size();
    const bool   ok  = ::QueryFullProcessImageNameW(proc, 0, path.data(), &len) != 0;
    const DWORD  err = ok ? 0 : ::GetLastError();
    ::CloseHandle(proc);
    if (!ok) {
        logErr("[serve] cannot query the image of client pid %u: %s\n", pid,
               lastErrorText(err).c_str());
        return false;
    }
    path.resize(len);
    imagePath = std::move(path);
    return true;
}

bool PipeServer::clientPathAllowed(const std::wstring& imagePath) const {
    return samePath(normalizePath(imagePath), normalizePath(expectedClientPath_));
}

void PipeServer::refreshOwnerLocked() {
    if (ownerPid_ == 0) return;
    for (const auto& c : clients_) {
        if (c->h != INVALID_HANDLE_VALUE && !c->closing.load() && c->pid == ownerPid_) return;
    }
    ownerPid_ = 0;
}

bool PipeServer::beginMaintenance() {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    if (maintenance_) return false;
    // New connections are refused from here on; the ones already accepted are asked to release
    // the generation by the caller (MSG_MAINTENANCE) and are watched with
    // hasSubscribedClient() - the message channel stays connected throughout.
    maintenance_ = true;
    return true;
}

void PipeServer::endMaintenance() {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    maintenance_ = false;
}

std::vector<u8> PipeServer::statePayload() const {
    return encodeIndexState(state().generation, ready_.load() ? State_Ready : State_Indexing);
}

bool PipeServer::hasClient() {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    for (auto& c : clients_) {
        if (c->h != INVALID_HANDLE_VALUE && !c->closing.load()) return true;
    }
    return false;
}

bool PipeServer::hasSubscribedClient() {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    for (auto& c : clients_) {
        if (c->h == INVALID_HANDLE_VALUE || c->closing.load()) continue;
        // Only the data connection subscribes; the GUI opens it once it has mapped the
        // generations and closes it when it releases them.
        if (c->subscribed.load()) return true;
    }
    return false;
}

void PipeServer::dropSubscribedClients() {
    std::lock_guard<std::mutex> lk(clientsMtx_);
    for (auto& c : clients_) {
        if (c->h == INVALID_HANDLE_VALUE || c->closing.load()) continue;
        if (!c->subscribed.load()) continue;
        // Signal the handler thread; it closes its own handle in dropClient() (closing it here
        // would race with the read it may be blocked in).
        c->closing.store(true);
    }
}

void PipeServer::publishChanges(u32 volume, const std::vector<usn::Change>& changes,
                                u64 updateVersion) {
    if (changes.empty() || stop_.load()) return;
    const std::vector<u8> frame = encodeUsnBatch(volume, changes.data(), changes.size(),
                                                  updateVersion);

    // Only connections that asked for changes get a batch. That is per connection and not per
    // process: the GUI's request/response connection never subscribes, its change-stream
    // connection does, and a subscription only exists once its MSG_SUBSCRIBE has been
    // dispatched - a batch published before that is dropped (the client's own generation load
    // or the SUBSCRIBE_ACK resync mask covers it).
    size_t open = 0, subscribed = 0, delivered = 0;
    {
        std::lock_guard<std::mutex> lk(clientsMtx_);
        for (auto& c : clients_) {
            if (c->h == INVALID_HANDLE_VALUE || c->closing.load()) continue;
            ++open;
            if (!c->subscribed.load()) continue;
            ++subscribed;
            if (sendTo(*c, MSG_USN_BATCH, 0, frame)) ++delivered;
        }
    }
    // Say it once in a while: "the GUI never sees changes" looks like a service bug otherwise,
    // and the reason is always one of these counters.
    if (subscribed == 0) {
        const ULONGLONG now = ::GetTickCount64();
        if (now - lastNoSubscriberLog_ >= 30000) {
            lastNoSubscriberLog_ = now;
            /*logMsg("[serve] volume %u: %zu change(s) published but no connection has subscribed"
                   " yet (%zu open connection(s)); the next batch goes to the subscriber\n",
                   volume, changes.size(), open);*/
        }
    } else if (delivered == 0) {
        logErr("[serve] volume %u: %zu change(s) could not be delivered to any of %zu "
               "subscriber(s)\n", volume, changes.size(), subscribed);
    }
}

// Reads whatever the client has already sent and dispatches complete frames.
// A blocking ReadFile here would serialise against the writes from the monitor
// thread on the same (synchronous) pipe handle: the monitor would block inside
// publishChanges and stop applying USN changes entirely. PeekNamedPipe + a short
// sleep keeps the read side non-blocking.
void PipeServer::handleClient(std::shared_ptr<Client> c) {
    std::vector<u8> buf;
    std::vector<u8> payload;

    // There is no HELLO handshake any more, so a fresh connection is told the current
    // state right away. The GUI's message connection uses it as its first status, the
    // data connection ignores it (it waits for SUBSCRIBE_ACK).
    sendTo(*c, MSG_INDEX_STATE_ACK, 0, statePayload());

    while (!stop_.load() && !c->closing.load()) {
        DWORD avail = 0;
        if (!::PeekNamedPipe(c->h, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail == 0) {
            ::Sleep(10);
            continue;
        }
        const DWORD want = (avail > (1u << 20)) ? (1u << 20) : avail;
        const size_t old = buf.size();
        buf.resize(old + want);
        DWORD got = 0;
        if (!readTimed(c->h, buf.data() + old, want, got, 1000)) break;
        buf.resize(old + got);

        size_t off  = 0;
        bool   drop = false;
        while (!drop) {
            if (buf.size() - off < sizeof(FrameHeader)) break;
            FrameHeader hdr{};
            std::memcpy(&hdr, buf.data() + off, sizeof(hdr));
            if (hdr.magic != kMagic || hdr.version != kProtoVer) {
                logErr("[serve] client %u: bad frame (magic=%08x ver=%u), dropping\n",
                       c->id, hdr.magic, (unsigned)hdr.version);
                drop = true;
                break;
            }
            if (hdr.payloadLen > kMaxPayload) {
                logErr("[serve] client %u: frame payload %u too large\n", c->id, hdr.payloadLen);
                drop = true;
                break;
            }
            if (buf.size() - off < sizeof(FrameHeader) + hdr.payloadLen) break;
            payload.assign(buf.begin() + (ptrdiff_t)off + sizeof(FrameHeader),
                           buf.begin() + (ptrdiff_t)off + sizeof(FrameHeader) + hdr.payloadLen);
            off += sizeof(FrameHeader) + hdr.payloadLen;

            // No HELLO handshake: any connection may send any supported message. The
            // image-path check at accept already decided the client is allowed; a
            // protocol version mismatch surfaces as a bad frame a moment earlier,
            // which the caller above closes. A new connection is told the current
            // state as soon as it connects (see acceptLoop).
            dispatch(c, hdr, payload);
            if (stop_.load()) {
                drop = true;
                break;
            }
        }
        if (off) buf.erase(buf.begin(), buf.begin() + (ptrdiff_t)off);
        if (drop) break;
        if (buf.size() > kMaxPayload) {
            logErr("[serve] client %u: receive backlog exceeds the payload limit\n", c->id);
            break;
        }
    }
    dropClient(c.get());
}





namespace {

std::string LowerAscii(std::string text) {
    for (char& ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    }
    return text;
}

// SID of the account this (elevated) service runs as, as a string.
std::string ServiceSidString() {
    static const std::string sid = [] {
        HANDLE token = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return std::string();
        DWORD size = 0;
        ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::string out;
        if (size > 0) {
            std::vector<u8> buffer(size);
            if (::GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
                LPWSTR text = nullptr;
                if (::ConvertSidToStringSidW(((TOKEN_USER*)buffer.data())->User.Sid, &text)) {
                    out = toUtf8(std::wstring(text));
                    ::LocalFree(text);
                }
            }
        }
        ::CloseHandle(token);
        return out;
    }();
    return sid;
}

std::string ServiceProfileString() {
    static const std::string profile = [] {
        wchar_t buffer[1024] = {0};
        const DWORD length = ::GetEnvironmentVariableW(L"USERPROFILE", buffer, _countof(buffer));
        return (length > 0 && length < _countof(buffer)) ? toUtf8(std::wstring(buffer, length))
                                                         : std::string();
    }();
    return profile;
}

const cleanup::CategoryDef* FindCleanupCategory(const std::string& id) {
    size_t count = 0;
    const cleanup::CategoryDef* table = cleanup::Categories(&count);
    for (size_t i = 0; i < count; ++i) {
        if (id == table[i].id) return &table[i];
    }
    return nullptr;
}

struct ServiceCleanupCounters {
    uint64_t measuredBytes = 0;
    uint64_t measuredFiles = 0;
    uint64_t deletedBytes  = 0;
    uint64_t deletedFiles  = 0;
    uint64_t failedFiles   = 0;
    uint64_t failedBytes   = 0;
    uint64_t accessDenied  = 0;
    uint64_t inUse         = 0;
    uint64_t pathTooLong   = 0;
    uint64_t recent        = 0;
    uint64_t other         = 0;
    uint64_t policySkipped = 0;
};

u32 WireReason(cleanup::FailureReason reason) {
    switch (reason) {
        case cleanup::FailureReason::access_denied:       return 0;
        case cleanup::FailureReason::in_use:              return 1;
        case cleanup::FailureReason::read_only:           return 2;
        case cleanup::FailureReason::path_too_long:       return 3;
        case cleanup::FailureReason::io_error:            return 4;
        case cleanup::FailureReason::recent:              return 5;
        case cleanup::FailureReason::policy_skip:         return 6;
        case cleanup::FailureReason::recycle_unsupported: return 7;
    }
    return 4;
}

u32 WireRetryable(cleanup::FailureReason reason) {
    return cleanup::ReasonRetryable(reason) ? 1u : 0u;
}

} // namespace

void PipeServer::handleCleanupHello(const std::shared_ptr<Client>& c, u32 reqId,
                                    const std::vector<u8>& payload) {
    std::string clientSid;
    std::string clientProfile;
    const bool parsed = decodeCleanupHello(payload.data(), payload.size(), clientSid, clientProfile);
    const std::string serviceSid     = ServiceSidString();
    const std::string serviceProfile = ServiceProfileString();
    const bool sidMatch     = parsed && !clientSid.empty() && LowerAscii(clientSid) == LowerAscii(serviceSid);
    const bool profileMatch = parsed && !clientProfile.empty() &&
                              LowerAscii(clientProfile) == LowerAscii(serviceProfile);
    const bool sameUser = sidMatch && profileMatch;
    c->cleanupHelloOk.store(sameUser);
    logMsg("[cleanup] client %u hello: sameUser=%u sidMatch=%u profileMatch=%u\n", c->id,
           sameUser ? 1u : 0u, sidMatch ? 1u : 0u, profileMatch ? 1u : 0u);
    sendTo(*c, MSG_CLEANUP_HELLO, reqId,
           encodeCleanupHelloReply(serviceSid, serviceProfile, sameUser ? 1u : 0u));
}

void PipeServer::handleCleanupJob(const std::shared_ptr<Client>& c, u32 reqId,
                                  const std::vector<u8>& payload) {
    auto reject = [&](const char* reason) {
        logErr("[cleanup] client %u: job rejected (%s)\n", c->id, reason);
        sendTo(*c, MSG_CLEANUP_JOB, reqId, encodeCleanupJobReply(0, reason));
    };

    // any-client debug mode disables the client identity check; destructive
    // operations must never be reachable through it.
    if (allowAnyClient_) {
        reject("rejected");
        return;
    }
    if (!c->cleanupHelloOk.load()) {
        reject("hello_required");
        return;
    }

    const CleanupJobReq req = decodeCleanupJob(payload.data(), payload.size());
    if (req.jobId.empty()) {
        reject("invalid_job");
        return;
    }

    std::vector<const cleanup::CategoryDef*> categories;
    for (const std::string& id : req.categories) {
        const cleanup::CategoryDef* def = FindCleanupCategory(id);
        if (def == nullptr || def->virtualItem) {
            reject("invalid_category");
            return;
        }
        categories.push_back(def);
    }
    if (categories.empty()) {
        reject("no_categories");
        return;
    }

    std::lock_guard<std::mutex> lk(cleanupMtx_);
    if (cleanupRunning_.load()) {
        reject("busy");
        return;
    }
    if (cleanupThread_.joinable()) cleanupThread_.join();

    cleanupJobId_    = req.jobId;
    cleanupOwnerId_  = c->id;
    cleanupOwnerPid_ = c->pid;
    cleanupCancel_.store(false);
    cleanupRunning_.store(true);
    logMsg("[cleanup] client %u: job %s started (%zu category(ies))\n", c->id, req.jobId.c_str(),
           categories.size());
    sendTo(*c, MSG_CLEANUP_JOB, reqId, encodeCleanupJobReply(1, std::string()));
    cleanupThread_ = std::thread(&PipeServer::runCleanupJob, this, c, reqId, req.jobId,
                                 std::move(categories), req.minAgeMs, req.protectRecentMs);
}

void PipeServer::handleCleanupCancel(const std::shared_ptr<Client>& c, u32 reqId,
                                     const std::vector<u8>& payload) {
    const std::string jobId = decodeCleanupSingleId(payload.data(), payload.size());
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(cleanupMtx_);
        if (cleanupRunning_.load() && cleanupJobId_ == jobId && cleanupOwnerPid_ == c->pid) {
            cleanupCancel_.store(true);
            found = true;
        }
    }
    sendTo(*c, MSG_CLEANUP_CANCEL, reqId, encodeCleanupFound(found ? 1u : 0u));
}

void PipeServer::cancelCleanupForClient(u32 clientId) {
    std::lock_guard<std::mutex> lk(cleanupMtx_);
    if (cleanupRunning_.load() && cleanupOwnerId_ == clientId) cleanupCancel_.store(true);
}

void PipeServer::runCleanupJob(std::shared_ptr<Client> owner, u32 reqId, std::string jobId,
                               std::vector<const cleanup::CategoryDef*> categories,
                               u64 minAgeMs, u64 protectRecentMs) {
    const u64 startedQpc = cleanup::QpcMs();
    CleanupDoneWire done;
    done.jobId = jobId;
    done.ok    = 1;
    bool canceled = false;

    for (const cleanup::CategoryDef* def : categories) {
        if (cleanupCancel_.load()) canceled = true;

        ServiceCleanupCounters counters;
        CleanupCategoryWire    catWire;
        catWire.id = def->id;

        if (canceled) {
            catWire.state = (u32)CleanupWireState::skipped;
        } else {
            const std::vector<std::wstring> roots = cleanup::ExpandRoots(*def);
            if (roots.empty()) {
                catWire.state = (u32)CleanupWireState::skipped;
            } else {
                const uint64_t nowMs = cleanup::NowUnixMs();
                const auto isCancelled = [this] { return cleanupCancel_.load(); };

                CleanupProgressWire prog;
                prog.jobId      = jobId;
                prog.categoryId = def->id;
                u64 lastEmit = cleanup::QpcMs();
                auto emit = [&](bool force) {
                    const u64 now = cleanup::QpcMs();
                    if (!force && now - lastEmit < 200) return;
                    lastEmit = now;
                    prog.elapsedMs = now > startedQpc ? now - startedQpc : 0;
                    if (!sendTo(*owner, MSG_CLEANUP_PROGRESS, reqId, encodeCleanupProgress(prog))) {
                        cleanupCancel_.store(true);
                    }
                };

                prog.phase = 0;  // measure
                bool finished = cleanup::EnumerateCategoryFiles(*def, roots, minAgeMs, isCancelled,
                    [&](const cleanup::FileEntry& entry) {
                        if (cleanup::IsProtectedPath(entry.path)) {
                            ++counters.policySkipped;
                            return true;
                        }
                        if (cleanup::IsRecentFile(entry.mtimeMs, protectRecentMs, nowMs)) {
                            ++counters.recent;
                            return true;
                        }
                        ++counters.measuredFiles;
                        counters.measuredBytes += entry.size;
                        prog.filesDone   = counters.measuredFiles;
                        prog.bytesDone   = counters.measuredBytes;
                        prog.currentPath = toUtf8(entry.path);
                        emit(false);
                        return true;
                    });
                if (!finished) canceled = true;

                if (!canceled) {
                    prog.filesTotal = counters.measuredFiles;
                    prog.bytesTotal = counters.measuredBytes;
                    prog.filesDone  = 0;
                    prog.bytesDone  = 0;
                    prog.phase      = 1;  // delete
                    emit(true);

                    auto recordFailure = [&](const std::wstring& path, uint64_t size,
                                             cleanup::FailureReason reason) {
                        ++counters.failedFiles;
                        counters.failedBytes += size;
                        switch (reason) {
                            case cleanup::FailureReason::access_denied: ++counters.accessDenied; break;
                            case cleanup::FailureReason::in_use:        ++counters.inUse; break;
                            case cleanup::FailureReason::path_too_long: ++counters.pathTooLong; break;
                            default:                                    ++counters.other; break;
                        }
                        if (done.failures.size() < 200) {
                            CleanupFailureWire f;
                            f.path       = toUtf8(path);
                            f.categoryId = def->id;
                            f.reason     = WireReason(reason);
                            f.retryable  = WireRetryable(reason);
                            done.failures.push_back(std::move(f));
                        } else {
                            done.failuresTruncated = 1;
                        }
                    };

                    finished = cleanup::EnumerateCategoryFiles(*def, roots, minAgeMs, isCancelled,
                        [&](const cleanup::FileEntry& entry) {
                            if (cleanup::IsProtectedPath(entry.path)) return true;
                            if (cleanup::IsRecentFile(entry.mtimeMs, protectRecentMs, nowMs)) return true;
                            ++prog.filesDone;
                            if ((entry.attributes & FILE_ATTRIBUTE_READONLY) != 0) {
                                recordFailure(entry.path, entry.size, cleanup::FailureReason::read_only);
                            } else if (!::DeleteFileW(cleanup::ExtendedPath(entry.path).c_str())) {
                                const DWORD err = ::GetLastError();
                                if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
                                    recordFailure(entry.path, entry.size,
                                                  cleanup::ReasonFromWin32(err, entry.attributes));
                                }
                            } else {
                                ++counters.deletedFiles;
                                counters.deletedBytes += entry.size;
                                prog.currentPath = toUtf8(entry.path);
                            }
                            prog.bytesDone += entry.size;
                            emit(false);
                            return true;
                        });
                    if (!finished) canceled = true;
                }

                catWire.measuredBytes = counters.measuredBytes;
                catWire.deletedBytes  = counters.deletedBytes;
                catWire.deletedFiles  = counters.deletedFiles;
                catWire.failedFiles   = counters.failedFiles;
                catWire.failedBytes   = counters.failedBytes;
                catWire.accessDenied  = counters.accessDenied;
                catWire.inUse         = counters.inUse;
                catWire.pathTooLong   = counters.pathTooLong;
                catWire.recent        = counters.recent;
                catWire.other         = counters.other + counters.policySkipped;
                catWire.state = (u32)((canceled || counters.failedFiles > 0)
                                          ? CleanupWireState::partial
                                          : CleanupWireState::done);
            }
        }

        done.freedBytes   += catWire.deletedBytes;
        done.deletedFiles += catWire.deletedFiles;
        done.failedFiles  += catWire.failedFiles;
        done.categories.push_back(std::move(catWire));
    }

    done.canceled = canceled ? 1u : 0u;
    sendTo(*owner, MSG_CLEANUP_DONE, reqId, encodeCleanupDone(done));
    logMsg("[cleanup] job %s finished: canceled=%u freed=%llu files=%llu failed=%llu\n",
           jobId.c_str(), done.canceled, (unsigned long long)done.freedBytes,
           (unsigned long long)done.deletedFiles, (unsigned long long)done.failedFiles);
    cleanupRunning_.store(false);
}

void PipeServer::dispatch(std::shared_ptr<Client> c, const FrameHeader& hdr, const std::vector<u8>& payload) {
    switch (hdr.type) {
    case MSG_SUBSCRIBE: {
        // The GUI maps the databases itself and reports, per volume, the updateVersion it
        // already has in SubVolume::lastUsn; SubVolume::index is the volume serial. This
        // service keeps no journal backlog, so a version mismatch is the only signal that
        // the client's copy of that volume is stale. Setting the bit makes it reload the
        // mappings exactly once.
        // A client that just mapped the file can be a couple of batches behind (the service
        // kept publishing while it read the generation); reloading for that would loop on a
        // busy volume, so only a real gap (service was down, journal replayed) resyncs.
        constexpr u64 kGapTolerance = 16;
        const SubscribeReq q  = decodeSubscribe(payload.data(), payload.size());
        const State        st = state();
        u32                resyncMask = 0;
        for (const auto& v : q.volumes) {
            u64 have = 0;
            bool known = false;
            for (const auto& sv : st.vol) {
                if (sv.serial == v.index) { have = sv.updateVersion; known = true; break; }
            }
            if (!known || have > (u64)v.lastUsn + kGapTolerance) {
                resyncMask |= 1u << (v.index & 31);
                logMsg("[stream] volume %u: client at updateVersion %lld, service at %llu;"
                       " reload required\n",
                       v.index, (long long)v.lastUsn, (unsigned long long)have);
            }
        }
        c->subscribed = true;
        // Once per connection, next to the resync lines above: this is the moment this
        // connection starts receiving MSG_USN_BATCH.
        logMsg("[stream] client %u subscribed (%zu volume(s))\n", c->id, q.volumes.size());
        sendTo(*c, MSG_SUBSCRIBE_ACK, hdr.requestId, encodeSubscribeAck(resyncMask));
        break;
    }
    case MSG_INDEX_READY:
        // Server -> client only.
        logErr("[serve] client %u: unexpected MSG_INDEX_READY, ignoring\n", c->id);
        break;
    case MSG_SHUTDOWN:
        // The GUI's Help menu asks the service to exit. Only an accepted client reaches
        // this point (the image-path check ran at accept), so no further check is needed.
        // The connection is marked closing before the request is handled: the shutdown path
        // broadcasts a state change, and this one-shot connection is not waited on.
        c->closing.store(true);
        if (onShutdown_) {
            logMsg("[serve] client %u requested shutdown\n", c->id);
            onShutdown_();
        } else {
            logErr("[serve] client %u requested shutdown, but no handler is installed\n", c->id);
        }
        break;
    case MSG_CLEANUP_CAPS:
        sendTo(*c, MSG_CLEANUP_CAPS, hdr.requestId, encodeCleanupCaps(1, 1));
        break;
    case MSG_CLEANUP_HELLO:
        handleCleanupHello(c, hdr.requestId, payload);
        break;
    case MSG_CLEANUP_JOB:
        handleCleanupJob(c, hdr.requestId, payload);
        break;
    case MSG_CLEANUP_CANCEL:
        handleCleanupCancel(c, hdr.requestId, payload);
        break;
    case MSG_CLEANUP_PROGRESS:
    case MSG_CLEANUP_DONE:
        logErr("[serve] client %u: unexpected cleanup push from client, ignoring\n", c->id);
        break;
    default:
        sendTo(*c, MSG_ERROR, hdr.requestId, encodeError(400, "unknown message"));
        break;
    }
}

} // namespace ipc
} // namespace pti
