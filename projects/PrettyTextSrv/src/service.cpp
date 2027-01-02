// ---------------------------------------------------------------------------
// service.cpp - the resident file-index service (see service.h for the contract).
//
// Threading:
//   main thread   : starts the pipe server and the worker, then runs the idle loop
//                   (phase fan-out, stop-marker check) until shutdown.
//   worker thread : loads/builds one generation per volume, then becomes the index writer: it
//                   consumes the reader's change batches, applies them and commits the
//                   per-volume checkpoint (usn_design.md §9). Long work (a rebuild, which asks
//                   the clients to release the generation) lives here, never on the reader.
//   reader thread : one thread owning every volume's journal handle, its single pending
//                   FSCTL_READ_USN_JOURNAL, its event and its read buffer; it waits on all of
//                   them with WaitForMultipleObjects (see usn_reader.h).
//   pipe threads  : one accept loop + one thread per GUI connection (PipeServer).
//
// Volumes: all NTFS fixed/removable volumes are indexed by default, one generation
// file per volume (`<db dir>\prettytext_srv.<serial>.db`). A volume is identified on the wire
// by its serial number, so `MSG_USN_BATCH.volume` and SUBSCRIBE are unambiguous and the
// client does not depend on enumeration order.
//
// The only shared state is a handful of atomics (phase/records/generation, the
// per-volume update versions) and the EVCM1 mappings, whose publish protocol is lock
// free for readers.
// ---------------------------------------------------------------------------
#include "service.h"

#include <windows.h>

#include <sddl.h>   // ConvertSidToStringSidW (must come after <windows.h>)

#include <algorithm>
#include <atomic>
#include <cstdlib>   // getenv (diagnostic switches)
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <unordered_set>
#include <unordered_map>
#include <vector>

#include "ipc/pipe_server.h"
#include "mmf/mmf_apply.h"
#include "mmf/mmf_build.h"
#include "mmf/mmf_store.h"
#include "usn.h"
#include "usn_reader.h"
#include "mft.h"
#include "checkpoint.h"
#include "internal_file.h"

namespace pti {
namespace {
std::vector<InternalFileId> internalHandles;

bool fileId(HANDLE handle, InternalFileId& out) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(handle, &info)) return false;
    out.serial = info.dwVolumeSerialNumber;
    // The 64-bit file id of NTFS *is* the full file reference: sequence number in the high 16
    // bits, record number below - exactly the layout of a USN record's fileReferenceNumber. That
    // is why isInternalFile() compares both sides unmasked.
    out.frn = (u64(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    return true;
}


// ---------------------------------------------------------------------------
// Phase reported to the GUI (MSG_INDEX_STATE_ACK / MSG_INDEX_READY fan-out).
// ---------------------------------------------------------------------------
enum class Phase { Starting, Building, Ready, Failed, Stopping };

const char* phaseName(Phase p) {
    switch (p) {
    case Phase::Starting: return "starting";
    case Phase::Building: return "building";
    case Phase::Ready:    return "ready";
    case Phase::Failed:   return "failed";
    case Phase::Stopping: return "stopping";
    }
    return "?";
}

// ---------------------------------------------------------------------------
// Journal pipeline (see usn_design.md): the reader thread keeps one request pending per volume
// and hands parsed batches to this thread through a bounded queue, so a change is applied as
// soon as it happens and a full queue pauses reading instead of growing without bound.
// The writer blocks up to this long on the queue; that only bounds how fast a stop request and a
// deferred rebuild are noticed, an idle volume costs nothing.
constexpr DWORD     kWriterPollMs   = 200;
// A volume whose journal cannot be continued has to be rescanned. Retries are spaced out: the
// device may simply be gone (removed, or a driver hiccup).
constexpr ULONGLONG kRebuildRetryMs = 30000;

// ---------------------------------------------------------------------------
// Small path / token / volume helpers
// ---------------------------------------------------------------------------
std::wstring trimTrailingSlash(std::wstring p) {
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return p;
}

// ASCII case-insensitive compare of two NTFS file-system names ("NTFS" / "ntfs").
bool sameText(const wchar_t* a, const wchar_t* b) {
    for (;; ++a, ++b) {
        wchar_t ca = *a;
        wchar_t cb = *b;
        if (ca >= L'a' && ca <= L'z') ca = (wchar_t)(ca - 32);
        if (cb >= L'a' && cb <= L'z') cb = (wchar_t)(cb - 32);
        if (ca != cb) return false;
        if (!ca) return true;
    }
}

struct VolumeRef {
    std::wstring device;    // \\.\C:
    std::string  label;     // C:
    u32          serial = 0;
};

// Every NTFS volume the process can see. Order is drive-letter order, but the wire
// protocol keys on the serial, so the order is not part of the contract.
std::vector<VolumeRef> listNtfsVolumes() {
    std::vector<VolumeRef> out;
    const DWORD            mask = ::GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        const wchar_t letter = (wchar_t)(L'A' + i);
        std::wstring  root;
        root += letter;
        root += L":\\";
        const UINT type = ::GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;

        wchar_t fs[64] = { 0 };
        DWORD   serial = 0;
        if (!::GetVolumeInformationW(root.c_str(), nullptr, 0, &serial, nullptr, nullptr, fs, 64))
            continue;
        if (!sameText(fs, L"NTFS")) continue;

        VolumeRef v;
        v.device = std::wstring(L"\\\\.\\") + letter + L":";
        v.label  = std::string(1, (char)letter) + ':';
        v.serial = serial;
        out.push_back(std::move(v));
    }
    return out;
}

// <db dir>\prettytext_srv.<serial><ext>
std::wstring volumeFileFor(const std::wstring& dbDir, u32 serial, const wchar_t* ext) {
    wchar_t hex[16] = { 0 };
    ::swprintf(hex, 16, L"%08x", serial);
    return dbDir + L"\\prettytext_srv." + hex + ext;
}

// Where the journal tail stands for one volume: the journal it belongs to and the usn up
// to which its events have been applied. Persisted next to the generation so a restart can
// replay what happened while the service was down.

bool loadUsnMark(const std::wstring& path, UsnMark& out) {
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    UsnMark     mark{};
    DWORD       got = 0;
    const bool  ok  = ::ReadFile(h, &mark, sizeof(mark), &got, nullptr) && got == sizeof(mark);
    ::CloseHandle(h);
    if (!ok) return false;
    out = mark;
    return true;
}

bool saveUsnMark(const std::wstring& path, const UsnMark& mark) {
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD      wrote = 0;
    const bool ok    = ::WriteFile(h, &mark, sizeof(mark), &wrote, nullptr) &&
                    wrote == sizeof(mark) && ::FlushFileBuffers(h);
    ::CloseHandle(h);
    return ok;
}

std::wstring currentUserSid() {
    HANDLE tok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok)) return L"user";
    DWORD len = 0;
    ::GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
    std::vector<u8> buf(len);
    const bool ok = len && ::GetTokenInformation(tok, TokenUser, buf.data(), len, &len);
    ::CloseHandle(tok);
    if (!ok) return L"user";
    LPWSTR s = nullptr;
    if (!::ConvertSidToStringSidW(((TOKEN_USER*)buf.data())->User.Sid, &s)) return L"user";
    std::wstring out = s;
    ::LocalFree(s);
    return out;
}

std::wstring moduleDir() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = ::GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
        if (n == 0) return {};
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    const size_t s = path.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? std::wstring() : path.substr(0, s);
}

// Name stored in a row (UTF-8, no path).
std::string rowName(const mmf::Store& store, const mmf::Record& r) {
    return std::string(store.name(r), r.nameLen);
}

// USN reason bits as short words, for the diagnostic change lines ("create|close" reads much
// faster than 0x80000100 when hunting a lost file).
std::string reasonText(u32 reason) {
    std::string out;
    auto add = [&](u32 bit, const char* name) {
        if (!(reason & bit)) return;
        if (!out.empty()) out += '|';
        out += name;
    };
    add(usn::REASON_FILE_CREATE, "create");
    add(usn::REASON_FILE_DELETE, "delete");
    add(usn::REASON_RENAME_OLD_NAME, "rename-old");
    add(usn::REASON_RENAME_NEW_NAME, "rename-new");
    add(usn::REASON_HARD_LINK, "hardlink");
    add(usn::REASON_DATA_OVERWRITE, "write");
    add(usn::REASON_DATA_EXTEND, "extend");
    add(usn::REASON_DATA_TRUNCATE, "truncate");
    add(usn::REASON_BASIC_INFO, "basic-info");
    add(usn::REASON_CLOSE, "close");
    return out.empty() ? std::string("other") : out;
}

// True when the environment asks for *every* journal change of every batch in the log
// (PRETTYTEXT_SRV_LOG_CHANGES_ALL=1). Read once: it only changes between runs.
bool logEveryChange() {
    static const bool on = [] {
        const char* v = std::getenv("PRETTYTEXT_SRV_LOG_CHANGES_ALL");
        return v && v[0] != '\0' && v[0] != '0';
    }();
    return on;
}

// The per-change diagnostics (batch entry dump, early-return dump, skipped deletes, filtered
// creates) are limited to one volume while investigating: everything else is not logged, so the
// log stays readable on a machine with several indexed volumes. Set to "" to log every volume,
// or to another label ("C:") to switch.
constexpr const char* kDiagVolume = "D:";
inline bool diagVolume(const std::string& label) {
    return !kDiagVolume[0] || label == kDiagVolume;
}

// Path of a link, usable for rows that are already tombstoned too: such a row has no path of
// its own (fullPath drops it), so its directory plus the stored name is the best we can say.
std::string linkPath(const mmf::Store& store, mmf::RecId id) {
    const mmf::Record* r = store.record(id);
    if (!r) return std::string();
    std::string path = store.fullPath(id);
    if (!path.empty()) return path;
    const mmf::RecId parent = store.resolveLive(r->parent);
    if (parent != mmf::INVALID_REC) {
        path = store.fullPath(parent);
        if (!path.empty()) path += '\\';
    }
    path.append(store.name(*r), r->nameLen);
    return path;
}

// ---------------------------------------------------------------------------
// Batch summary
// ---------------------------------------------------------------------------
// A busy volume produces a batch every few hundred ms, so one line per batch is a flood. The
// counters accumulate until a line is printed (nothing is lost) and a line appears on the
// heartbeat, or right away when an anomaly shows up that the previous line did not have.
struct BatchTotals {
    u64 batches = 0;
    u64 events = 0;
    u64 appended = 0;
    u64 versioned = 0;
    u64 tombstoned = 0;
    u64 updated = 0;
    u64 ignored = 0;
    u64 skippedLink = 0;
    u64 unreadable = 0;
    u64 unresolvedParent = 0;
    u64 changeLines = 0;    // lines the per-change log printed (--console / --log-changes)
    u64 changeEvents = 0;   // events it could have printed
    bool anomaly() const {
        return ignored || skippedLink || unreadable || unresolvedParent;
    }
};

constexpr DWORD kBatchSummaryMs = 30000;   // heartbeat when nothing needs attention

// ---------------------------------------------------------------------------
// Service
// ---------------------------------------------------------------------------
class Service {
public:
    ~Service();

    int run(const std::wstring& dbDir, bool allowAnyClient, bool logChanges);

private:
    // One indexed volume: its generation file, the writer side of it and the journal
    // position we are standing on.
    struct Volume {
        VolumeRef        ref;
        std::wstring     dbPath;
        std::wstring     usnPath;              // journal mark (journalId + usn)
        mmf::Store       store;
        mmf::Applier     applier;
        // Journal identity and position as of this thread's last query. The handle itself belongs
        // to the reader thread; `nextUsn` is the position the generation reflects (the committed
        // checkpoint, as opposed to the reader's own cursor).
        usn::JournalData journal{};
        bool             haveJournal    = false;
        i64              nextUsn        = 0;
        // True while the reader is tailing this volume (cleared when it reports the volume gone).
        bool             readerAttached = false;
        // MFT reader, used only to fill in size/mtime (the journal does not carry them). Kept open
        // across batches - reopening the raw volume and re-parsing its $MFT runs per batch was the
        // hot path; dropped after a failed read so a removed/re-plugged device re-opens itself.
        std::unique_ptr<NtfsVolume> mft;
        bool             failedBatch = false;
        u64              retryAfterMs = 0;
        bool             ready   = false;      // generation file usable
        bool             needsPublish = false; // built into .building, waiting for the others
        bool             needsAttach  = false; // published, not mapped yet
        // This volume's generation file is about to be renamed over (startup publish, rebuild or
        // a retry of one). Clients only map the files while no volume has this set: a mapped
        // file cannot be replaced, and that is what used to leave a volume unindexed forever.
        bool             pendingReplace = false;
        // Failed attempts to replace that file (see kMaxReplaceFails).
        u32              replaceFails = 0;
        // Batch counters since the last printed summary, and when that line was printed.
        BatchTotals      totals;
        ULONGLONG        summaryTick = 0;
        bool             summaryAnomaly = false;
    };

    bool  prepare(const std::wstring& dbDir);
    int   idleLoop();
    void  workerMain();
    bool  initVolume(Volume& v, std::string& err);
    bool  attachVolume(Volume& v, std::string& err);
    // Opens the volume, reads its journal state and closes it again: the long-lived handle is
    // owned by the reader thread, this thread only needs the position for its own bookkeeping.
    bool  openJournal(Volume& v);
    bool  saveUsn(Volume& v, bool dirty = false);
    bool  catchUpVolume(Volume& v, std::string& err);
    bool  rebuildFailedVolume(Volume& v, std::string& err);
    // Journal pipeline: the reader runs on its own thread, the writer side runs on this one.
    bool  startReader(std::string& err);
    void  attachReader(Volume& v);
    void  writerLoop();
    void  applyBatchItem(Volume& v, usn::Batch& batch);
    void  handleVolumeEvent(const usn::VolumeEvent& ev);
    void  volumeLost(Volume& v, const char* why);
    void  attemptRebuild(Volume& v);
    Volume* findVolume(u32 serial);
    void  filterInternalChanges(Volume& v, std::vector<usn::Change>& changes);
    // Identity of every file the service owns (log, databases, checkpoints, markers).
    std::vector<InternalFileId> internalIds(const std::string& label) const;
    // Tombstones rows that the old internal-file filter let into the generation (see
    // filterInternalChanges): the service's own files must not show up in the index.
    void  dropInternalRows(Volume& v);
    bool  applyBatch(Volume& v, const std::vector<usn::Change>& changes);
    // One batch's working set: the rows the records produced, the rename-old entries of the batch
    // and the MFT records read for size/mtime (one per record number).
    struct BatchContext {
        explicit BatchContext(Volume& volume) : v(volume) {}
        Volume&     v;
        // record number -> (parent, name) the journal says is going away
        std::unordered_map<u64, std::pair<u64, std::string>> oldNames;
        std::unordered_map<u64, MftEntry>                    meta;   // size/mtime only
        std::unordered_set<u64>                              metaRead;
        mmf::ApplyStats                                      stats;
        std::vector<usn::Change>                             out;
        std::string                                          err;
        const MftEntry* metadata(u64 frn);
    };
    bool applyChange(BatchContext& ctx, const usn::Change& change);
    void  logBatchSummary(Volume& v);
    size_t logBatchChanges(Volume& v, const std::vector<usn::Change>& events);
    void  refreshState();
    void  closeVolumes();
    void  shutdown();
    // MSG_SHUTDOWN from the GUI (pipe thread): flag the request and wake the idle loop,
    // which then leaves through the same path as the stop marker file.
    void  requestShutdown();

    ipc::PipeServer::State state() const {
        ipc::PipeServer::State s;
        s.records    = records_.load();
        s.volumes    = volumes_.load();
        s.generation = generation_.load();
        {
            std::lock_guard<std::mutex> lk(verMtx_);
            s.vol = versions_;
        }
        return s;
    }

    std::wstring dbDir_;
    std::wstring stopPath_;
    // --log-changes (implied by --console): one log line per applied file change.
    bool         logChanges_ = false;


    HANDLE single_ = nullptr;       // one service instance per user/session
    HANDLE wake_   = nullptr;       // worker -> main thread phase change

    ipc::PipeServer        server_;
    std::vector<std::unique_ptr<Volume>> vols_;
    // Bounded reader -> writer hand-off (usn_design.md §9.1). Declared before the reader, which
    // holds a reference to it.
    usn::ChangeQueue       queue_;
    usn::Reader            reader_{queue_};
    std::thread            worker_;

    std::atomic<bool>  stop_{ false };
    std::atomic<bool>  shutdownRequested_{ false };
    std::atomic<bool>  shutdownDone_{ false };
    std::atomic<Phase> phase_{ Phase::Starting };
    std::atomic<u64>   records_{ 0 };
    std::atomic<u32>   volumes_{ 0 };
    std::atomic<u64>   generation_{ 0 };
    std::atomic<u64>   appended_{ 0 };
    std::atomic<u32>   buildMs_{ 0 };

    // Per-volume published versions, read by the pipe threads (SUBSCRIBE compares them
    // with what the client already has).
    mutable std::mutex                       verMtx_;
    std::vector<ipc::PipeServer::VolumeState> versions_;
};

Service::~Service() { shutdown(); }

bool Service::prepare(const std::wstring& dbDir) {
    dbDir_ = trimTrailingSlash(dbDir);
    if (dbDir_.empty()) {
        logErr("[svc] no database directory given\n");
        return false;
    }
    stopPath_  = dbDir_ + L"\\" + kStopFileName;

    // One writer per user session and per instance: a second service of the *same* build would
    // open the same mappings for appending and corrupt the publish order. Two side-by-side
    // builds (installed + developer) are different instances and may each have one.
    const std::wstring mutexName = L"Local\\" + ipc::instanceName(currentUserSid());
    single_ = ::CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!single_) {
        logErr("[svc] CreateMutex failed: %s\n", lastErrorText(::GetLastError()).c_str());
        return false;
    }
    if (::GetLastError() == ERROR_ALREADY_EXISTS) {
        logMsg("[svc] another prettytext_srv is already serving %ls\n", dbDir_.c_str());
        return false;
    }

    wake_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_) {
        logErr("[svc] CreateEvent failed: %s\n", lastErrorText(::GetLastError()).c_str());
        return false;
    }

    // The directory may not exist yet on the very first run.
    for (size_t i = 3; i <= dbDir_.size(); ++i) {
        if (i < dbDir_.size() && dbDir_[i] != L'\\' && dbDir_[i] != L'/') continue;
        ::CreateDirectoryW(dbDir_.substr(0, i).c_str(), nullptr);
    }

    // A stale marker from a previous run must not stop this one.
    ::DeleteFileW(stopPath_.c_str());

    return true;
}

int Service::run(const std::wstring& dbDir, bool allowAnyClient, bool logChanges) {
    if (!prepare(dbDir)) return 1;
    logChanges_    = logChanges;
  

    // Step 1: the pipe comes up before any index work, so a GUI can connect at any
    // time and immediately receive the current state (MSG_INDEX_STATE_ACK).
    server_.setStateProvider([this] { return state(); });
    server_.setShutdownRequestHandler([this] { requestShutdown(); });

    const std::wstring expectedClient = moduleDir() + L"\\" + kClientExeName;
    server_.setExpectedClientPath(expectedClient);
    server_.setAllowAnyClient(allowAnyClient);
    if (allowAnyClient) {
        logMsg("[svc] DEBUG: any client may connect (no image-path/token/single-client "
               "checks)\n");
    } else if (::GetFileAttributesW(expectedClient.c_str()) == INVALID_FILE_ATTRIBUTES) {
        logErr("[svc] allowed client %ls does not exist; no GUI can connect\n",
               expectedClient.c_str());
    } else {
        logMsg("[svc] allowed client: %ls (one process at a time)\n", expectedClient.c_str());
    }
    std::string err;
    const std::wstring pipeName = ipc::instanceName(currentUserSid());
    if (!server_.start(pipeName, err)) {
        logErr("[svc] pipe start failed: %s\n", err.c_str());
        return 1;
    }
    logMsg("[svc] db dir=%ls pipe=\\\\.\\pipe\\%ls\n", dbDir_.c_str(), pipeName.c_str());

    // Step 2: the worker loads/builds one generation per volume, then keeps them live.
    phase_.store(Phase::Building);
    worker_ = std::thread(&Service::workerMain, this);

    // Step 3: the main thread only handles idle work from here on.
    const int rc = idleLoop();
    shutdown();
    return rc;
}

int Service::idleLoop() {
    Phase last      = Phase::Starting;
    bool  readySent = false;
    int   rc        = 0;

    for (;;) {
        ::WaitForSingleObject(wake_, 200);

        const Phase now = phase_.load();
        if (now != last) {
            last = now;
            logMsg("[svc] phase: %s\n", phaseName(now));
            server_.broadcast(ipc::MSG_INDEX_STATE_ACK, 0, server_.statePayload());
            if (now == Phase::Ready && !readySent) {
                readySent = true;
                server_.broadcast(ipc::MSG_INDEX_READY, 0,
                                  ipc::encodeIndexReady(records_.load(), buildMs_.load()));
            }
            if (now == Phase::Failed) rc = 2;
        }

        // Stop marker: the documented way for an unelevated installer/script to ask
        // the elevated service to exit.
        if (::GetFileAttributesW(stopPath_.c_str()) != INVALID_FILE_ATTRIBUTES) {
            ::DeleteFileW(stopPath_.c_str());
            logMsg("[svc] shutdown requested by %ls\n", stopPath_.c_str());
            break;
        }

        // MSG_SHUTDOWN from the GUI's Help menu: same graceful exit, no file involved.
        if (shutdownRequested_.load()) {
            logMsg("[svc] shutdown requested over the pipe\n");
            break;
        }
    }
    return rc;
}

void Service::requestShutdown() {
    shutdownRequested_.store(true);
    if (wake_) ::SetEvent(wake_);
}

void Service::workerMain() {
    const u64   startTick = ::GetTickCount64();
    std::string err;

    const std::vector<VolumeRef> refs = listNtfsVolumes();
    if (refs.empty()) {
        logErr("[svc] no NTFS volume to index\n");
        phase_.store(Phase::Failed);
        ::SetEvent(wake_);
        return;
    }
   
    for (const auto& r : refs) {
        auto v    = std::make_unique<Volume>();
        v->ref    = r;
        v->dbPath = volumeFileFor(dbDir_, r.serial, L".db");
        v->usnPath = volumeFileFor(dbDir_, r.serial, L".usn");
        vols_.push_back(std::move(v));
    }

    u32 readyCount = 0;
    for (auto& v : vols_) {
        if (initVolume(*v, err)) {
            if (v->ready) ++readyCount;
        } else {
            logErr("[svc] %s: %s\n", v->ref.label.c_str(), err.c_str());
            err.clear();
        }
    }

    // Every volume is built: publish the fresh generations now, one rename each, back to back.
    for (auto& v : vols_) {
        if (!v->needsPublish) continue;
        v->needsPublish = false;
        std::string e2;
        if (!mmf::publishGeneration(v->dbPath, e2)) {
            logErr("[svc] %s: %s\n", v->ref.label.c_str(), e2.c_str());
            // The generation is replaced by a rename, which Windows refuses while any process
            // still maps the old file - normally the GUI from the previous run. Only
            // rebuildFailedVolume() asks the clients to unmap first (MSG_MAINTENANCE), so hand
            // the volume to that retry loop instead of leaving it unindexed (and untailed) for
            // the lifetime of this process.
            v->failedBatch = true;
            v->retryAfterMs = 0;      // writerLoop() retries on its next pass
            // pendingReplace stays set until a publish succeeds.
            continue;
        }
        v->pendingReplace = false;
        v->needsAttach = true;
    }
    for (auto& v : vols_) {
        if (!v->needsAttach) continue;
        v->needsAttach = false;
        if (attachVolume(*v, err)) {
            ++readyCount;
        } else {
            logErr("[svc] %s: %s\n", v->ref.label.c_str(), err.c_str());
            err.clear();
        }
    }
    // Do not announce ready while startup replay is still pending. Capture an end
    // position per volume so a continuously busy journal cannot starve startup.
    readyCount = 0;
    for (auto& v : vols_) {
        if (!v->ready) continue;
        if (!catchUpVolume(*v, err)) {
            logErr("[svc] %s: startup replay failed: %s\n", v->ref.label.c_str(), err.c_str());
            v->ready = false;
            v->failedBatch = true;
            if (!::DeleteFileW(v->usnPath.c_str()) && ::GetLastError() != ERROR_FILE_NOT_FOUND)
                logErr("[svc] %s: could not invalidate checkpoint\n", v->ref.label.c_str());
            err.clear();
        } else ++readyCount;
    }
    if (readyCount == 0) {
        logErr("[svc] every volume failed to initialise\n");
        phase_.store(Phase::Failed);
        ::SetEvent(wake_);
        return;
    }

    buildMs_.store((u32)(::GetTickCount64() - startTick));
    // refreshState() also publishes the ready flag (see below): it must not be forced here, the
    // flag is false while any volume is still waiting for its generation to be replaced.
    refreshState();
    phase_.store(Phase::Ready);
    ::SetEvent(wake_);
    logMsg("[svc] index ready: %llu records over %u volume(s) (%llu ms)\n",
           (unsigned long long)records_.load(), (unsigned)volumes_.load(),
           (unsigned long long)buildMs_.load());

    // The reader takes over every volume that has a journal and a usable generation; this
    // thread turns into the index writer from here on (usn_design.md §2.1).
    if (!startReader(err)) {
        logErr("[svc] %s\n", err.c_str());
        err.clear();
    }
    writerLoop();
    // Stop the producer before the index files are closed.
    reader_.stop();

    closeVolumes();
    logMsg("[svc] worker stopped (%llu record(s) appended)\n",
           (unsigned long long)appended_.load());
}

bool Service::initVolume(Volume& v, std::string& err) {
    // The journal comes first: whether a loaded generation is usable depends on how far
    // its events were applied before the service stopped.
    openJournal(v);

    bool loaded = false;
    if (::GetFileAttributesW(v.dbPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (v.store.openForAppend(v.dbPath, err)) {
            const std::string  verr = v.store.verify();
            const mmf::Header* h    = v.store.header();
            if (verr.empty() && h && h->serial == v.ref.serial) {
                dropInternalRows(v);
                if (!v.applier.attach(v.store, err)) {
                    v.store.close();
                    return false;
                }
                if (!v.store.flush(err))
                    logErr("[svc] %s: flush after attach failed: %s\n", v.ref.label.c_str(),
                           err.c_str());
                loaded = true;
                logMsg("[svc] %s: loaded %llu record(s)\n", v.ref.label.c_str(),
                       (unsigned long long)h->count);
            } else {
                if (!verr.empty())
                    logErr("[svc] %ls is inconsistent (%s); rebuilding\n", v.dbPath.c_str(),
                           verr.c_str());
                else if (!h || h->serial != v.ref.serial)
                    logErr("[svc] %ls belongs to another volume (serial %08x); rebuilding\n",
                           v.dbPath.c_str(), h ? h->serial : 0);
                v.store.close();
            }
        } else {
            logErr("[svc] cannot open %ls (%s); rebuilding\n", v.dbPath.c_str(), err.c_str());
        }
        err.clear();
    }

    if (loaded) {
        if (!v.haveJournal) {
            // No journal: nothing to replay, the generation stays read-only.
            v.ready = true;
            return true;
        }
        UsnMark mark{};
        const bool haveMark = loadUsnMark(v.usnPath, mark);
        if (haveMark && validUsnMark(mark, v.store.header()->generation, v.ref.serial, v.journal)) {
            // Replay everything that happened while the service was down.
            v.nextUsn = mark.usn;
            logMsg("[svc] %s: replaying the journal from usn %lld (service was down)\n",
                   v.ref.label.c_str(), (long long)v.nextUsn);
        } else if (haveMark) {
            // The saved position is outside the journal's window (wrapped or reset): the gap
            // cannot be replayed, so the volume has to be rescanned.
            logErr("[svc] %s: journal window lost (saved usn %lld, journal %lld..%lld id %08llx);"
                   " rebuilding\n",
                   v.ref.label.c_str(), (long long)mark.usn, (long long)v.journal.firstUsn,
                   (long long)v.journal.nextUsn, (unsigned long long)mark.journalId);
            v.store.close();
            loaded = false;
        } else {
            // No mark (first start after this upgrade, or the mark was deleted): we cannot
            // know how far this generation was applied, so rescan instead of silently
            // hiding whatever happened while the service was down.
            logMsg("[svc] %s: no journal mark for %ls; rescanning\n", v.ref.label.c_str(),
                   v.dbPath.c_str());
            v.store.close();
            loaded = false;
        }
        if (loaded) {
            v.ready = true;
            return true;
        }
    }

    logMsg("[svc] %s: building %ls from %ls ...\n", v.ref.label.c_str(), v.dbPath.c_str(),
           v.ref.device.c_str());
    // Built into <db>.building: every volume is published together below, so a client that
    // starts in the middle never maps a half set of generation files (it would show one drive
    // only and never reload).
    const int rc = mmf::buildGeneration(v.ref.device, v.dbPath, /*publish=*/false);
    if (rc != 0) {
        err = "building the index failed (rc=" + std::to_string(rc) + ")";
        return false;
    }
    v.needsPublish = true;
    v.pendingReplace = true;
    return true;
}

bool Service::attachVolume(Volume& v, std::string& err) {
    if (!v.store.openForAppend(v.dbPath, err)) return false;
    if (!v.applier.attach(v.store, err)) return false;
    if (!v.store.flush(err))
        logErr("[svc] %s: flush after attach failed: %s\n", v.ref.label.c_str(), err.c_str());
    v.ready = true;

    // A fresh scan already reflects the current state: anything before now is indexed.
    if (v.haveJournal) {
        v.nextUsn = (i64)v.journal.nextUsn;
        if (!saveUsn(v)) { err = "cannot save initial journal mark"; return false; }
    }
    return true;
}

bool Service::saveUsn(Volume& v, bool dirty) {
    if (!v.haveJournal || v.usnPath.empty()) return false;
    UsnMark mark{};
    if (!v.store.valid()) return false;
    mark.generation = v.store.header()->generation;
    mark.serial = v.ref.serial;
    mark.dirty = dirty ? 1u : 0u;
    mark.journalId = v.journal.journalId;
    mark.usn       = v.nextUsn;
    if (!saveUsnMark(v.usnPath, mark)) {
        logErr("[svc] %s: cannot persist the journal mark: %s\n", v.ref.label.c_str(),
               lastErrorText(::GetLastError()).c_str());
        return false;
    }
    return true;
}

bool Service::openJournal(Volume& v) {
    v.haveJournal = false;
    // FILE_FLAG_OVERLAPPED: every request carries its own OVERLAPPED (the reader waits on its
    // event, the replay passes collect completion), which a synchronous handle cannot do.
    FileHandle h(usn::openVolume(v.ref.device));
    if (!h.valid()) {
        logErr("[svc] %s: open volume failed: %s (this volume stays read-only)\n",
               v.ref.label.c_str(), lastErrorText(::GetLastError()).c_str());
        return false;
    }
    std::string err;
    if (!usn::queryJournal(h.h, v.journal, err)) {
        logErr("[svc] %s: query journal failed: %s (this volume stays read-only)\n",
               v.ref.label.c_str(), err.c_str());
        return false;
    }
    v.haveJournal = true;
    logMsg("[svc] %s: journal %lld..%lld (id %08llx)\n", v.ref.label.c_str(),
           (long long)v.journal.firstUsn, (long long)v.journal.nextUsn,
           (unsigned long long)v.journal.journalId);
    return true;
}

// Resolve the current file identities rather than filtering user names or paths. This is best
// effort by design: an unopenable path must not cost the volume its checkpoint and a full
// rebuild.
// Identity of every file the service owns. Recomputed per call: the checkpoint and the log are
// rewritten all the time, and a file that was deleted and recreated gets a new record number
// and sequence.
std::vector<InternalFileId> Service::internalIds(const std::string& label) const {
    std::vector<InternalFileId> ids = internalHandles;
    // The log lives in the db directory (see svc_main.cpp) and is written all the time.
    std::vector<std::wstring> paths{stopPath_, dbDir_ + L"\\prettytext_srv.log"};
    for (const auto& volume : vols_) {
        paths.push_back(volume->dbPath);
        paths.push_back(volume->dbPath + L".building");
        paths.push_back(volume->usnPath);
    }
    for (const auto& path : paths) {
        HANDLE h = ::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD error = ::GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) continue;
            logErr("[svc] %s: cannot inspect %ls (%s); its changes are not filtered\n",
                   label.c_str(), path.c_str(), lastErrorText(error).c_str());
            continue;
        }
        InternalFileId id{};
        const bool ok = fileId(h, id);
        const DWORD error = ok ? ERROR_SUCCESS : ::GetLastError();
        ::CloseHandle(h);
        if (!ok) {
            logErr("[svc] %s: cannot query the identity of %ls (%s)\n", label.c_str(),
                   path.c_str(), lastErrorText(error).c_str());
            continue;
        }
        ids.push_back(id);
    }
    return ids;
}

void Service::filterInternalChanges(Volume& v, std::vector<usn::Change>& changes) {
    const std::vector<InternalFileId> ids = internalIds(v.ref.label);
    // Both sides carry the complete file reference (sequence in the high 16 bits): a USN
    // record's fileReferenceNumber and the 64-bit file id from GetFileInformationByHandle().
    // Masking one of them off - which this once did - makes every comparison fail, and the
    // service then indexes and logs its own log/database/checkpoint files (a feedback loop:
    // each log line is itself a change).
    // A filtered *create* is worth a line: a wrong identity match would hide a real new file for
    // its whole life. Writes to the log/database are the normal, frequent case and stay silent.
    size_t logged = 0;
    changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const usn::Change& c) {
        if (!isInternalFile(v.ref.serial, c.frn, ids)) return false;
        if ((c.reason & usn::REASON_FILE_CREATE) && diagVolume(v.ref.label) && logged < 4) {
            ++logged;
            logErr("[svc] %s: filtered a create of a service-owned file: name=\"%s\" "
                   "frn=0x%llx reason=0x%08x\n", v.ref.label.c_str(), c.name.c_str(),
                   (unsigned long long)c.frn, c.reason);
        }
        return true;
    }), changes.end());
}

// The builder already leaves the index directory out of a generation, so rows for the service's
// own files can only come from USN events that the filter above missed. Drop them once at
// startup, otherwise they show up in searches forever.
void Service::dropInternalRows(Volume& v) {
    const mmf::Header* h = v.store.header();
    if (!h) return;
    const std::vector<InternalFileId> ids = internalIds(v.ref.label);
    u64 dropped = 0;
    for (u64 i = 0; i < h->count; ++i) {
        const mmf::Record* r = v.store.record((mmf::RecId)i);
        if (!r || mmf::tombstoned(*r)) continue;
        if (!isInternalFile(v.ref.serial, r->frn, ids)) continue;
        if (v.store.tombstone((mmf::RecId)i)) ++dropped;
    }
    if (dropped)
        logMsg("[svc] %s: tombstoned %llu row(s) of the service's own files\n",
               v.ref.label.c_str(), (unsigned long long)dropped);
}

bool Service::catchUpVolume(Volume& v, std::string& err) {
    if (!v.haveJournal) {
        err = "journal unavailable; scan cannot be reconciled";
        return false;
    }
    // The bounded replay runs while this volume is not yet part of the reader, so a private
    // handle cannot be used by two threads at once.
    FileHandle journal(usn::openVolume(v.ref.device));
    if (!journal.valid()) {
        err = "cannot open the volume for the replay: " + lastErrorText(::GetLastError());
        return false;
    }
    usn::JournalData current{};
    if (!usn::queryJournal(journal.h, current, err)) return false;
    if (current.journalId != v.journal.journalId ||
        v.nextUsn < current.firstUsn || v.nextUsn < current.lowestValidUsn ||
        v.nextUsn > current.nextUsn) {
        err = "journal discontinuity during scan";
        return false;
    }
    const i64 target  = current.nextUsn;
    const u32 reasons = usn::kIndexReasons;
    while (v.nextUsn < target && !stop_.load()) {
        if (!usn::queryJournal(journal.h, current, err)) return false;
        if (current.journalId != v.journal.journalId ||
            v.nextUsn < current.firstUsn || v.nextUsn < current.lowestValidUsn) {
            err = "journal window lost during replay";
            return false;
        }
        std::vector<usn::Change> changes;
        i64 advanced = v.nextUsn;
        if (!usn::readJournal(journal.h, current, v.nextUsn, changes, &advanced, err, reasons))
            return false;
        if (advanced <= v.nextUsn) {
            // The driver reported no progress although records were pending. Before treating
            // that as a failure (which costs the checkpoint and a full rebuild), re-read the
            // journal position: if it did not advance either, the records we were chasing are
            // already covered and the replay is simply done.
            usn::JournalData now{};
            std::string      recheckErr;
            if (usn::queryJournal(journal.h, now, recheckErr) && now.nextUsn <= v.nextUsn) {
                logMsg("[svc] %s: journal replay ends at %lld (requested %lld)\n",
                       v.ref.label.c_str(), (long long)v.nextUsn, (long long)target);
                current = now;
                break;
            }
            // One retry tells a transient empty window from a real stall.
            changes.clear();
            if (!usn::readJournal(journal.h, current, v.nextUsn, changes, &advanced, err,
                                  reasons))
                return false;
            if (advanced <= v.nextUsn) {
                err = "startup replay made no progress (start " + std::to_string(v.nextUsn) +
                      ", target " + std::to_string(target) + ")";
                return false;
            }
        }
        filterInternalChanges(v, changes);
        if (!changes.empty()) {
            if (!saveUsn(v, true)) { err = "cannot mark replay in progress"; return false; }
            if (!applyBatch(v, changes)) { err = "cannot apply startup replay"; return false; }
        }
        v.nextUsn = advanced;
        if (!saveUsn(v)) { err = "cannot persist replay checkpoint"; return false; }
    }
    if (stop_.load()) { err = "startup interrupted"; return false; }
    v.journal = current;
    return true;
}

// The generation file can only be replaced once nobody maps it, and a client that keeps using
// RecIds from the old one would show a dead index. Clients are therefore asked to step aside
// (MSG_MAINTENANCE): they close both connections and unmap the generations, then reconnect on
// their own once the service accepts connections again.
constexpr DWORD kMaintenanceWaitMs   = 15000;   // how long to wait for the clients to leave
constexpr u32   kMaintenanceHoldSecs = 3;       // stay-away hint sent with the request
// A generation that cannot be replaced after this many attempts stops holding the clients back:
// the stale file is served as-is (its rows are just old) instead of making the whole index
// unmappable for the rest of the run - an external tool that keeps the file mapped can do that.
constexpr u32   kMaxReplaceFails = 3;

bool Service::rebuildFailedVolume(Volume& v, std::string& err) {
    // Verify the volume is readable before asking the clients to leave: a removed drive (or a
    // scan that failed because the device vanished) would otherwise take the GUI offline on
    // every retry without any chance of a rebuild succeeding.
    {
        NtfsVolume  probe;
        std::string probeErr;
        if (!probe.open(v.ref.device, probeErr) || !probe.refreshRecordMap(probeErr)) {
            err = "volume is not readable: " + probeErr;
            // Nothing will be published for this volume, so do not keep clients away from the
            // other volumes' files (a previous attempt may have set the flag before failing).
            if (v.pendingReplace) {
                v.pendingReplace = false;
                refreshState();
            }
            return false;
        }
    }
    if (!server_.beginMaintenance()) { err = "maintenance already in progress"; return false; }
    struct MaintenanceGuard {
        ipc::PipeServer& server;
        ~MaintenanceGuard() { server.endMaintenance(); }
    } guard{server_};
    // Only a client that subscribed to the USN stream maps a generation, so that is the
    // condition to wait for. The GUI keeps its message connection open throughout (status
    // broadcasts continue) and closes only the data connection when it unmaps.
    if (server_.hasSubscribedClient()) {
        server_.broadcast(ipc::MSG_MAINTENANCE, 0, ipc::encodeMaintenance(kMaintenanceHoldSecs));
        const ULONGLONG deadline = ::GetTickCount64() + kMaintenanceWaitMs;
        while (server_.hasSubscribedClient() && !stop_.load() && ::GetTickCount64() < deadline)
            ::Sleep(50);
        if (server_.hasSubscribedClient()) {
            // A GUI that never released its mapping must not wedge the rebuild for the rest of
            // the run: drop it. It reconnects through its normal status poll.
            logErr("[svc] %s: client did not release the generation in time; dropping it\n",
                   v.ref.label.c_str());
            server_.dropSubscribedClients();
        }
        logMsg("[svc] %s: no client is mapping the generation, rebuilding\n",
               v.ref.label.c_str());
    }
    v.ready = false;
    v.pendingReplace = true;      // clients must not map the file that is about to be replaced
    refreshState();              // MSG_INDEX_STATE_ACK reports "not ready" from here
    v.store.close();
    v.mft.reset();          // rebuilt from scratch below: the cached reader may be stale
    v.readerAttached = false;
    if (!::DeleteFileW(v.usnPath.c_str()) && ::GetLastError() != ERROR_FILE_NOT_FOUND) {
        err = "cannot invalidate old checkpoint: " + lastErrorText(::GetLastError());
        return false;
    }
    if (!openJournal(v)) { err = "journal unavailable"; return false; }
    if (mmf::buildGeneration(v.ref.device, v.dbPath, false) != 0) {
        err = "automatic MFT rebuild failed"; return false;
    }
    if (!mmf::publishGeneration(v.dbPath, err)) return false;
    v.pendingReplace = false;          // clients may map the new file again
    if (!attachVolume(v, err)) { v.ready = false; return false; }
    // Do not expose the new generation until the scan interval has been replayed.
    v.ready = false;
    if (!catchUpVolume(v, err)) {
        v.failedBatch = true;
        ::DeleteFileW(v.usnPath.c_str());
        return false;
    }
    v.failedBatch = false;
    v.ready = true;
    refreshState();
    // The volume is rebuilt and its scan interval replayed: hand it back to the reader (§10.1).
    attachReader(v);
    // Maintenance is over: accept clients again and tell whoever reconnects that the new
    // generation is published (the guard below only clears the flag a second time).
    server_.endMaintenance();
    server_.broadcast(ipc::MSG_INDEX_STATE_ACK, 0, server_.statePayload());
    server_.broadcast(ipc::MSG_INDEX_READY, 0,
                      ipc::encodeIndexReady(records_.load(), buildMs_.load()));
    logMsg("[svc] %s: automatic rebuild complete\n", v.ref.label.c_str());
    return true;
}

// ---------------------------------------------------------------------------
// Journal pipeline (usn_design.md §9): the reader thread produces, this thread consumes.
//
// Known gap vs. the design: a volume that appears *after* startup is not discovered yet (it needs
// a restart). A removed / re-plugged volume is handled: its read fails, the reader reports
// Failed, and the writer retries the rebuild (which re-probes the device) every 30 s.
// ---------------------------------------------------------------------------
Service::Volume* Service::findVolume(u32 serial) {
    for (auto& vp : vols_) {
        if (vp->ref.serial == serial) return vp.get();
    }
    return nullptr;
}

bool Service::startReader(std::string& err) {
    if (!reader_.start(err)) return false;
    for (auto& vp : vols_) {
        if (!vp->ready || !vp->haveJournal) continue;
        attachReader(*vp);
    }
    return true;
}

void Service::attachReader(Volume& v) {
    if (!v.haveJournal || !v.store.valid()) return;
    usn::VolumeSpec spec;
    spec.device    = v.ref.device;
    spec.label     = v.ref.label;
    spec.serial    = v.ref.serial;
    spec.journalId = v.journal.journalId;
    // The generation reflects everything up to the committed checkpoint. The reader replays from
    // there and re-validates the position against the journal it finds; it never starts
    // somewhere else silently.
    spec.startUsn = v.nextUsn;
    reader_.addVolume(spec);
    v.readerAttached = true;
}

void Service::writerLoop() {
    while (!stop_.load()) {
        usn::Item item;
        if (queue_.take(item, kWriterPollMs)) {
            if (item.kind == usn::Item::Kind::Batch) {
                Volume* v = findVolume(item.batch.serial);
                if (v) applyBatchItem(*v, item.batch);
            } else {
                handleVolumeEvent(item.event);
            }
        }
        // Deferred rebuilds: the device may be back, or the clients may have left by now.
        for (auto& vp : vols_) {
            if (vp->failedBatch && !vp->ready) attemptRebuild(*vp);
        }
    }
    queue_.close();
}

void Service::applyBatchItem(Volume& v, usn::Batch& batch) {
    // The generation is being built or replaced: its journal chain is replayed from the MFT
    // rebuild instead, so nothing may be applied here.
    if (!v.ready || !v.store.valid()) {
        if (diagVolume(v.ref.label)) {
            logErr("[svc] %s: dropping journal batch usn %lld..%lld (%zu change(s)): the "
                   "generation cannot take changes right now\n", v.ref.label.c_str(),
                   (long long)batch.startUsn, (long long)batch.nextUsn, batch.changes.size());
            const size_t shown = batch.changes.size() < 8 ? batch.changes.size() : 8;
            for (size_t i = 0; i < shown; ++i) {
                const usn::Change& c = batch.changes[i];
                logErr("[svc] %s:   dropped name=\"%s\" frn=0x%llx parent=0x%llx reason=0x%08x\n",
                       v.ref.label.c_str(), c.name.c_str(), (unsigned long long)c.frn,
                       (unsigned long long)c.parentFrn, c.reason);
            }
        }
        return;
    }
    // A stale or overlapping batch (replay overlap, a batch queued before a detach) must never
    // move the checkpoint backwards.
    if (batch.nextUsn <= v.nextUsn) {
        if (diagVolume(v.ref.label)) {
            logMsg("[svc] %s: journal batch usn %lld..%lld (%zu change(s)) is already covered by "
                   "the committed position %lld\n", v.ref.label.c_str(),
                   (long long)batch.startUsn, (long long)batch.nextUsn, batch.changes.size(),
                   (long long)v.nextUsn);
        }
        return;
    }

    filterInternalChanges(v, batch.changes);
    if (batch.changes.empty()) return;

    // The checkpoint may only claim a position whose changes are in the index: mark it dirty,
    // apply and flush, then commit the new position (design §9.2).
    if (!saveUsn(v, true)) { volumeLost(v, "cannot persist the journal mark"); return; }
    if (!applyBatch(v, batch.changes)) { volumeLost(v, "batch application failed"); return; }
    const i64 previous = v.nextUsn;
    v.nextUsn = batch.nextUsn;
    if (!saveUsn(v)) {
        v.nextUsn = previous;
        volumeLost(v, "cannot commit the journal checkpoint");
    }
}

void Service::handleVolumeEvent(const usn::VolumeEvent& ev) {
    Volume* v = findVolume(ev.serial);
    if (!v) return;
    switch (ev.kind) {
    case usn::VolumeEvent::Kind::Attached:
        v->journal.journalId      = ev.journalId;
        v->journal.firstUsn       = ev.firstUsn;
        v->journal.nextUsn        = ev.nextUsn;
        v->journal.lowestValidUsn = ev.lowestValidUsn;
        logMsg("[svc] %s: journal tail live from usn %lld\n", v->ref.label.c_str(),
               (long long)ev.readUsn);
        break;
    case usn::VolumeEvent::Kind::Detached:
        // The reader closed the handle: nothing more can arrive for this volume.
        v->readerAttached = false;
        if (v->failedBatch && !v->ready) attemptRebuild(*v);
        break;
    case usn::VolumeEvent::Kind::Stalled:
    case usn::VolumeEvent::Kind::Failed:
        // Both mean the journal chain cannot be continued; the reader already let go of the
        // volume, so only a rescan can make the index correct again (design §4.2).
        v->readerAttached = false;
        logErr("[svc] %s: %s: %s\n", v->ref.label.c_str(),
               ev.kind == usn::VolumeEvent::Kind::Stalled ? "journal discontinuity"
                                                          : "journal read failed",
               ev.detail.c_str());
        volumeLost(*v, "journal unavailable or discontinuous");
        break;
    }
}

// The journal chain of this volume is broken: the generation has to be rebuilt from the MFT.
void Service::volumeLost(Volume& v, const char* why) {
    if (v.failedBatch && !v.ready) return;              // already scheduled
    logErr("[svc] %s: %s; rebuild required\n", v.ref.label.c_str(), why);
    v.failedBatch = true;
    v.ready       = false;
    if (!::DeleteFileW(v.usnPath.c_str()) && ::GetLastError() != ERROR_FILE_NOT_FOUND)
        logErr("[svc] %s: could not invalidate checkpoint\n", v.ref.label.c_str());
    refreshState();
    // A volume the reader still holds is released first; its Detached event retries the rebuild.
    if (v.readerAttached) reader_.detachVolume(v.ref.serial);
    attemptRebuild(v);
}

void Service::attemptRebuild(Volume& v) {
    if (v.readerAttached) return;                       // waits for Detached (see above)
    if (::GetTickCount64() < v.retryAfterMs) return;
    v.retryAfterMs = ::GetTickCount64() + kRebuildRetryMs;
    std::string err;
    if (!rebuildFailedVolume(v, err)) {
        logErr("[svc] %s: automatic rebuild deferred: %s\n", v.ref.label.c_str(), err.c_str());
        if (++v.replaceFails >= kMaxReplaceFails && v.pendingReplace) {
            v.pendingReplace = false;
            refreshState();
            logErr("[svc] %s: generation still not replaced after %u attempt(s); "
                   "serving the stale one until the next start\n",
                   v.ref.label.c_str(), v.replaceFails);
        }
    } else {
        v.replaceFails = 0;
    }
}


// One line per change: what happened and where. The RecId pair the batch produced tells the cases
// apart: both ids set = the row was versioned (a rename), new id only = a link appeared, old id
// only = the link was removed, neither = a metadata update in place.
// Returns the number of lines actually printed.
size_t Service::logBatchChanges(Volume& v, const std::vector<usn::Change>& events) {
    size_t                  shown = 0;
    // A write updates every hard link of the file and reports each of those rows as an id-less
    // event, so a batch logs one line per frn instead of one per link.
    std::unordered_set<u64> reportedFrn;
    for (const auto& ev : events) {
        const mmf::Record* rec  = ev.recId != mmf::INVALID_REC ? v.store.record(ev.recId) : nullptr;
        const mmf::Record* prev =
            ev.prevRecId != mmf::INVALID_REC ? v.store.record(ev.prevRecId) : nullptr;

        // The row the line describes: the new version, else the removed one, else (a metadata
        // update, which carries no ids because the row kept its RecId) a link of the frn.
        std::vector<mmf::RecId> links;
        mmf::RecId              id  = rec ? ev.recId : ev.prevRecId;
        const mmf::Record*      row = rec ? rec : prev;
        if (!row) {
            if (!reportedFrn.insert(ev.frn).second) continue;
            links = v.applier.links(ev.frn);
            id    = v.applier.find(ev.frn);
            // A write reaches every hard link: name the primary link.
            for (mmf::RecId link : links) {
                if (v.store.record(link)) { id = link; break; }
            }
            row = id != mmf::INVALID_REC ? v.store.record(id) : nullptr;
        }

        const char* action = "update";
        if (rec && !prev) {
            action = "create";   // a new directory entry: a new file or a new hard link
        } else if (!rec && prev) {
            action = "delete";
        } else if (rec && prev) {
            const bool renamed = rec->parentFrn != prev->parentFrn ||
                                 rec->nameLen != prev->nameLen ||
                                 std::memcmp(v.store.name(*rec), v.store.name(*prev),
                                             rec->nameLen) != 0;
            action = renamed ? "rename" : "update";
        }

        // What the line is about: the name (both sides for a rename). The name alone does not
        // tell a file from a directory, so the type is printed next to it.
        const std::string newName = row ? rowName(v.store, *row) : ev.name;
        const std::string oldName = prev ? rowName(v.store, *prev) : std::string();

        std::string what  = "\"" + (newName.empty() ? std::string("<unknown>") : newName) + "\"";
        if (rec && prev && !oldName.empty() && oldName != newName)
            what = "\"" + oldName + "\" -> \"" + newName + "\"";

        std::string path;
        if (row) path = linkPath(v.store, id);
        if (path.empty()) path = ev.name.empty() ? std::string("<unknown>") : ev.name;
        if (links.size() > 1)
            path += " (+" + std::to_string(links.size() - 1) + " more hard link(s))";

        if (diagVolume(v.ref.label))
        {
            logMsg("%s,%s \n", action, newName.c_str());
        }
        
        ++shown;
    }

    return shown;
}

bool Service::applyBatch(Volume& v, const std::vector<usn::Change>& changes) {
    // Journal-driven: a record is the truth for the directory entry it names (name, parent,
    // attributes) and for whether that entry exists. The MFT is read for size and mtime only - a
    // raw read that lags behind, or fails, can no longer hide or resurrect a file.
    std::string err;

    // -----------------------------------------------------------------------
    // Diagnostics: every early return and every skip below drops changes, which used to be
    // invisible in the log ("the new file never showed up" had no trace). The dump is bounded
    // per batch, a busy volume cannot flood the log with it.
    // -----------------------------------------------------------------------
    constexpr size_t kMaxApplyDumpLines = 1024;
    // Entry log cap per batch. Every line costs disk + journal traffic (the log lives on an
    // indexed volume), so a busy volume is bounded here; PRETTYTEXT_SRV_LOG_CHANGES_ALL=1 lifts
    // the cap.
    constexpr size_t kMaxApplyEntryLines = 1280;
    auto describeChange = [](const usn::Change& c) {
        char buf[512];
        std::snprintf(buf, sizeof(buf),
                      "name=\"%s\" frn=0x%llx parent=0x%llx usn=%lld reason=0x%08x(%s)",
                      c.name.empty() ? "<none>" : c.name.c_str(),
                      (unsigned long long)c.frn, (unsigned long long)c.parentFrn,
                      (long long)c.usn, c.reason, reasonText(c.reason).c_str());
        return std::string(buf);
    };

    // Entry log: every change the reader handed over, with the name the kernel put in the USN
    // record. logBatchChanges() below prints what the index made of it, so the two lines together
    // show whether a record was applied, skipped or turned into something else.
    if (diagVolume(v.ref.label)) {
        const i64    firstUsn = changes.empty() ? 0 : changes.front().usn;
        const i64    lastUsn  = changes.empty() ? 0 : changes.back().usn;
        const size_t limit    = logEveryChange() ? changes.size() : kMaxApplyEntryLines;
        logMsg("[svc] %s: applyBatch entry: %zu change(s), usn %lld..%lld\n",
               v.ref.label.c_str(), changes.size(), (long long)firstUsn, (long long)lastUsn);
        for (size_t i = 0; i < changes.size() && i < limit; ++i) {
            logMsg("[svc] %s:   in [%zu] %s\n", v.ref.label.c_str(), i,
                   describeChange(changes[i]).c_str());
        }
        if (changes.size() > limit) {
            logMsg("[svc] %s:   ... %zu more change(s) not shown "
                   "(set PRETTYTEXT_SRV_LOG_CHANGES_ALL=1 to print every change)\n",
                   v.ref.label.c_str(), changes.size() - limit);
        }
    }

    auto dumpBatch = [&](const char* why) {
        if (!diagVolume(v.ref.label)) return;
        logErr("[svc] %s: applyBatch returned early: %s (%zu change(s) in this batch)\n",
               v.ref.label.c_str(), why, changes.size());
        const size_t shown =
            changes.size() < kMaxApplyDumpLines ? changes.size() : kMaxApplyDumpLines;
        for (size_t i = 0; i < shown; ++i)
            logErr("[svc] %s:   [%zu] %s\n", v.ref.label.c_str(), i,
                   describeChange(changes[i]).c_str());
        if (changes.size() > shown)
            logErr("[svc] %s:   ... %zu more change(s) not shown\n", v.ref.label.c_str(),
                   changes.size() - shown);
    };

    // Size/mtime are the only fields taken from the MFT. A journal-driven index must not depend on
    // it: the raw read can lag behind (or fail) while the record is already true, so a missing MFT
    // record now only costs the metadata, never the row.
    if (!v.mft) {
        auto        fresh = std::make_unique<NtfsVolume>();
        std::string openErr;
        if (!fresh->open(v.ref.device, openErr) || !fresh->refreshRecordMap(openErr)) {
            logErr("[svc] %s: cannot read the MFT for size/mtime: %s\n", v.ref.label.c_str(),
                   openErr.c_str());
        } else {
            v.mft = std::move(fresh);
        }
    }

    BatchContext ctx(v);
    // rename-old entries of this batch: the record names the directory entry that disappears, so
    // the matching rename-new can version exactly that row (a file may have several hard links).
    for (const auto& change : changes) {
        if (change.reason & usn::REASON_RENAME_OLD_NAME) {
            ctx.oldNames[change.frn & mmf::Applier::kFrnMask] =
                std::make_pair(change.parentFrn, change.name);
        }
    }

    for (const auto& change : changes) {
        if (!applyChange(ctx, change)) {
            logErr("[svc] %s: cannot apply a journal record: %s\n", v.ref.label.c_str(),
                   ctx.err.c_str());
            dumpBatch("a journal record could not be applied");
            v.mft.reset();          // reopen on the next batch: the handle may be the problem
            return false;
        }
    }

    v.applier.publish();
    appended_.fetch_add(ctx.stats.appended);
    if (!v.store.flush(err)) {
        logErr("[svc] %s: flush failed: %s\n", v.ref.label.c_str(), err.c_str());
        dumpBatch("the generation file could not be flushed");
        return false;
    }
    size_t changeLines = 0;
    if (logChanges_) changeLines = logBatchChanges(v, ctx.out);
    refreshState();

    // Batch summary: aggregated over the batches since the last printed line and throttled to a
    // heartbeat, so a busy volume does not drown the terminal in near-identical lines. An anomaly
    // (ignored / skipped_link / unreadable) prints at once the first time it appears.
    BatchTotals& t = v.totals;
    ++t.batches;
    t.events += changes.size();
    t.appended += ctx.stats.appended;
    t.versioned += ctx.stats.versioned;
    t.tombstoned += ctx.stats.tombstoned;
    t.updated += ctx.stats.updated;
    t.ignored += ctx.stats.ignored;
    t.skippedLink += ctx.stats.skippedLink;
    t.unreadable += ctx.stats.unreadable;
    t.unresolvedParent += ctx.stats.unresolvedParent;
    t.changeLines += changeLines;
    t.changeEvents += ctx.out.size();

    if ((t.anomaly() && !v.summaryAnomaly) ||
        ::GetTickCount64() - v.summaryTick >= kBatchSummaryMs)
        logBatchSummary(v);

    server_.publishChanges(v.ref.serial, ctx.out, v.store.header()->updateVersion);

    return true;
}

// The MFT record for this reference, read at most once per batch. Only size/mtime/attributes are
// taken from it - never existence. Null when the record cannot be read (or is a stale version of a
// reused record number).
const MftEntry* Service::BatchContext::metadata(u64 frn) {
    const u64 key = frn & mmf::Applier::kFrnMask;
    if (!metaRead.insert(key).second) {
        const auto it = meta.find(key);
        return it == meta.end() ? nullptr : &it->second;
    }
    if (!v.mft) return nullptr;
    MftEntry    record;
    std::string readErr;
    if (v.mft->readCurrentRecord(key, record, readErr) != NtfsVolume::RecordState::Present ||
        record.frn != frn)
        return nullptr;
    return &meta.emplace(key, std::move(record)).first->second;
}

// One journal record -> index mutation.
bool Service::applyChange(BatchContext& ctx, const usn::Change& change) {
    Volume&         v      = ctx.v;
    const u64       slot   = change.frn & mmf::Applier::kFrnMask;
    const u32 reason = change.reason;
    auto emit = [&](mmf::RecId prevRecId, mmf::RecId recId) {
        usn::Change event = change;
        event.prevRecId   = prevRecId;
        event.recId       = recId;
        ctx.out.push_back(std::move(event));
    };
    // --- delete: drop exactly the directory entry the record names -------------------------------
    if (reason & usn::REASON_FILE_DELETE) {
        const std::vector<mmf::RecId> links = v.applier.links(change.frn);
        mmf::RecId id = v.applier.findNamed(change.frn, change.parentFrn, change.name);
        // No entry with that name: the record may name a version of the row this index never saw
        // (a rename whose records were not here yet). A single link is unambiguous - the file is
        // gone - so it is dropped; with several links the exact one has to match, never a guess.
        if (id == mmf::INVALID_REC && links.size() == 1) id = links.front();
        if (id == mmf::INVALID_REC) {
            ++ctx.stats.ignored;
            if (diagVolume(v.ref.label)) {
                logMsg("[svc] %s: delete for a record the index does not know: name=\"%s\" "
                       "frn=0x%llx usn=%lld\n", v.ref.label.c_str(), change.name.c_str(),
                       (unsigned long long)change.frn, (long long)change.usn);
            }
            return true;
        }
        if (!v.applier.removeLink(id, ctx.stats, ctx.err)) return false;
        emit(id, mmf::INVALID_REC);
        return true;
    }

    // Size/mtime/attributes are the only thing read from the MFT (never existence), and only for
    // records that keep a row alive - a delete does not need it.
    const MftEntry* meta = ctx.metadata(change.frn);
    // size/mtime/attributes of the frn's live links (this never creates a row). Attributes come
    // from the record as well, so they are refreshed even when the MFT is unreadable.
    auto refreshMetadata = [&]() -> bool {
        if (!meta && !change.attrs) return true;
        mmf::Ev ev;
        ev.kind          = mmf::Ev::Write;
        ev.frn           = change.frn;
        ev.attrs         = change.attrs ? change.attrs : meta->attrs;
        if (meta) {
            ev.size          = meta->size;
            ev.mtime         = meta->mtime;
            ev.metadataKnown = true;
        }
        const u64 before = ctx.stats.updated;
        if (!v.applier.apply(ev, ctx.stats, ctx.err)) return false;
        if (ctx.stats.updated != before) emit(mmf::INVALID_REC, mmf::INVALID_REC);
        return true;
    };
    // Index the directory entry the record names (create / hard link / rename without a pair).
    auto indexFromJournal = [&]() -> bool {
        if (change.name.empty()) {          // nothing to name the row with
            ++ctx.stats.ignored;
            return true;
        }
        // NTFS reuses record numbers: the slot can still point at the previous file (its delete
        // record was never applied, or the file was removed before this index existed). Those rows
        // are retired - and the clients told - before the new entry is appended.
        for (int guard = 0; guard < 16; ++guard) {
            const mmf::RecId    stale = v.applier.findSlot(change.frn);
            if (stale == mmf::INVALID_REC) break;
            const mmf::Record* row = v.store.record(stale);
            if (!row || mmf::tombstoned(*row) || row->frn == change.frn) break;
            const u64  staleFrn = row->frn;
            bool       removed  = false;
            for (mmf::RecId link : v.applier.links(staleFrn)) {
                const mmf::Record* old = v.store.record(link);
                if (!old || mmf::tombstoned(*old)) continue;
                if (!v.applier.removeLink(link, ctx.stats, ctx.err)) return false;
                emit(link, mmf::INVALID_REC);
                removed = true;
            }
            if (!removed) break;
        }
        mmf::Ev ev;
        ev.kind          = mmf::Ev::Create;
        ev.frn           = change.frn;
        ev.parentFrn     = change.parentFrn;
        ev.name          = change.name;
        ev.attrs         = change.attrs ? change.attrs : (meta ? meta->attrs : 0);
        if (meta) {
            ev.size          = meta->size;
            ev.mtime         = meta->mtime;
            ev.metadataKnown = true;
        }
        mmf::RecId id = mmf::INVALID_REC;
        if (!v.applier.addLink(ev, id, ctx.stats, ctx.err)) {
            // The usual reason is a directory that is not in this volume's index (yet). The record
            // is applied again the next time the file changes; a rescan is the fallback.
            ++ctx.stats.skippedLink;
            if (diagVolume(v.ref.label)) {
                logMsg("[svc] %s: record not indexed: %s (name=\"%s\" parent=0x%llx frn=0x%llx "
                       "usn=%lld)\n", v.ref.label.c_str(), ctx.err.c_str(), change.name.c_str(),
                       (unsigned long long)change.parentFrn, (unsigned long long)change.frn,
                       (long long)change.usn);
            }
            ctx.err.clear();
            return true;
        }
        emit(mmf::INVALID_REC, id);
        return true;
    };

    const bool renameNew = (reason & usn::REASON_RENAME_NEW_NAME) != 0;
    const bool created   = (reason & usn::REASON_FILE_CREATE) != 0;
    const bool hardLink  = (reason & usn::REASON_HARD_LINK) != 0;

    // A rename-old record only names the entry that is going away; it was collected in
    // BatchContext::oldNames so the matching rename-new can version exactly that row. It must not
    // be indexed on its own (the entry is gone as soon as the rename completes).
    if (!renameNew && !created && !hardLink && (reason & usn::REASON_RENAME_OLD_NAME)) return true;

    // --- the record names a directory entry: create, hard link, rename-new -----------------------
    if (renameNew || created || hardLink) {
        if (v.applier.findNamed(change.frn, change.parentFrn, change.name) != mmf::INVALID_REC) {
            // Already indexed (a repeated record, a replayed batch): only the metadata can change.
            return refreshMetadata();
        }
        if (!renameNew) return indexFromJournal();

        // rename-new: version the entry the journal says disappeared.
        mmf::RecId oldId = mmf::INVALID_REC;
        const auto old   = ctx.oldNames.find(slot);
        if (old != ctx.oldNames.end())
            oldId = v.applier.findNamed(change.frn, old->second.first, old->second.second);
        if (oldId == mmf::INVALID_REC) {
            // No rename-old record in this batch (older than the journal window, or in the previous
            // batch). A single-link file is unambiguous; with several links the new entry is added
            // as a link instead of guessing which one moved.
            const std::vector<mmf::RecId> links = v.applier.links(change.frn);
            if (links.size() == 1) oldId = links.front();
        }
        if (oldId == mmf::INVALID_REC) return indexFromJournal();

        mmf::Ev ev;
        ev.kind          = mmf::Ev::Rename;
        ev.frn           = change.frn;
        ev.parentFrn     = change.parentFrn;
        ev.name          = change.name;
        ev.attrs         = change.attrs ? change.attrs : (meta ? meta->attrs : 0);
        if (meta) {
            ev.size          = meta->size;
            ev.mtime         = meta->mtime;
            ev.metadataKnown = true;
        }
        if (!v.applier.renameLink(oldId, ev, ctx.stats, ctx.err)) return false;
        emit(oldId, v.applier.find(change.frn));
        return true;
    }

    // --- attribute / size / timestamp record (basic-info, write, close) --------------------------
    if (v.applier.find(change.frn) == mmf::INVALID_REC) {
        // The journal can start mid-life: a write for an unknown file still tells us its name.
        if (change.name.empty()) {
            ++ctx.stats.ignored;
            return true;
        }
        return indexFromJournal();
    }
    return refreshMetadata();
}

void Service::logBatchSummary(Volume& v) {
    BatchTotals& t = v.totals;
    if (!t.batches) return;
    v.summaryAnomaly = t.anomaly();
    v.summaryTick    = ::GetTickCount64();
   /* logMsg("[svc] %s %llu batch(es), %llu event(s): appended=%llu versioned=%llu "
           "tombstoned=%llu updated=%llu ignored=%llu skipped_link=%llu unreadable=%llu "
           "unresolved=%llu -> upd=%llu%s\n",
           v.ref.label.c_str(), (unsigned long long)t.batches, (unsigned long long)t.events,
           (unsigned long long)t.appended, (unsigned long long)t.versioned,
           (unsigned long long)t.tombstoned, (unsigned long long)t.updated,
           (unsigned long long)t.ignored, (unsigned long long)t.skippedLink,
           (unsigned long long)t.unreadable, (unsigned long long)t.unresolvedParent,
           (unsigned long long)(v.store.header() ? v.store.header()->updateVersion : 0),
           logInfo.c_str());*/
    t = BatchTotals{};
}

void Service::refreshState() {
    u64           records = 0;
    u64           gen     = 0;
    u32           ready   = 0;
    bool          replacing = false;
    std::vector<ipc::PipeServer::VolumeState> versions;

    for (auto& vp : vols_) {
        const Volume& v = *vp;
        if (v.pendingReplace) replacing = true;
        if (!v.ready) continue;
        const mmf::Header* h = v.store.header();
        if (!h) continue;
        ++ready;
        records += h->count;
        gen = std::max<u64>(gen, h->generation);
        ipc::PipeServer::VolumeState vs;
        vs.serial        = v.ref.serial;
        vs.updateVersion = h->updateVersion;
        versions.push_back(vs);
    }
    // Clients learn this through MSG_INDEX_STATE_ACK and map the generation files
    // only while it is true. While a volume is waiting for its file to be replaced they stay
    // away, because a mapped file cannot be renamed over (the publish would fail with
    // ERROR_ACCESS_DENIED and the volume would stay unindexed).
    const bool wasReady = server_.ready();
    server_.setReady(ready > 0 && !replacing);
    records_.store(records);
    volumes_.store(ready);
    generation_.store(gen);
    {
        std::lock_guard<std::mutex> lk(verMtx_);
        versions_ = std::move(versions);
    }

    // The ready flag gates mapping on the client side, so a change of it must be pushed right
    // away: the phase transitions alone do not cover it (replacing one volume leaves the phase
    // at "ready"). Clients react to the push by releasing or re-mapping; nothing polls.
    if (wasReady != server_.ready()) {
        server_.broadcast(ipc::MSG_INDEX_STATE_ACK, 0, server_.statePayload());
    }
}

void Service::closeVolumes() {
    std::string err;
    for (auto& vp : vols_) {
        Volume& v = *vp;
        // Do not drop the counters of the last batches that did not reach the heartbeat yet.
        logBatchSummary(v);
        if (v.store.valid()) {
            if (!v.store.flush(err)) {
                logErr("[svc] %s: final flush failed: %s\n", v.ref.label.c_str(), err.c_str());
                v.failedBatch = true;
                ::DeleteFileW(v.usnPath.c_str());
            } else if (!v.failedBatch && v.haveJournal) {
                saveUsn(v);
            }
            v.store.close();
        }
        v.readerAttached = false;
        v.mft.reset();
    }
}

void Service::shutdown() {
    if (shutdownDone_.exchange(true)) return;
    stop_.store(true);
    phase_.store(Phase::Stopping);
    ::SetEvent(wake_);
    if (worker_.joinable()) worker_.join();
    server_.stop();
    if (single_) {
        ::CloseHandle(single_);
        single_ = nullptr;
    }
    if (wake_) {
        ::CloseHandle(wake_);
        wake_ = nullptr;
    }
}

} // namespace

bool registerInternalHandle(void* handle) {
    InternalFileId id{};
    if (!handle || handle == INVALID_HANDLE_VALUE || !fileId(handle, id)) return false;
    internalHandles.push_back(id);
    return true;
}

int runService(const std::wstring& dbDir, bool allowAnyClient, bool logChanges) {
    Service svc;
    return svc.run(dbDir, allowAnyClient, logChanges);
}

std::wstring defaultDbDir() {
    // Same rules as the GUI side (PrettyTextSrvClient.cpp, DbDir()): PRETTYTEXT_MMF_DB wins,
    // otherwise %APPDATA%\prettytext\file_index<instance suffix>. The suffix keeps a developer
    // build out of the installed build's database (two writers would corrupt the generations).
    // The service is elevated, so the APPDATA of the account that started it is used - start it
    // as the same user the GUI runs as.
    wchar_t buf[MAX_PATH] = { 0 };
    const DWORD n = ::GetEnvironmentVariableW(L"PRETTYTEXT_MMF_DB", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring path = buf;
        const size_t sep  = path.find_last_of(L"\\/");
        if (sep != std::wstring::npos && sep >= 2) return path.substr(0, sep);
    }

    std::wstring base;
    wchar_t      appData[MAX_PATH] = { 0 };
    const DWORD  a = ::GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (a > 0 && a < MAX_PATH) base = appData;
    else base = moduleDir();
    return base + L"\\prettytext\\file_index" + ipc::instanceSuffix();
}

} // namespace pti
