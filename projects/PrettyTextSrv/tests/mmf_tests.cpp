// ---------------------------------------------------------------------------
// mmf_tests.cpp - regression tests for the Scheme B mapping (EVCM1).
//
// Covers Store (append / version / tombstone / path resolution), Applier
// (create / rename / write / delete), ClientIndex + BlockIndex ordering and
// incremental maintenance, and the ordered index at scale.
//
// Test-only code: compiled only with PrettyTextSrvEnableTests=true (PRETTYTEXT_SRV_ENABLE_TESTS).
// Everything runs unprivileged in the temp directory; no volume is touched.
// ---------------------------------------------------------------------------
#include "tests.h"

#ifdef PRETTYTEXT_SRV_ENABLE_TESTS

#include "mmf/mmf_apply.h"
#include "mmf/mmf_reconcile.h"
#include "ipc/pipe_server.h"
#include <unordered_map>
#include "mmf/mmf_client_index.h"
#include "mmf/mmf_format.h"
#include "mmf/mmf_store.h"

#include "common.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

namespace pti {
namespace tests {

namespace {

int  g_mmfPass = 0;
int  g_mmfFail = 0;
bool g_mmfVerbose = false;
const char* g_mmfGroup = "";

void mGroup(const char* name) {
    g_mmfGroup = name;
    logMsg("== %s\n", name);
    std::fflush(stdout);
}

void mCheck(bool ok, const std::string& what) {
    if (ok) {
        ++g_mmfPass;
        if (g_mmfVerbose) logMsg("  ok   %s\n", what.c_str());
        return;
    }
    ++g_mmfFail;
    logMsg("  FAIL [%s] %s\n", g_mmfGroup, what.c_str());
    std::fflush(stdout);
}

void mEq(u64 got, u64 want, const std::string& what) {
    mCheck(got == want, what + " (got " + std::to_string(got) + ", want " +
                            std::to_string(want) + ")");
}

// FILETIME value on the storage quantum (mtime keeps FILETIME >> 10).
u64 filetime(int i) { return 132000000000000000ull + (u64)i * 1024ull; }

// Working directory for the generated files; cleaned up file by file.
std::wstring tempDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    const DWORD n = ::GetTempPathW(MAX_PATH, buf);
    std::wstring d = (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : std::wstring(L".\\");
    d += L"prettytext_srv_mmf_test";
    ::CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

std::wstring tempFile(const std::wstring& dir, const wchar_t* name) {
    return dir + L"\\" + name;
}

void dropFile(const std::wstring& path) { ::DeleteFileW(path.c_str()); }

u64 liveCount(const mmf::Store& st) {
    const mmf::Header* h = st.header();
    u64                live = 0;
    for (u64 i = 0; i < h->count; ++i) {
        const mmf::Record* r = st.record((mmf::RecId)i);
        if (!r || mmf::tombstoned(*r)) continue;
        if (r->nextVersion != 0) continue;
        ++live;
    }
    return live;
}

// ---------------------------------------------------------------------------
// 1. Layout: the on-disk structures are part of the contract (python tool, GUI).
// ---------------------------------------------------------------------------
void testFormat() {
    mGroup("format");
    mEq(sizeof(mmf::Record), 44, "Record is 44 bytes");
    mEq(alignof(mmf::Record), 1, "Record is packed (no padding, alignof 1)");
    mEq(sizeof(mmf::Header), 192, "Header is 192 bytes");
    mCheck(mmf::layoutHash() != 0, "layoutHash is non-zero");
    mCheck(mmf::kVersion == 3, "format version is 3");

    mmf::Header h{};
    h.count         = 3;
    h.arenaSize     = 11;
    h.updateVersion = 5;
    mEq(h.updateVersion, 5, "updateVersion is addressable");
}

// ---------------------------------------------------------------------------
// 2. Store: append, names, bounds, tombstone, version link, CRC, persistence.
// ---------------------------------------------------------------------------
void testStore(const std::wstring& dir) {
    mGroup("store");
    const std::wstring path = tempFile(dir, L"store.db");
    dropFile(path);

    mmf::Store st;
    std::string err;
    mCheck(st.create(path, 1024, 65536, /*generation=*/7, /*serial=*/0x1234, "T:", err),
           "create() succeeds: " + err);
    const mmf::Header* h = st.header();
    mEq(h->generation, 7, "generation stored");
    mEq(h->serial, 0x1234, "serial stored");
    mEq(h->count, 0, "fresh store has no record");
    mEq(h->updateVersion, 0, "fresh store has version 0");
    mEq(h->recordsOffset % 8, 0, "records offset is 8-byte aligned");
    mEq(h->namesOffset % 8, 0, "names offset is 8-byte aligned");

    struct Item {
        u64         frn;
        const char* name;
        bool        dir;
        u64         size;
    };
    const Item items[] = { { 100, "alpha.txt", false, 111 }, { 101, "beta", true, 0 },
                           { 102, "gamma.log", false, 222 } };
    std::vector<mmf::RecId> ids;
    for (const auto& it : items) {
        mmf::RecId out = mmf::INVALID_REC;
        const bool ok =
            st.appendRecord(it.frn, /*parentFrn=*/100, it.name, it.dir ? 0x10u : 0x80u, it.size,
                            /*mtime=*/filetime((int)(&it - items)), mmf::INVALID_REC, out,
                            err);
        mCheck(ok, std::string("appendRecord ") + it.name);
        ids.push_back(out);
    }
    st.publishBatch();
    mEq(st.header()->count, 3, "count after 3 appends");
    mEq(st.header()->updateVersion, 1, "one publish == one version");

    for (size_t i = 0; i < ids.size(); ++i) {
        const mmf::Record* r = st.record(ids[i]);
        mCheck(r != nullptr, "record() is in bounds");
        if (!r) continue;
        mEq(r->nameLen, std::string(items[i].name).size(), "name length");
        mCheck(std::string(st.name(*r), r->nameLen) == items[i].name, "name roundtrip");
        mEq(mmf::recSize(*r), items[i].size, "size roundtrip");
        mEq(mmf::recMtime(*r), filetime(i), "mtime roundtrip");
        mCheck((r->attrs & 0x10) == (items[i].dir ? 0x10u : 0x0u), "directory bit roundtrip");
    }
    mCheck(st.record((mmf::RecId)st.header()->count) == nullptr, "record() rejects id == count");

    // Tombstone + version chain.
    mCheck(st.tombstone(ids[2]), "tombstone() succeeds");
    mCheck(mmf::tombstoned(*st.record(ids[2])), "tombstoned() reports it");
    mmf::RecId newer = mmf::INVALID_REC;
    mCheck(st.appendRecord(102, 100, "gamma2.log", 0x80u, 333, 2000, mmf::INVALID_REC, newer, err),
           "append a newer version");
    st.publishBatch();
    mCheck(st.linkVersion(ids[0], newer), "linkVersion() succeeds");
    mEq(st.resolveLive(ids[0]), newer, "resolveLive follows the chain");
    mEq(liveCount(st), 2, "live records after one tombstone");

    mCheck(st.verify().empty(), "verify() reports no violation");
    mCheck(st.flush(err), "flush() succeeds: " + err);
    st.close();

    // Persistence: reopen read-only and check the same content.
    mmf::Store ro;
    mCheck(ro.openReadOnly(path, err), "openReadOnly() succeeds: " + err);
    if (ro.valid()) {
        mEq(ro.header()->count, 4, "count survives reopen");
        mEq(ro.header()->generation, 7, "generation survives reopen");
        mCheck(std::string(ro.name(*ro.record(ids[0])), ro.record(ids[0])->nameLen) == "alpha.txt",
               "name survives reopen");
        mEq(ro.resolveLive(ids[0]), newer, "version chain survives reopen");
    }
    ro.close();
    dropFile(path);
}

// ---------------------------------------------------------------------------
// 3. Path resolution through parent links and the version chain.
// ---------------------------------------------------------------------------
void testPaths(const std::wstring& dir) {
    mGroup("paths");
    const std::wstring path = tempFile(dir, L"paths.db");
    dropFile(path);

    mmf::Store st;
    std::string err;
    st.create(path, 64, 4096, 1, 0, "T:", err);

    mmf::RecId root = mmf::INVALID_REC, a = mmf::INVALID_REC, b = mmf::INVALID_REC,
               c = mmf::INVALID_REC;
    st.appendRecord(10, 10, "root", 0x10, 0, 0, mmf::INVALID_REC, root, err);
    st.publishBatch();
    st.appendRecord(11, 10, "a", 0x10, 0, 0, root, a, err);
    st.publishBatch();
    st.appendRecord(12, 11, "b", 0x10, 0, 0, a, b, err);
    st.publishBatch();
    st.appendRecord(13, 12, "c.txt", 0x80, 5, 0, b, c, err);
    st.publishBatch();

    const std::string p = st.fullPath(c);
    mCheck(p.find("a") != std::string::npos && p.find("b") != std::string::npos,
           "fullPath contains the ancestor names: " + p);
    mCheck(p.size() >= 5 && p.compare(p.size() - 5, 5, "c.txt") == 0, "fullPath ends with the leaf");
    mCheck(st.fullPath(root).find("root") != std::string::npos, "fullPath of a root record");

    // Renaming the middle directory keeps the leaf path coherent (new version).
    mmf::RecId a2 = mmf::INVALID_REC;
    st.appendRecord(11, 10, "a-renamed", 0x10, 0, 0, root, a2, err);
    st.publishBatch();
    mCheck(st.linkVersion(a, a2), "link the renamed directory");
    const std::string p2 = st.fullPath(c);
    mCheck(p2.find("a-renamed") != std::string::npos, "child path follows the rename: " + p2);
    mCheck(st.verify().empty(), "verify() after rename");

    // A row below a deleted directory has no path: fullPath() reports "" so readers drop it
    // instead of showing it under a folder that no longer exists (NTFS emits no delete event
    // for the children of a deleted directory).
    mmf::RecId orphan = mmf::INVALID_REC;
    mCheck(st.appendRecord(14, 12, "d.txt", 0x80, 1, 0, b, orphan, err), "append a row below b");
    mCheck(st.tombstone(b), "tombstone the parent directory record");
    mCheck(st.fullPath(orphan).empty(),
           "a row below a deleted directory has no path: " + st.fullPath(orphan));

    // Dropping a whole subtree (what the builder does for the index directory) leaves the rest
    // of the generation alone.
    mmf::RecId drop = mmf::INVALID_REC, kid1 = mmf::INVALID_REC, kid2 = mmf::INVALID_REC;
    mCheck(st.appendRecord(20, 10, "drop", 0x10, 0, 0, root, drop, err), "append a subtree root");
    mCheck(st.appendRecord(21, 20, "k1.txt", 0x80, 1, 0, drop, kid1, err), "append a row below it");
    mCheck(st.appendRecord(22, 20, "k2.txt", 0x80, 1, 0, drop, kid2, err), "append another row");
    mEq(st.tombstoneSubtree(drop), 3, "tombstone the directory and both rows below it");
    mCheck(st.fullPath(kid1).empty(), "a row of a dropped subtree has no path");
    mCheck(!mmf::tombstoned(*st.record(root)) && !mmf::tombstoned(*st.record(c)),
           "rows outside the dropped subtree stay live");
    st.close();
    dropFile(path);
}

// ---------------------------------------------------------------------------
// 4. Applier: create / rename / write / delete, stats, restart replay.
// ---------------------------------------------------------------------------
void testApplier(const std::wstring& dir) {
    mGroup("applier");
    const std::wstring path = tempFile(dir, L"apply.db");
    dropFile(path);

    mmf::Store st;
    std::string err;
    st.create(path, 256, 8192, 1, 0, "T:", err);
    mmf::RecId root = mmf::INVALID_REC;
    st.appendRecord(1, 1, "root", 0x10, 0, 0, mmf::INVALID_REC, root, err);
    st.publishBatch();

    mmf::Applier ap;
    mCheck(ap.attach(st, err), "attach() builds the frn map: " + err);
    mEq(ap.find(1), root, "attach() maps the existing frn");
    {
        mmf::Ev missing{};
        missing.kind = mmf::Ev::Create; missing.frn = 700; missing.parentFrn = 12345;
        missing.name = "orphan";
        mmf::ApplyStats missingStats;
        mCheck(!ap.apply(missing, missingStats, err), "missing parent must request reconciliation");
        mCheck(ap.find(700) == mmf::INVALID_REC, "missing parent does not publish a record");
        err.clear();
    }

    mmf::ApplyStats stats;
    mmf::Ev         ev;
    ev.kind      = mmf::Ev::Create;
    ev.frn       = 500;
    ev.parentFrn = 1;
    ev.name      = "one.txt";
    ev.attrs     = 0x80;
    ev.size      = 10;
    ev.mtime     = 100;
    mCheck(ap.apply(ev, stats, err), "apply(create): " + err);
    ap.publish();
    mEq(stats.appended, 1, "stats.appended");
    const mmf::RecId r1 = ap.find(500);
    mCheck(r1 != mmf::INVALID_REC, "create registers the frn");
    mEq(mmf::recSize(*st.record(r1)), 10, "create stores the size");

    ev.kind = mmf::Ev::Rename;
    ev.name = "one-renamed.txt";
    mCheck(ap.apply(ev, stats, err), "apply(rename): " + err);
    ap.publish();
    mEq(stats.versioned, 1, "stats.versioned");
    const mmf::RecId r2 = ap.find(500);
    mCheck(r2 != r1 && r2 != mmf::INVALID_REC, "rename creates a new version");
    mEq(st.resolveLive(r1), r2, "old version resolves to the new one");
    mCheck(std::string(st.name(*st.record(r2)), st.record(r2)->nameLen) == "one-renamed.txt",
           "rename stores the new name");

    ev.kind = mmf::Ev::Write;
    ev.size = 4096;
    ev.mtime = 200;
    mCheck(ap.apply(ev, stats, err), "apply(write): " + err);
    ap.publish();
    const mmf::RecId r3 = ap.find(500);
    mCheck(r3 == r2, "a write keeps the same record (no new version)");
    mEq(mmf::recSize(*st.record(r3)), 4096, "write updates the size in place");
    mEq(stats.updated, 1, "stats.updated");
    mEq(stats.versioned, 1, "only the rename created a version");

    ev.kind = mmf::Ev::Delete;
    mCheck(ap.apply(ev, stats, err), "apply(delete): " + err);
    ap.publish();
    mEq(stats.tombstoned, 1, "stats.tombstoned");
    mCheck(mmf::tombstoned(*st.record(ap.find(500) == mmf::INVALID_REC ? r3 : ap.find(500))) ||
               ap.find(500) == mmf::INVALID_REC,
           "delete removes the record from the live set");

    // Re-creating a deleted frn must not resurrect the tombstone.
    ev.kind = mmf::Ev::Create;
    ev.name = "one-again.txt";
    ev.size = 7;
    mCheck(ap.apply(ev, stats, err), "apply(create after delete): " + err);
    ap.publish();
    const mmf::RecId r4 = ap.find(500);
    mCheck(r4 != mmf::INVALID_REC && r4 != r3, "re-create allocates a fresh record");
    mCheck(!mmf::tombstoned(*st.record(r4)), "the fresh record is live");

    // Deleting one directory entry of a hard-linked file must keep the other paths: an event
    // that names a link only drops that link (reconcile removes the exact link it matched).
    {
        mmf::Ev first{};
        first.kind = mmf::Ev::Create; first.frn = 600; first.parentFrn = 1;
        first.name = "link-a.txt"; first.attrs = 0x80;
        mCheck(ap.apply(first, stats, err), "create the first hard link: " + err);
        mmf::Ev      second = first;
        second.name = "link-b.txt";
        mmf::RecId extra = mmf::INVALID_REC;
        mCheck(ap.addLink(second, extra, stats, err), "add a second hard link: " + err);
        mEq(ap.links(600).size(), 2, "both hard links indexed");

        // A write changes the file, so every hard link has to carry the new size/mtime in the
        // same batch instead of waiting for the next reconciliation to re-read the MFT.
        {
            mmf::Ev written = second;
            written.kind    = mmf::Ev::Write;
            written.size    = 8192;
            written.mtime   = filetime(2);
            mCheck(ap.apply(written, stats, err), "write through one hard link: " + err);
            ap.publish();
            size_t synced = 0;
            const auto ids = ap.links(600);
            for (mmf::RecId id : ids)
                if (mmf::recSize(*st.record(id)) == 8192 &&
                    mmf::recMtime(*st.record(id)) == filetime(2))
                    ++synced;
            mEq(synced, ids.size(), "a write updates the size/mtime of every hard link");
        }

        mmf::Ev one  = second;
        one.kind     = mmf::Ev::Delete;
        mCheck(ap.apply(one, stats, err), "delete one hard link: " + err);
        ap.publish();
        mEq(ap.links(600).size(), 1, "the other hard link survives");
        const mmf::RecId live = ap.find(600);
        mCheck(live != mmf::INVALID_REC &&
                   std::string(st.name(*st.record(live)), st.record(live)->nameLen) ==
                       "link-a.txt",
               "the surviving link keeps its name");
    }

    // Different sequence numbers must not refer to the same object.
    mmf::RecId seqId = mmf::INVALID_REC;
    const u64 seqFrn = (0x0011ull << 48) | 4242ull;
    mCheck(st.appendRecord(seqFrn, 1, "seq.txt", 0x80, 1, 0, root, seqId, err),
           "append a sequence-carrying frn");
    st.publishBatch();
    {
        mmf::Applier apSeq;
        mCheck(apSeq.attach(st, err), "attach sequence fixture");
        mmf::ApplyStats sseq;
        mmf::Ev del;
        del.kind = mmf::Ev::Delete;
        del.frn = (0x0010ull << 48) | 4242ull;
        mCheck(apSeq.apply(del, sseq, err), "ignore stale delete");
        mCheck(!mmf::tombstoned(*st.record(seqId)), "stale sequence leaves current record live");
        mEq(sseq.ignored, 1, "stale delete ignored");
        mmf::Ev collision;
        collision.kind = mmf::Ev::Create; collision.frn = (0x0012ull << 48) | 4242ull;
        collision.parentFrn = 1; collision.name = "replacement";
        mCheck(!apSeq.apply(collision, sseq, err), "slot collision requires reconciliation");
        mCheck(!mmf::tombstoned(*st.record(seqId)), "collision preserves existing record");
        del.frn = seqFrn;
        mCheck(apSeq.apply(del, sseq, err), "apply exact delete");
        mCheck(mmf::tombstoned(*st.record(seqId)), "exact sequence deletes record");
    }

    mCheck(st.verify().empty(), "verify() after the event stream");
    st.close();

    // Reopen and replay a second event stream on the persisted store: the frn map
    // and the publish protocol must survive a restart.
    mmf::Store sv;
    if (sv.openForAppend(path, err)) {
        mmf::Applier ap2;
        mCheck(ap2.attach(sv, err), "attach() after reopen: " + err);
        mmf::ApplyStats s2;
        mmf::Ev         e2;
        e2.kind      = mmf::Ev::Create;
        e2.frn       = 900;
        e2.parentFrn = 1;
        e2.name      = "replay.txt";
        e2.attrs     = 0x80;
        e2.size      = 3;
        mCheck(ap2.apply(e2, s2, err), "replay create: " + err);
        e2.kind = mmf::Ev::Write;
        e2.size = 4;
        mCheck(ap2.apply(e2, s2, err), "replay write: " + err);
        e2.kind = mmf::Ev::Rename;
        e2.name = "replay2.txt";
        mCheck(ap2.apply(e2, s2, err), "replay rename: " + err);
        ap2.publish();
        mEq(s2.appended, 2, "replay appends create and rename");
        mEq(s2.versioned, 1, "replay versions the rename");
        mEq(s2.updated, 1, "replay updates the write in place");
        mCheck(sv.verify().empty(), "verify() after the replayed stream: " + sv.verify());

        const mmf::RecId live = ap2.find(900);
        mCheck(live != mmf::INVALID_REC, "the replayed frn is current");
        mCheck(std::string(sv.name(*sv.record(live)), sv.record(live)->nameLen) == "replay2.txt",
               "the replayed record carries the last name");
        mCheck(!mmf::tombstoned(*sv.record(live)), "the replayed record is live");
        sv.close();
    } else {
        mCheck(false, "reopen for replay: " + err);
    }
    dropFile(path);
}

// ---------------------------------------------------------------------------
// 5. ClientIndex: ordering, incremental delta, verify.
// ---------------------------------------------------------------------------
void testReconcile(const std::wstring& dir) {
    mGroup("reconcile");
    {
        ipc::PipeServer server;
        mCheck(server.tryBeginMaintenance(), "maintenance starts without clients");
        mCheck(!server.tryBeginMaintenance(), "maintenance cannot be acquired twice");
        server.endMaintenance();
        mCheck(server.tryBeginMaintenance(), "maintenance is reusable after release");
        server.endMaintenance();
    }
    {
        ipc::PipeServer server;
        server.setAllowAnyClient(true);
        const std::wstring name = L"PrettyTextSrv.test." + std::to_wstring(::GetCurrentProcessId());
        const std::wstring pipe = L"\\\\.\\pipe\\" + name;
        std::string pipeErr;
        mCheck(server.start(name, "", pipeErr), "start isolated pipe server: " + pipeErr);
        HANDLE client = INVALID_HANDLE_VALUE;
        for (int i = 0; i < 100 && client == INVALID_HANDLE_VALUE; ++i) {
            client = ::CreateFileW(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
            if (client == INVALID_HANDLE_VALUE) ::Sleep(10);
        }
        mCheck(client != INVALID_HANDLE_VALUE, "connect isolated pipe client");
        if (client != INVALID_HANDLE_VALUE) {
            for (int i = 0; i < 100 && !server.hasClient(); ++i) ::Sleep(10);
            mCheck(server.hasClient(), "server registers connected client");
            mCheck(!server.tryBeginMaintenance(), "active client blocks maintenance");
            ::CloseHandle(client);
            for (int i = 0; i < 200 && server.hasClient(); ++i) ::Sleep(10);
            mCheck(!server.hasClient(), "disconnected client is released");
        }
        server.stop();
    }
    const std::wstring path = tempFile(dir, L"reconcile.db");
    dropFile(path);
    mmf::Store st;
    std::string err;
    mCheck(st.create(path, 100, 8192, 1, 0, "T:", err), "create reconcile store");
    mmf::RecId root = mmf::INVALID_REC, old = mmf::INVALID_REC;
    st.appendRecord(5, 5, ".", 0x10, 0, 0, mmf::INVALID_REC, root, err);
    const u64 oldFrn = (1ull << 48) | 100;
    const u64 newFrn = (2ull << 48) | 100;
    st.appendRecord(oldFrn, 5, "old", 0x80, 0, 0, root, old, err);
    mmf::Applier ap;
    mCheck(ap.attach(st, err), "attach reconcile fixture");
    std::unordered_map<u64, MftEntry> snapshot;
    MftEntry folder; folder.frn = 50; folder.parentFrn = 5; folder.name = "folder"; folder.attrs = 0x10;
    MftEntry file; file.frn = newFrn; file.parentFrn = 50; file.name = "new.txt";
    MftEntry rootEntry; rootEntry.frn = 5; rootEntry.parentFrn = 5; rootEntry.name = "."; rootEntry.attrs = 0x10;
    snapshot[5] = rootEntry; snapshot[50] = folder; snapshot[100] = file;
    auto read = [&](u64 n, MftEntry& entry, std::string&) {
        auto it = snapshot.find(n);
        if (it == snapshot.end()) return NtfsVolume::RecordState::Absent;
        entry = it->second; return NtfsVolume::RecordState::Present;
    };
    unsigned notifications = 0;
    auto notify = [&](u64, mmf::RecId, mmf::RecId, u64, NtfsVolume::RecordState, const MftEntry&) { ++notifications; };
    mmf::ApplyStats stats;
    mCheck(mmf::reconcileRecords(st, ap, std::vector<u64>{100}, read, notify, stats, err), "reconcile reused slot and missing parent: " + err);
    mCheck(mmf::tombstoned(*st.record(old)), "old sequence removed");
    const mmf::RecId current = ap.find(newFrn);
    mCheck(current != mmf::INVALID_REC && ap.find(50) != mmf::INVALID_REC, "new file and parent added");
    mCheck(st.fullPath(current).find("folder\\new.txt") != std::string::npos, "new path follows parent");
    mEq(notifications, 3, "parent, old link removal and new link notifications");
    snapshot[100].size = 123;
    snapshot[100].mtime = 4096;
    snapshot[100].attrs = 0x20;
    mCheck(mmf::reconcileRecords(st, ap, std::vector<u64>{100}, read, notify, stats, err), "reconcile metadata");
    mEq(mmf::recSize(*st.record(current)), 123, "metadata size updated");
    snapshot[100].size = 0; snapshot[100].mtime = 0; snapshot[100].attrs = 0;
    mCheck(mmf::reconcileRecords(st, ap, std::vector<u64>{100}, read, notify, stats, err), "reconcile zero metadata");
    mEq(mmf::recSize(*st.record(current)), 0, "zero size is applied");
    mEq(mmf::recMtime(*st.record(current)), 0, "zero time is applied");
    mEq(st.record(current)->attrs, 0, "zero attributes are applied");
    snapshot[100].names = {{50, "new.txt"}, {5, "alias.txt"}};
    mCheck(mmf::reconcileRecords(st, ap, std::vector<u64>{100}, read, notify, stats, err), "add hard link");
    mEq(ap.links(newFrn).size(), 2, "both hard-link paths indexed");
    st.publishBatch();
    mCheck(st.flush(err), "flush hard links");
    {
        mmf::ClientIndex ci;
        mCheck(ci.open(path, err), "client opens hard links");
        mEq(ci.size(), 4, "client index retains both hard-link paths");
        ci.close();
    }
    mmf::Applier reopened;
    mCheck(reopened.attach(st, err), "rebuild hard-link map after restart");
    mEq(reopened.links(newFrn).size(), 2, "restart preserves both links");
    snapshot[100].names = {{5, "alias.txt"}};
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{100}, read, notify, stats, err), "remove one hard link");
    mEq(reopened.links(newFrn).size(), 1, "one hard-link path remains");
    mCheck(st.fullPath(reopened.find(newFrn)).find("alias.txt") != std::string::npos, "surviving link has correct path");

    // A directory moved below a parent this volume does not index has to keep its row: it is
    // the only anchor the children have, so dropping it would orphan the whole subtree until
    // the next rebuild.
    MftEntry moved;
    moved.frn = 200; moved.parentFrn = 5; moved.name = "moved-from"; moved.attrs = 0x10;
    snapshot[200] = moved;
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{200}, read, notify, stats, err),
           "reconcile a directory: " + err);
    mCheck(reopened.find(200) != mmf::INVALID_REC, "the directory is indexed");
    snapshot[200].parentFrn = 7777;                 // a parent that never shows up
    snapshot[200].name      = "moved";
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{200}, read, notify, stats, err),
           "reconcile a move below an unindexed parent: " + err);
    const mmf::RecId movedId = reopened.find(200);
    mCheck(movedId != mmf::INVALID_REC, "the moved directory keeps its row");
    mCheck(st.fullPath(movedId).find("moved") != std::string::npos,
           "the moved directory keeps a path: " + st.fullPath(movedId));
    const u64 versionsAfterMove = st.header()->count;
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{200}, read, notify, stats, err),
           "re-reconcile the blocked move: " + err);
    mEq(st.header()->count, versionsAfterMove, "a blocked move is not versioned again");
    MftEntry kid;
    kid.frn = 300; kid.parentFrn = 200; kid.name = "kid.txt";
    snapshot[300] = kid;
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{300}, read, notify, stats, err),
           "reconcile a child of the moved directory: " + err);
    mCheck(st.fullPath(reopened.find(300)).find("moved\\kid.txt") != std::string::npos,
           "the child follows the moved directory: " + st.fullPath(reopened.find(300)));

    snapshot.erase(100);
    mCheck(mmf::reconcileRecords(st, reopened, std::vector<u64>{100}, read, notify, stats, err), "reconcile deletion");
    mCheck(reopened.find(newFrn) == mmf::INVALID_REC, "deleted record removed");
    auto failRead = [&](u64, MftEntry&, std::string& e) { e = "read failed"; return NtfsVolume::RecordState::Error; };
    mCheck(!mmf::reconcileRecords(st, ap, std::vector<u64>{50}, failRead, notify, stats, err), "read failure rejects batch");
    mCheck(ap.find(50) != mmf::INVALID_REC, "read failure does not delete record");
    st.close(); dropFile(path);
}

void testClientIndex(const std::wstring& dir) {
    mGroup("client index");
    const std::wstring path = tempFile(dir, L"client.db");
    dropFile(path);

    mmf::Store st;
    std::string err;
    st.create(path, 4096, 262144, 1, 0, "T:", err);
    mmf::RecId root = mmf::INVALID_REC;
    st.appendRecord(5, 5, ".", 0x10, 0, 0, mmf::INVALID_REC, root, err);
    st.publishBatch();
    const char* names[] = { "delta.txt", "Alpha", "beta", "alpha", "Gamma.bin", "03.txt" };
    std::vector<mmf::RecId> ids;
    for (int i = 0; i < 6; ++i) {
        mmf::RecId out = mmf::INVALID_REC;
        // parentFrn is the parent's complete file reference; the root record above has frn 5.
        st.appendRecord((u64)(100 + i), 5, names[i], 0x80, (u64)i, 0, root, out, err);
        ids.push_back(out);
    }
    // A file below a directory whose record was deleted: the child record stays live (NTFS
    // sends no delete event for it) but no path reaches it, so neither fullPath() nor the
    // ordered index may show it.
    mmf::RecId doomedDir = mmf::INVALID_REC, doomedFile = mmf::INVALID_REC;
    st.appendRecord(200, 5, "gone", 0x10, 0, 0, root, doomedDir, err);
    st.appendRecord(201, 200, "orphan.txt", 0x80, 1, 0, doomedDir, doomedFile, err);
    mCheck(st.tombstone(doomedDir), "tombstone the record of the deleted directory");
    st.publishBatch();
    mCheck(st.flush(err), "flush before mapping read-only");
    st.close();

    mmf::ClientIndex ci;
    mCheck(ci.open(path, err), "ClientIndex::open() succeeds: " + err);
    if (!ci.store().valid()) return;
    mEq(ci.size(), 7, "index holds root + 6 files");
    mCheck(ci.verify().empty(), "index verify(): " + ci.verify());

    // Order must be strictly increasing under the exposed comparator.
    std::vector<mmf::RecId> walk;
    ci.forEach([&](mmf::RecId id) { walk.push_back(id); });
    mEq(walk.size(), ci.size(), "forEach visits every id");
    bool ordered = true;
    for (size_t i = 1; i < walk.size(); ++i)
        if (ci.compare(walk[i - 1], walk[i]) >= 0) ordered = false;
    mCheck(ordered, "the name index is strictly increasing");

    // rank -> id must agree with the walk.
    bool ranksAgree = true;
    for (size_t i = 0; i < walk.size(); ++i)
        if (ci.idAt(i) != walk[i]) ranksAgree = false;
    mCheck(ranksAgree, "idAt(rank) agrees with forEach");

    // Folded compare: "Alpha" and "alpha" sort next to each other.
    const mmf::RecId alphaUpper = ids[1];
    const mmf::RecId alphaLower = ids[3];
    mCheck(std::abs(ci.compare(alphaUpper, alphaLower)) > 0, "case variants compare by tie-break");
    mCheck(ci.isCurrent(alphaUpper) && ci.isCurrent(alphaLower), "both case variants are current");

    // Delta: drop one live id, add a superseded version (must be ignored).
    mmf::Store ap;
    mCheck(ap.openForAppend(path, err), "reopen for append: " + err);
    mmf::RecId newer = mmf::INVALID_REC;
    ap.appendRecord(105, 5, "Gamma.bin", 0x80, 99, 0, root, newer, err);
    ap.publishBatch();
    ap.linkVersion(ids[4], newer);
    mCheck(ap.flush(err), "flush the delta");
    ap.close();

    const size_t before = ci.size();
    ci.applyDelta({ newer }, { ids[4] });
    mEq(ci.size(), before, "delta keeps the size (one in, one out)");
    mCheck(ci.isCurrent(newer), "the new version is current");
    mCheck(!ci.isCurrent(ids[4]), "the old version is not current");
    mCheck(ci.verify().empty(), "index verify() after delta: " + ci.verify());

    ci.rebuild();
    mEq(ci.size(), before, "rebuild reproduces the same size");
    mCheck(ci.verify().empty(), "index verify() after rebuild");

    // Name / path helpers resolve through the chain.
    std::string nm;
    mCheck(ci.nameOf(newer, nm) && nm == "Gamma.bin", "nameOf resolves the current version");
    mCheck(ci.fullPathOf(newer).find("Gamma.bin") != std::string::npos, "fullPathOf resolves");
    mCheck(ci.fullPathOf(doomedFile).empty(), "a row below a deleted directory has no path");
    ci.close();
    dropFile(path);
}

// ---------------------------------------------------------------------------
// 5b. BlockIndex: thin blocks must merge without corrupting the parallel
//     firstKeys_/prefix_ arrays.
//     Regression: the merge-forward path used to resync before erasing the
//     parallel entries, which shifted every later entry by one (locateBlock/at
//     then returned the wrong block). No existing test thinned a block below
//     kCap/4, so it stayed hidden.
// ---------------------------------------------------------------------------
void checkIndexWalk(const mmf::BlockIndex& idx, u64 size, const std::string& what) {
    mEq(idx.size(), size, what + ": size");
    std::vector<uint32_t> walk;
    idx.toVector(walk);
    bool ordered = true;
    for (size_t i = 1; i < walk.size(); ++i)
        if (walk[i - 1] >= walk[i]) ordered = false;
    mCheck(ordered, what + ": ids stay strictly ordered");
    bool ranks = true;
    for (size_t i = 0; i < walk.size(); ++i)
        if (idx.at(i) != walk[i]) ranks = false;
    mCheck(ranks, what + ": at(rank) agrees with the walk");
    mCheck(idx.verify().empty(), what + ": verify() " + idx.verify());
}

void testBlockIndex() {
    mGroup("block index merge");
    const u32             cap  = (u32)mmf::BlockIndex::kCap;
    const mmf::BlockIndex::Less less = [](uint32_t a, uint32_t b) { return a < b; };

    // Case 1: [cap][cap][300] -> thin the middle block until it merges FORWARD.
    mmf::BlockIndex fwd;
    fwd.setLess(less);
    {
        std::vector<uint32_t> ids;
        for (u32 i = 0; i < cap * 2 + 300; ++i) ids.push_back(i);
        fwd.rebuild(ids);
    }
    mEq(fwd.blocks(), 3, "rebuild packs three blocks");
    u32  removed = 0;
    bool ok      = true;
    for (u32 i = cap; i < cap * 2 && fwd.blocks() > 2; ++i, ++removed)
        if (!fwd.erase(i)) ok = false;
    mCheck(ok, "every id of the middle block is erasable");
    mEq(fwd.blocks(), 2, "a thin middle block merges with its successor");
    checkIndexWalk(fwd, (u64)cap * 2 + 300 - removed, "merge forward");
    // Survivors are [0, cap) and [cap*2-255, cap*2+300).
    mEq(fwd.at(cap), (u64)cap * 2 - 255, "rank cap lands on the merged block's first id");
    mEq(fwd.at(fwd.size() - 1), (u64)cap * 2 + 299, "the last rank is the highest id");

    // Case 2: [cap][cap] -> make both thin; the last block merges BACKWARD.
    mmf::BlockIndex bwd;
    bwd.setLess(less);
    {
        std::vector<uint32_t> ids;
        for (u32 i = 0; i < cap * 2; ++i) ids.push_back(i);
        bwd.rebuild(ids);
    }
    mEq(bwd.blocks(), 2, "rebuild packs two blocks");
    u32 gone = 0;
    ok       = true;
    for (u32 i = 0; i + 1 < cap; ++i, ++gone)               // leave one id in block 0
        if (!bwd.erase(i)) ok = false;
    for (u32 i = cap; i < cap * 2 && bwd.blocks() > 1; ++i, ++gone)
        if (!bwd.erase(i)) ok = false;
    mCheck(ok, "every id of both blocks is erasable");
    mEq(bwd.blocks(), 1, "a thin last block merges with its predecessor");
    checkIndexWalk(bwd, (u64)cap * 2 - gone, "merge backward");
    mEq(bwd.at(0), cap - 1, "the survivor of block 0 keeps rank 0");
    mEq(bwd.at(bwd.size() - 1), (u64)cap * 2 - 1, "the last rank is unchanged");

    // Case 3: erasing every id of a block removes the block and rebases the prefixes
    // of the blocks behind it.
    mmf::BlockIndex zapped;
    zapped.setLess(less);
    {
        std::vector<uint32_t> ids;
        for (u32 i = 0; i < cap * 2; ++i) ids.push_back(i);
        zapped.rebuild(ids);
    }
    ok = true;
    for (u32 i = 0; i < cap; ++i)
        if (!zapped.erase(i)) ok = false;
    mCheck(ok, "the whole first block is erasable");
    mEq(zapped.blocks(), 1, "an emptied block is dropped");
    checkIndexWalk(zapped, cap, "emptied block");
    mEq(zapped.at(0), cap, "rank 0 rebases to the next block's first id");
}

// ---------------------------------------------------------------------------
// 6. Scale: the ordered index must stay usable at the fixture size.
// ---------------------------------------------------------------------------
void testScale(const std::wstring& dir, u32 records) {
    mGroup("scale");
    const std::wstring path = tempFile(dir, L"scale.db");
    dropFile(path);

    const u32 n = std::max<u32>(records, 5000);
    mmf::Store st;
    std::string err;
    if (!st.create(path, (u64)n * 2 + 4096, (u64)n * 64 + 65536, 1, 0, "T:", err)) {
        mCheck(false, "create the scale generation: " + err);
        return;
    }
    mmf::RecId root = mmf::INVALID_REC;
    st.appendRecord(5, 5, ".", 0x10, 0, 0, mmf::INVALID_REC, root, err);
    for (u32 i = 0; i < n; ++i) {
        char nm[32];
        std::snprintf(nm, sizeof(nm), "file_%06u.dat", i);
        mmf::RecId out = mmf::INVALID_REC;
        if (!st.appendRecord(100 + i, 5, nm, 0x80, i, 0, root, out, err)) {
            mCheck(false, "append at scale: " + err);
            break;
        }
    }
    st.publishBatch();
    st.flush(err);
    st.close();

    mmf::ClientIndex ci;
    const double t0 = (double)::GetTickCount64();
    mCheck(ci.open(path, err), "open the scale generation: " + err);
    const double ms = (double)::GetTickCount64() - t0;
    logMsg("  index %u records: %.0f ms, %zu blocks, %.1f MB\n", (unsigned)n, ms, ci.blocks(),
           (double)ci.bytes() / (1024.0 * 1024.0));
    mEq(ci.size(), (u64)n + 1, "the index holds every record");
    mCheck(ms <= 2000.0 + (double)n / 1000.0 * 10.0, "index build within budget");
    mCheck(ci.verify().empty(), "scale index verifies");
    std::vector<mmf::RecId> walk;
    ci.forEach([&](mmf::RecId id) { walk.push_back(id); });
    mEq(walk.size(), ci.size(), "scale walk visits every id");
    ci.close();
    dropFile(path);
}

} // namespace

// Declared in tests.h; called from prettytextSrvMain() for `--tests`.
int runMmf(u32 records, bool verbose) {
    g_mmfVerbose = verbose;
    g_mmfPass = g_mmfFail = 0;
    logMsg("\n-- mapping (EVCM1) tests --\n");
    std::fflush(stdout);

    const std::wstring dir = tempDir();
    testFormat();
    testStore(dir);
    testPaths(dir);
    testApplier(dir);
    testReconcile(dir);
    testClientIndex(dir);
    testBlockIndex();
    testScale(dir, records);

    logMsg("%d mapping checks passed, %d failed\n", g_mmfPass, g_mmfFail);
    std::fflush(stdout);
    return g_mmfFail;
}

} // namespace tests
} // namespace pti

#endif // PRETTYTEXT_SRV_ENABLE_TESTS
