#pragma once
// ---------------------------------------------------------------------------
// ipc/protocol.h - fixed-length binary protocol between PrettyText and prettytext_srv.
//
// Frame: 16-byte header + payload. All integers little-endian, packed.
// Strings are length-prefixed: uint32 byte length + bytes (no NUL).
//   - query text / filter strings : UTF-8
//   - result paths               : UTF-16LE (uint32 wchar count + bytes)
// ---------------------------------------------------------------------------
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Relative includes keep this header usable from the GUI project as well
// (it is the single definition of the wire format for both sides).
#include "../common.h"
#include "../usn.h"

namespace pti {
namespace ipc {

// ---------------------------------------------------------------------------
// Side-by-side instances
// ---------------------------------------------------------------------------
// Two PrettyText builds may run at once (the installed one and a developer build). They must not
// share a pipe, the per-user singleton mutex or the database directory, so every
// instance-derived name carries a suffix derived from the directory the *executable* lives in.
// The installer's own layout (%LOCALAPPDATA%\PrettyText) keeps the historical names, so an
// existing installation and its index stay untouched; any other directory gets ".px<hash>".
inline bool samePathNoCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= L'A' && ca <= L'Z') ca = (wchar_t)(ca - L'A' + L'a');
        if (cb >= L'A' && cb <= L'Z') cb = (wchar_t)(cb - L'A' + L'a');
        if (ca != cb) return false;
    }
    return true;
}

inline std::wstring executableDir() {
    wchar_t path[MAX_PATH] = { 0 };
    const DWORD n = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring p = (n && n < MAX_PATH) ? std::wstring(path, n) : std::wstring();
    const size_t sep = p.find_last_of(L"\\/");
    if (sep != std::wstring::npos) p.resize(sep);
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return p;
}

// "" for the installed layout, ".px<8 hex>" (FNV-1a of the executable directory) otherwise.
inline std::wstring instanceSuffix() {
    const std::wstring dir = executableDir();
    // The installer's layout (install/prettytext_install.nsi: InstallDir $LOCALAPPDATA\PrettyText)
    // keeps the historical names. It is matched on the path tail and not through
    // %LOCALAPPDATA%: an elevated service may run under another profile, and both sides must
    // still arrive at the same suffix.
    static const std::wstring kInstalledTail = L"\\AppData\\Local\\PrettyText";
    if (dir.size() >= kInstalledTail.size() &&
        samePathNoCase(dir.substr(dir.size() - kInstalledTail.size()), kInstalledTail))
        return std::wstring();
    u32 h = 2166136261u;
    for (wchar_t c : dir) {
        u32 lo = (u32)(c & 0xFF);
        u32 hi = (u32)((c >> 8) & 0xFF);
        if (lo >= 'A' && lo <= 'Z') lo += 'a' - 'A';
        h = (h ^ lo) * 16777619u;
        h = (h ^ hi) * 16777619u;
    }
    static const wchar_t kHex[] = L"0123456789abcdef";
    wchar_t buf[12] = { L'.', L'p', L'x' };
    for (int i = 0; i < 8; ++i) buf[3 + i] = kHex[(h >> (28 - 4 * i)) & 0xF];
    buf[11] = 0;
    return buf;
}

// Base name of the pipe, and (with a "Local\\" prefix) of the singleton mutex:
// "PrettyTextSrv.<sid>" plus instanceSuffix().
inline std::wstring instanceName(const std::wstring& sid) {
    return L"PrettyTextSrv." + sid + instanceSuffix();
}

constexpr u32 kMagic    = 0x314C4345u;   // 'E','C','L','1'
constexpr u16 kProtoVer = 10;  // 10: two-channel protocol (message broadcast + USN data), no HELLO/foreground
constexpr u32 kMaxPayload = 64u << 20;   // 64 MiB sanity bound

// Message roles are split across two connections of one pipe:
//   connection 1 (message) : server -> GUI broadcast status only
//   connection 2 (data)    : GUI subscribes, server streams USN batches
// There is no HELLO handshake: the OS verifies the connecting process (image path),
// and each connection is told the current state when it is accepted.
enum MsgType : u16 {
    // server -> GUI (any channel): a volume finished (re)building, the GUI may reload it.
    // Broadcast to every connection; the change stream uses it to reload that volume.
    MSG_INDEX_READY    = 4,
    MSG_ERROR          = 16,
    // server -> GUI, one-way broadcast: the service's current state.
    // Payload [u64 generation][u32 ready]. `ready` = the service is not replacing a
    // generation file right now, so a client may map the database files (a mapped file
    // cannot be renamed over). The service re-broadcasts it whenever the state changes.
    MSG_INDEX_STATE_ACK = 21,
    // GUI -> server (data channel): subscribe to the USN stream. ACK payload
    // [u32 resyncMask] bits set for volumes whose position the GUI must reload.
    MSG_SUBSCRIBE            = 23,
    MSG_SUBSCRIBE_ACK        = 24,
    // server -> GUI (data channel): one USN batch. See encodeUsnBatch.
    MSG_USN_BATCH            = 25,
    // server -> GUI (data channel), one-way: the service has to rebuild a volume and needs
    // every client to close its connections and unmap the generations first. Payload
    // [u32 seconds] is how long the client should stay away before it retries. The service
    // accepts connections again as soon as the rebuild is published.
    MSG_MAINTENANCE          = 27,
    // GUI -> server (any channel), one-way: ask the service to exit gracefully, the same
    // way the stop marker file does (service.h kStopFileName). No payload and no reply;
    // the sender may close the connection as soon as the frame is written.
    MSG_SHUTDOWN             = 28,
    // Disk cleanup jobs. The service runs elevated; the GUI sends only category
    // ids and filters, never paths. CAPS/HELLO/JOB/CANCEL are request+reply pairs
    // correlated by FrameHeader::requestId; PROGRESS and DONE are one-way pushes
    // carrying the requestId of the JOB that produced them.
    MSG_CLEANUP_CAPS         = 32,  // empty -> [u32 supported][u32 protocol]
    MSG_CLEANUP_HELLO        = 33,  // [str sid][str profile] -> [str sid][str profile][u32 sameUser]
    MSG_CLEANUP_JOB          = 34,  // CleanupJobReq -> [u32 accepted][str error]
    MSG_CLEANUP_PROGRESS     = 35,  // server -> GUI, CleanupProgressWire
    MSG_CLEANUP_DONE         = 36,  // server -> GUI, CleanupDoneWire
    MSG_CLEANUP_CANCEL       = 37,  // [str jobId] -> [u32 found]
};

// Index state reported in MSG_INDEX_STATE_ACK.
enum ServerState : u32 { State_Indexing = 0, State_Ready = 1 };

#pragma pack(push, 1)
struct FrameHeader {
    u32 magic;
    u16 version;
    u16 type;
    u32 requestId;
    u32 payloadLen;
};
#pragma pack(pop)

// ---------------------------------------------------------------------------
// Byte buffer helpers
// ---------------------------------------------------------------------------
class Writer {
public:
    std::vector<u8> buf;
    void u32_(u32 v) { for (int i = 0; i < 4; ++i) buf.push_back((u8)(v >> (8 * i))); }
    void u64_(u64 v) { for (int i = 0; i < 8; ++i) buf.push_back((u8)(v >> (8 * i))); }
    void i64_(i64 v) { u64_((u64)v); }
    void bytes(const void* p, size_t n) {
        const u8* q = (const u8*)p;
        buf.insert(buf.end(), q, q + n);
    }
    void str(const std::string& s) { u32_((u32)s.size()); bytes(s.data(), s.size()); }
    void str16(const std::u16string& s) {
        u32_((u32)s.size());
        bytes(s.data(), s.size() * sizeof(char16_t));
    }
};

class Reader {
public:
    const u8* p;
    const u8* end;
    bool ok = true;
    Reader(const void* data, size_t n) : p((const u8*)data), end((const u8*)data + n) {}
    size_t remain() const { return (size_t)(end - p); }

    u32 u32_() {
        if (remain() < 4) { ok = false; return 0; }
        u32 v = 0; for (int i = 0; i < 4; ++i) v |= (u32)p[i] << (8 * i);
        p += 4; return v;
    }
    u64 u64_() {
        if (remain() < 8) { ok = false; return 0; }
        u64 v = 0; for (int i = 0; i < 8; ++i) v |= (u64)p[i] << (8 * i);
        p += 8; return v;
    }
    i64 i64_() { return (i64)u64_(); }
    bool bytes(void* dst, size_t n) {
        if (remain() < n) { ok = false; return false; }
        std::memcpy(dst, p, n); p += n; return true;
    }
    std::string str() {
        const u32 n = u32_();
        if (!ok || n > remain()) { ok = false; return {}; }
        std::string s((const char*)p, n); p += n; return s;
    }
    std::u16string str16() {
        const u32 n = u32_();
        if (!ok || (size_t)n * 2 > remain()) { ok = false; return {}; }
        std::u16string s((const char16_t*)p, n); p += (size_t)n * 2; return s;
    }
};

// ---------------------------------------------------------------------------
// Byte buffer helpers
// ---------------------------------------------------------------------------
// MSG_INDEX_STATE_ACK payload: [u64 generation][u32 ready]. Defined once, so the push on
// accept, the broadcast on a state change and the client's parser cannot drift apart (they
// did: the broadcast used to omit `ready`, which left every client stuck at "not ready").
inline std::vector<u8> encodeIndexState(u64 generation, u32 ready) {
    Writer w;
    w.u64_(generation);
    w.u32_(ready);
    return std::move(w.buf);
}

inline std::vector<u8> encodeIndexReady(u64 totalRecords, u32 elapsedMs) {
    Writer w;
    w.u64_(totalRecords);
    w.u32_(elapsedMs);
    return std::move(w.buf);
}

// ---------------------------------------------------------------------------
// USN change stream (the GUI owns its index and applies these itself)
// ---------------------------------------------------------------------------
struct SubVolume {
    u32 index = 0;       // database volume index
    u64 journalId = 0;
    i64 lastUsn = 0;     // position the GUI's copy already has
};
struct SubscribeReq {
    std::vector<SubVolume> volumes;
};

inline SubscribeReq decodeSubscribe(const u8* d, size_t n) {
    Reader r(d, n);
    SubscribeReq q;
    const u32 count = r.u32_();
    for (u32 i = 0; i < count && r.ok; ++i) {
        SubVolume v;
        v.index     = r.u32_();
        v.journalId = r.u64_();
        v.lastUsn   = r.i64_();
        q.volumes.push_back(v);
    }
    return q;
}
inline std::vector<u8> encodeSubscribe(const SubscribeReq& q) {
    Writer w;
    w.u32_((u32)q.volumes.size());
    for (const auto& v : q.volumes) {
        w.u32_(v.index);
        w.u64_(v.journalId);
        w.i64_(v.lastUsn);
    }
    return std::move(w.buf);
}
// [u32 resyncMask]: bit N set = the GUI must reload the database for volume N.
inline std::vector<u8> encodeSubscribeAck(u32 resyncMask) {
    Writer w;
    w.u32_(resyncMask);
    return std::move(w.buf);
}
// [u32 seconds]: how long the client should stay away before it reconnects.
inline std::vector<u8> encodeMaintenance(u32 seconds) {
    Writer w;
    w.u32_(seconds);
    return std::move(w.buf);
}
inline u32 decodeMaintenance(const u8* d, size_t n) {
    Reader r(d, n);
    return r.u32_();
}
// [u32 volume][u32 count][{u64 frn}{u64 parentFrn}{i64 usn}{u32 reason}{u32 attrs}{str name}]
inline std::vector<u8> encodeUsnBatch(u32 volume, const usn::Change* ch, size_t count,
                                      u64 updateVersion = 0) {
    Writer w;
    w.u64_(updateVersion);                  // must match the header after the batch
    w.u32_(volume);
    w.u32_((u32)count);
    for (size_t i = 0; i < count; ++i) {
        w.u64_(ch[i].frn);
        w.u64_(ch[i].parentFrn);
        w.i64_(ch[i].usn);
        w.u32_(ch[i].reason);
        w.u32_(ch[i].attrs);
        w.u32_(ch[i].recId);          // mmf: new version's RecId (INVALID if unknown)
        w.u32_(ch[i].prevRecId);      // mmf: superseded RecId (INVALID if none)
        w.str(ch[i].name);
    }
    return std::move(w.buf);
}

// Decoded MSG_USN_BATCH. Lives here so the layout above has exactly one definition.
struct UsnBatch {
    u64                           updateVersion = 0;
    u32                           volume = 0;
    std::vector<usn::Change>      changes;
};

inline UsnBatch decodeUsnBatch(const u8* d, size_t n) {
    Reader   r(d, n);
    UsnBatch b;
    b.updateVersion = r.u64_();
    b.volume        = r.u32_();
    const u32 cnt = r.u32_();
    b.changes.reserve(cnt);
    for (u32 i = 0; i < cnt && r.ok; ++i) {
        usn::Change ch;
        ch.frn       = r.u64_();
        ch.parentFrn = r.u64_();
        ch.usn       = r.i64_();
        ch.reason    = r.u32_();
        ch.attrs     = r.u32_();
        ch.recId     = r.u32_();
        ch.prevRecId = r.u32_();
        ch.name      = r.str();
        b.changes.push_back(std::move(ch));
    }
    return b;
}

// [u32 resyncMask]: bit N set = reload the database for volume N.
inline u32 decodeSubscribeAck(const u8* d, size_t n) {
    Reader r(d, n);
    return r.u32_();
}

inline std::vector<u8> encodeError(u32 code, const std::string& msg) {
    Writer w; w.u32_(code); w.str(msg); return std::move(w.buf);
}

// ---------------------------------------------------------------------------
// Disk cleanup wire messages
// ---------------------------------------------------------------------------
// Failure reason codes match cleanup::FailureReason in projects/CleanupShared
// (access_denied=0 ... recycle_unsupported=7).
enum class CleanupWireState : u32 { done = 0, partial = 1, failed = 2, skipped = 3 };

struct CleanupJobReq {
    std::string jobId;
    std::vector<std::string> categories;
    u64 minAgeMs = 0;
    u64 protectRecentMs = 15ULL * 60 * 1000;
};

inline CleanupJobReq decodeCleanupJob(const u8* d, size_t n) {
    Reader r(d, n);
    CleanupJobReq q;
    q.jobId = r.str();
    const u32 count = r.u32_();
    for (u32 i = 0; i < count && r.ok && i < 64; ++i) q.categories.push_back(r.str());
    q.minAgeMs        = r.u64_();
    q.protectRecentMs = r.u64_();
    if (!r.ok) q.jobId.clear();
    return q;
}

inline std::vector<u8> encodeCleanupJobReply(u32 accepted, const std::string& error) {
    Writer w;
    w.u32_(accepted);
    w.str(error);
    return std::move(w.buf);
}

inline std::vector<u8> encodeCleanupCaps(u32 supported, u32 protocol) {
    Writer w;
    w.u32_(supported);
    w.u32_(protocol);
    return std::move(w.buf);
}

inline bool decodeCleanupHello(const u8* d, size_t n, std::string& sid, std::string& profile) {
    Reader r(d, n);
    sid     = r.str();
    profile = r.str();
    return r.ok;
}

inline std::vector<u8> encodeCleanupHelloReply(const std::string& sid, const std::string& profile,
                                               u32 sameUser) {
    Writer w;
    w.str(sid);
    w.str(profile);
    w.u32_(sameUser);
    return std::move(w.buf);
}

inline std::vector<u8> encodeCleanupFound(u32 found) {
    Writer w;
    w.u32_(found);
    return std::move(w.buf);
}

inline std::string decodeCleanupSingleId(const u8* d, size_t n) {
    Reader r(d, n);
    return r.str();
}

struct CleanupProgressWire {
    std::string jobId;
    std::string categoryId;
    u32 phase = 0;         // 0 measure, 1 delete
    u64 filesDone = 0;
    u64 filesTotal = 0;
    u64 bytesDone = 0;
    u64 bytesTotal = 0;
    std::string currentPath;
    u64 elapsedMs = 0;
};

inline std::vector<u8> encodeCleanupProgress(const CleanupProgressWire& p) {
    Writer w;
    w.str(p.jobId);
    w.str(p.categoryId);
    w.u32_(p.phase);
    w.u64_(p.filesDone);
    w.u64_(p.filesTotal);
    w.u64_(p.bytesDone);
    w.u64_(p.bytesTotal);
    w.str(p.currentPath);
    w.u64_(p.elapsedMs);
    return std::move(w.buf);
}

inline CleanupProgressWire decodeCleanupProgress(const u8* d, size_t n) {
    Reader r(d, n);
    CleanupProgressWire p;
    p.jobId       = r.str();
    p.categoryId  = r.str();
    p.phase       = r.u32_();
    p.filesDone   = r.u64_();
    p.filesTotal  = r.u64_();
    p.bytesDone   = r.u64_();
    p.bytesTotal  = r.u64_();
    p.currentPath = r.str();
    p.elapsedMs   = r.u64_();
    return p;
}

struct CleanupFailureWire {
    std::string path;
    std::string categoryId;
    u32 reason    = 0;
    u32 retryable = 0;
};

struct CleanupCategoryWire {
    std::string id;
    u32 state = 0;  // CleanupWireState
    u64 measuredBytes = 0;
    u64 deletedBytes  = 0;
    u64 deletedFiles  = 0;
    u64 failedFiles   = 0;
    u64 failedBytes   = 0;
    u64 accessDenied  = 0;
    u64 inUse         = 0;
    u64 pathTooLong   = 0;
    u64 recent        = 0;
    u64 other         = 0;
};

struct CleanupDoneWire {
    std::string jobId;
    u32 ok       = 0;
    u32 canceled = 0;
    std::string error;
    u64 freedBytes    = 0;
    u64 deletedFiles  = 0;
    u64 failedFiles   = 0;
    u32 failuresTruncated = 0;
    std::vector<CleanupFailureWire> failures;
    std::vector<CleanupCategoryWire> categories;
};

inline std::vector<u8> encodeCleanupDone(const CleanupDoneWire& w) {
    Writer out;
    out.str(w.jobId);
    out.u32_(w.ok);
    out.u32_(w.canceled);
    out.str(w.error);
    out.u64_(w.freedBytes);
    out.u64_(w.deletedFiles);
    out.u64_(w.failedFiles);
    out.u32_(w.failuresTruncated);
    out.u32_((u32)w.failures.size());
    for (const CleanupFailureWire& f : w.failures) {
        out.str(f.path);
        out.str(f.categoryId);
        out.u32_(f.reason);
        out.u32_(f.retryable);
    }
    out.u32_((u32)w.categories.size());
    for (const CleanupCategoryWire& c : w.categories) {
        out.str(c.id);
        out.u32_(c.state);
        out.u64_(c.measuredBytes);
        out.u64_(c.deletedBytes);
        out.u64_(c.deletedFiles);
        out.u64_(c.failedFiles);
        out.u64_(c.failedBytes);
        out.u64_(c.accessDenied);
        out.u64_(c.inUse);
        out.u64_(c.pathTooLong);
        out.u64_(c.recent);
        out.u64_(c.other);
    }
    return std::move(out.buf);
}

inline CleanupDoneWire decodeCleanupDone(const u8* d, size_t n) {
    Reader r(d, n);
    CleanupDoneWire w;
    w.jobId              = r.str();
    w.ok                 = r.u32_();
    w.canceled           = r.u32_();
    w.error              = r.str();
    w.freedBytes         = r.u64_();
    w.deletedFiles       = r.u64_();
    w.failedFiles        = r.u64_();
    w.failuresTruncated  = r.u32_();
    const u32 failureCount = r.u32_();
    for (u32 i = 0; i < failureCount && r.ok && i < 1000; ++i) {
        CleanupFailureWire f;
        f.path       = r.str();
        f.categoryId = r.str();
        f.reason     = r.u32_();
        f.retryable  = r.u32_();
        w.failures.push_back(std::move(f));
    }
    const u32 categoryCount = r.u32_();
    for (u32 i = 0; i < categoryCount && r.ok && i < 64; ++i) {
        CleanupCategoryWire c;
        c.id            = r.str();
        c.state         = r.u32_();
        c.measuredBytes = r.u64_();
        c.deletedBytes  = r.u64_();
        c.deletedFiles  = r.u64_();
        c.failedFiles   = r.u64_();
        c.failedBytes   = r.u64_();
        c.accessDenied  = r.u64_();
        c.inUse         = r.u64_();
        c.pathTooLong   = r.u64_();
        c.recent        = r.u64_();
        c.other         = r.u64_();
        w.categories.push_back(std::move(c));
    }
    return w;
}

// ---------------------------------------------------------------------------
// Framed I/O on a HANDLE (blocking pipe)
// ---------------------------------------------------------------------------
inline bool writeAll(HANDLE h, const void* data, size_t n) {
    const u8* p = (const u8*)data;
    while (n > 0) {
        DWORD wrote = 0;
        DWORD want = (DWORD)((n > (1u << 20)) ? (1u << 20) : n);
        if (!::WriteFile(h, p, want, &wrote, nullptr) || wrote == 0) return false;
        p += wrote; n -= wrote;
    }
    return true;
}

inline bool readAll(HANDLE h, void* data, size_t n) {
    u8* p = (u8*)data;
    while (n > 0) {
        DWORD got = 0;
        DWORD want = (DWORD)((n > (1u << 20)) ? (1u << 20) : n);
        if (!::ReadFile(h, p, want, &got, nullptr) || got == 0) return false;
        p += got; n -= got;
    }
    return true;
}

inline bool writeFrame(HANDLE h, u16 type, u32 requestId, const void* payload, u32 len) {
    FrameHeader hdr{ kMagic, kProtoVer, type, requestId, len };
    if (!writeAll(h, &hdr, sizeof(hdr))) return false;
    if (len && !writeAll(h, payload, len)) return false;
    return true;
}

inline bool readFrame(HANDLE h, FrameHeader& hdr, std::vector<u8>& payload) {
    if (!readAll(h, &hdr, sizeof(hdr))) return false;
    if (hdr.magic != kMagic || hdr.version != kProtoVer) return false;
    if (hdr.payloadLen > kMaxPayload) return false;
    payload.resize(hdr.payloadLen);
    if (hdr.payloadLen && !readAll(h, payload.data(), hdr.payloadLen)) return false;
    return true;
}

} // namespace ipc
} // namespace pti
