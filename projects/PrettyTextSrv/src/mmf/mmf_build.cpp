// common.h first: it pulls windows.h and the CRT time headers in the order they need.
#include "../common.h"

#include "mmf_build.h"

#include "mmf_store.h"

#include "../mft.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <vector>

namespace pti {
namespace mmf {

namespace {

// FRN keys are compared on the 48-bit record number: the stored `frn` carries the
// sequence in the high 16 bits, while $FILE_NAME's parent reference is already the
// plain record number (mft.cpp masks it), so both sides are masked here.
constexpr u64 kFrnMask = 0x0000FFFFFFFFFFFFull;

// First guess for the name arena, in bytes per MFT record slot. Observed volumes sit at
// 16-30 B/record; the arena grows (1.25x + 1 MiB) while scanning, so a low guess only
// costs a few remaps and a high one costs disk.
constexpr u64 kNameBytesPerRecord = 16;
constexpr u64 kNameMinCapacity    = 1u << 20;

// "\\\\.\\C:" -> "C:" (the label stored in the header).
std::string labelOf(const std::wstring& device) {
    if (device.size() >= 2 && device.back() == L':') {
        std::string label(1, (char)device[device.size() - 2]);
        label += ':';
        return label;
    }
    logErr("mmf: cannot derive a volume label from %ls\n", device.c_str());
    return std::string("?");
}

// Fallback when the volume cannot report its MFT size: count in one extra pass. Only
// used when FSCTL_GET_NTFS_VOLUME_DATA is unavailable, so the normal path is one pass.
bool countVolume(const std::wstring& device, u64& records, u64& names, std::string& err) {
    NtfsVolume vol;
    if (!vol.open(device, err)) return false;
    records = 0;
    names   = 0;
    const bool ok = vol.enumerate(
        [&](const MftEntry& e) {
            ++records;
            names += e.name.size();
        },
        err);
    return ok;
}

// Appends every record of the volume, growing the name arena when it runs out.
int fillVolume(const std::wstring& device, NtfsVolume& vol, Store& st, std::vector<RecId>& byRec,
               u64& grown, std::string& err) {
    if (!vol.open(device, err)) return 1;
    logMsg("mmf: indexing the MFT of %ls ...\n", device.c_str());

    bool appendOk  = true;
    bool truncated = false;
    const bool ok = vol.enumerate(
        [&](const MftEntry& e) {
            if (!appendOk) return;
            std::string e2;

            std::vector<MftName> names = e.names;
            if (names.empty()) names.push_back({e.parentFrn, e.name});
            for (const auto& name : names) {
                const Header* h = st.header();
                // The record array cannot grow once the generation is mapped (readers map a
                // fixed size), and hard links make the row count independent of the slot count
                // the capacity was estimated from. Publishing the rows indexed so far beats
                // failing the volume at every service start.
                if (h->count >= h->recordsCapacity) {
                    logErr("mmf: %ls: record capacity (%llu) exhausted; publishing a truncated "
                           "generation\n",
                           device.c_str(), (unsigned long long)h->recordsCapacity);
                    truncated = true;
                    appendOk  = false;
                    return;
                }
                const u64 need = h->arenaSize + name.name.size();
                if (need > h->namesCapacity) {
                    u64 want = h->namesCapacity + h->namesCapacity / 8 + kNameMinCapacity;
                    while (want < need) want += want / 8 + kNameMinCapacity;
                    if (!st.growNames(want, e2)) {
                        // Not a capacity problem: the mapping could not be re-created.
                        logErr("mmf: grow names failed: %s\n", e2.c_str());
                        appendOk = false; return;
                    }
                    ++grown;
                }
                RecId out = INVALID_REC;
                if (!st.appendRecord(e.frn, name.parentFrn, name.name, e.attrs, e.size, e.mtime,
                                     INVALID_REC, out, e2)) {
                    logErr("mmf: append failed: %s\n", e2.c_str());
                    appendOk = false; return;
                }
                const u64 n = e.frn & kFrnMask;
                if (n < byRec.size() && byRec[(size_t)n] == INVALID_REC) byRec[(size_t)n] = out;
            }
        },
        err);
    // The handle stays open: the parent repair below re-reads individual records from it.
    if (!ok) {
        logErr("%ls enumeration failed: %s\n", device.c_str(), err.c_str());
        return 1;
    }
    if (!appendOk && !truncated) {
        err = "the generation could not be filled";
        return 1;
    }
    const NtfsVolume::EnumerateStats st2 = vol.stats();
    logMsg("mmf: %ls: unindexed base records: no name %llu, DOS name only %llu,"
           " unresolved %llu (of which %llu corrupt record(s))\n",
           device.c_str(), (unsigned long long)st2.skipNoName,
           (unsigned long long)st2.skipDosOnly,
           (unsigned long long)st2.skipOther,
           (unsigned long long)st2.invalidRecords);
    logMsg("mmf: %ls: %llu slot(s), %llu in use, %llu indexed base record(s),"
           " %llu extension record(s), %llu unindexed base record(s), %llu with several names\n",
           device.c_str(), (unsigned long long)st2.slots, (unsigned long long)st2.inUse,
           (unsigned long long)st2.indexed, (unsigned long long)st2.extensionRecords,
           (unsigned long long)(st2.inUse - st2.indexed - st2.extensionRecords),
           (unsigned long long)st2.multiName);
    if (st2.unreadableBytes)
        logErr("mmf: %ls: %llu byte(s) of the $MFT could not be read; those records are "
               "missing from this generation\n",
               device.c_str(), (unsigned long long)st2.unreadableBytes);
    if (st2.partialRecords)
        logErr("mmf: %ls: %llu record(s) indexed with partial attributes (their "
               "$ATTRIBUTE_LIST extension record was unreadable or reused)\n",
               device.c_str(), (unsigned long long)st2.partialRecords);
    return 0;
}

// Tombstones the rows of the directory that holds the index files (the generation being built,
// the journal marks, the token/stop markers and the log). Returns the number of rows dropped.
// A directory that cannot be resolved is reported: silently indexing the service's own files is
// what this function exists to prevent.
u64 dropIndexDirectory(Store& st, const std::wstring& outPath, u32 volumeSerial,
                       const std::vector<RecId>& byRec) {
    std::wstring dir = outPath;
    const size_t sep = dir.find_last_of(L"\\/");
    if (sep == std::wstring::npos) {
        logErr("mmf: cannot derive the index directory from %ls\n", outPath.c_str());
        return 0;
    }
    dir.erase(sep);

    HANDLE h = ::CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        logErr("mmf: cannot open the index directory %ls (%s); its files stay in the index\n",
               dir.c_str(), lastErrorText(::GetLastError()).c_str());
        return 0;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = ::GetFileInformationByHandle(h, &info);
    const DWORD error = ok ? ERROR_SUCCESS : ::GetLastError();
    ::CloseHandle(h);
    if (!ok) {
        logErr("mmf: cannot query the index directory %ls (%s); its files stay in the index\n",
               dir.c_str(), lastErrorText(error).c_str());
        return 0;
    }
    if (info.dwVolumeSerialNumber != volumeSerial) return 0;   // the index lives on another volume

    const u64    number = ((u64)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    const RecId  rec    = number < byRec.size() ? byRec[(size_t)number] : INVALID_REC;
    const Record* row   = rec == INVALID_REC ? nullptr : st.record(rec);
    if (!row) {
        logMsg("mmf: the index directory is not part of this generation\n");
        return 0;
    }
    if (row->nameLen == 1 && st.name(*row)[0] == '.') {
        // An index directory that is the volume root would drop the whole volume.
        logErr("mmf: %ls is the volume root; its subtree stays indexed\n", dir.c_str());
        return 0;
    }
    return st.tombstoneSubtree(rec);
}

} // namespace

int buildGeneration(const std::wstring& device, const std::wstring& outPath, bool publish) {
    std::string err;

    // One pass only: the file system knows how many MFT record slots exist, which is an
    // upper bound of the records a scan can return (it includes the free slots), so the
    // record array can be sized without enumerating first.
    NtfsVolume probe;
    if (!probe.open(device, err)) {
        logErr("mmf: open %ls failed: %s\n", device.c_str(), err.c_str());
        return 1;
    }
    const u32 serial = probe.volumeSerial();
    u64       slots  = probe.recordSlotCount();
    probe.close();

    // In-use records are a subset of the MFT's allocated slots, so `slots` is already an
    // upper bound and no counting pass is needed. The margin is the headroom for the
    // renames/creates that happen before the next rebuild (this array cannot grow at
    // runtime: readers map a fixed size).
    u64 recordsCapacity = slots + std::max<u64>(slots / 2, 65536);
    u64 namesCapacity   = std::max<u64>(slots * kNameBytesPerRecord, kNameMinCapacity);
    u64 slotBound       = slots;          // upper bound of the record-number key space
    if (slots == 0) {
        // No FSCTL support (or a volume that cannot report its MFT): fall back to
        // counting, which costs a second pass but keeps the build correct.
        logMsg("mmf: %ls does not report its MFT size; counting first\n", device.c_str());
        u64 records = 0, names = 0;
        if (!countVolume(device, records, names, err) || records == 0) {
            logErr("mmf: counting %ls failed: %s\n", device.c_str(), err.c_str());
            return 1;
        }
        recordsCapacity = records + records / 2;
        namesCapacity   = std::max<u64>(names + names / 2, kNameMinCapacity);
        // Record numbers are not bounded by the in-use count (holes from deleted files),
        // so give the array room for the ~1.6x spread observed on real volumes.
        slotBound = recordsCapacity * 2;
    }

    // Build into a temporary file and publish it with one rename: a GUI that happens to
    // look into the directory never sees a half-built (or growing) generation.
    const std::wstring tmpPath = outPath + L".building";
    ::DeleteFileW(tmpPath.c_str());

    u64 generation = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&generation), sizeof(generation),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 || generation == 0) {
        logErr("mmf: cannot generate database identity\n"); return 1;
    }
    Store st;
    if (!st.create(tmpPath, recordsCapacity, namesCapacity, generation, serial,
                   labelOf(device), err)) {
        logErr("mmf: create failed: %s\n", err.c_str());
        return 1;
    }

    // record number -> RecId, exactly like the Applier's table: the key space is the MFT
    // slot range, so a flat array (4 B/slot) replaces the hash table the build used before.
    std::vector<RecId> byRec((size_t)slotBound + 1024, INVALID_REC);
    u64                grown = 0;
    NtfsVolume vol;
    if (fillVolume(device, vol, st, byRec, grown, err) != 0) {
        st.close();
        ::DeleteFileW(tmpPath.c_str());
        return 1;
    }

    // Resolve parent links now that every (frn -> RecId) is known. A directory that the
    // sequential scan missed leaves its children pointing at an unknown FRN - re-read exactly
    // those records instead of treating the children as orphans (a few rounds cover a chain of
    // them).
    {
        size_t     recovered    = 0;
        size_t     missingTotal = 0;
        size_t     readFailed   = 0;
        for (int round = 0; round < 4; ++round) {
            std::vector<u64> missing;
            for (u64 id = 0; id < st.header()->count; ++id) {
                const Record* r = st.record((RecId)id);
                if (!r || !r->parentFrn) continue;
                const u64 pn = r->parentFrn & kFrnMask;
                if (pn < byRec.size() && byRec[(size_t)pn] != INVALID_REC) continue;
                if (std::find(missing.begin(), missing.end(), pn) == missing.end())
                    missing.push_back(pn);
            }
            if (round == 0) missingTotal = missing.size();
            if (missing.empty()) break;
            size_t added = 0;
            for (const u64 pn : missing) {
                MftEntry e;
                if (!vol.readRecord(pn, e)) {
                    if (readFailed < 8)
                        logMsg("mmf: parent record %llu unreadable/unparsable\n",
                               (unsigned long long)pn);
                    ++readFailed;
                    continue;
                }
                if (e.name.empty()) continue;
                RecId       out = INVALID_REC;
                std::string e3;
                if (!st.appendRecord(e.frn, e.parentFrn, e.name, e.attrs, e.size, e.mtime,
                                     INVALID_REC, out, e3))
                    continue;
                const u64 n = e.frn & kFrnMask;
                if (n >= byRec.size()) byRec.resize((size_t)n + 1, INVALID_REC);
                byRec[(size_t)n] = out;
                ++added;
            }
            recovered += added;
            if (added == 0) break;
        }
        logMsg("mmf: parent repair: %llu missing, %llu recovered, %llu unreadable\n",
               (unsigned long long)missingTotal, (unsigned long long)recovered,
               (unsigned long long)readFailed);
    }

    vol.close();

    u64 orphans = 0;
    const u64 count = st.header()->count;
    for (RecId id = 0; id < (RecId)count; ++id) {
        Record* r = st.mutableRecord(id);
        if (!r || tombstoned(*r)) continue;
        const u64   pn = r->parentFrn & kFrnMask;
        const RecId p  = pn < byRec.size() ? byRec[(size_t)pn] : INVALID_REC;
        const Record* parent = p == INVALID_REC ? nullptr : st.record(p);
        r->parent = (!parent || parent->frn != r->parentFrn || p == id) ? INVALID_REC : p;
        // A file whose directory is gone is an orphan that no path reaches (NTFS keeps such
        // records until the space is reused). Tombstone it: it has no real path, and keeping it
        // would show up as "C:\name" in the list. The volume root keeps
        // its own record.
        if (r->parent == INVALID_REC) {
            const char* nm = st.name(*r);
            if (!(r->nameLen == 1 && nm[0] == '.')) {
                st.tombstone(id);
                ++orphans;
            }
        }
    }
    if (orphans)
        logMsg("mmf: tombstoned %llu orphan record(s) (parent gone)\n",
               (unsigned long long)orphans);

    // The generation itself, the journal marks and the log live in the database directory.
    // They are not user files, and the generation being built is one of them, so the whole
    // directory subtree is tombstoned before the record map below is released.
    {
        const u64 dropped = dropIndexDirectory(st, outPath, serial, byRec);
        if (dropped)
            logMsg("mmf: %llu row(s) inside the index directory are not indexed\n",
                   (unsigned long long)dropped);
    }
    byRec.clear();
    byRec.shrink_to_fit();

    st.publishBatch();
    if (!st.flush(err)) logErr("mmf: flush failed: %s\n", err.c_str());

    const Header*     h    = st.header();
    const std::string verr = st.verify();
    logMsg("mmf: %llu records / %llu slots, names %llu/%llu B, committed=%llu mapped=%llu, "
           "upd=%llu, grew names %llu time(s)\n",
           (unsigned long long)h->count, (unsigned long long)slots,
           (unsigned long long)h->arenaSize, (unsigned long long)h->namesCapacity,
           (unsigned long long)h->committedLength, (unsigned long long)h->mappedLength,
           (unsigned long long)h->updateVersion, (unsigned long long)grown);
    st.close();

    if (!verr.empty()) {
        logErr("mmf: verify failed: %s\n", verr.c_str());
        ::DeleteFileW(tmpPath.c_str());
        return 2;
    }
    if (!publish) {
        // The service publishes every volume at once once all of them are built, so a client
        // never maps a half set of generation files.
        logMsg("mmf: generation built, awaiting publish: %ls\n", tmpPath.c_str());
        return 0;
    }
    if (!::MoveFileExW(tmpPath.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        logErr("mmf: publishing %ls failed: %s\n", outPath.c_str(),
               lastErrorText(::GetLastError()).c_str());
        ::DeleteFileW(tmpPath.c_str());
        return 2;
    }
    logMsg("mmf: generation written to %ls\n", outPath.c_str());
    return 0;
}

bool publishGeneration(const std::wstring& outPath, std::string& err) {
    const std::wstring tmpPath = outPath + L".building";
    if (::GetFileAttributesW(tmpPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "no freshly built generation for " + toUtf8(outPath);
        return false;
    }
    if (!::MoveFileExW(tmpPath.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        err = "publishing " + toUtf8(outPath) + " failed: " + lastErrorText(::GetLastError());
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    logMsg("mmf: generation published to %ls\n", outPath.c_str());
    return true;
}

} // namespace mmf
} // namespace pti
