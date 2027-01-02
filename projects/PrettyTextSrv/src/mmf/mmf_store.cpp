#include "mmf_store.h"

#include "../common.h"

#include <atomic>
#include <cstring>

namespace pti {
namespace mmf {

namespace {

// Creates every missing directory on the way to `file` (D:/a/b/x.db -> D:/a/b).
void ensureParentDirs(const std::wstring& file) {
    for (size_t i = 1; i < file.size(); ++i) {
        const wchar_t c = file[i];
        if (c != L'\\' && c != L'/') continue;
        const std::wstring sub = file.substr(0, i);
        if (sub.size() <= 2) continue;                       // "D:" / "D:/"
        if (sub.size() == 3 && sub[1] == L':') continue;
        ::CreateDirectoryW(sub.c_str(), nullptr);
    }
}

} // namespace

namespace {

// Release/acquire helper: the publish order (record -> name -> arenaSize -> count)
// only has to be seen in that order by readers; on x86 a compiler barrier plus
// the interlocked stores below is enough.
inline void releaseFence() { std::atomic_thread_fence(std::memory_order_release); }
// The project is C++17, so no std::atomic_ref. These are aligned 8-byte fields and
// Interlocked* carries a full barrier, which is all the publish order needs.
inline void storeU64(u64& field, u64 value) {
    ::InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&field), (LONG64)value);
}

} // namespace

bool Store::create(const std::wstring& path, u64 recordsCapacity, u64 namesCapacity, u64 generation,
                   u32 serial, const std::string& label, std::string& err) {
    close();
    if (recordsCapacity == 0 || namesCapacity == 0) { err = "capacity must be > 0"; return false; }

    const u64 namesOffset = namesOffsetFor(recordsCapacity);
    const u64 fileSize    = namesOffset + namesCapacity;

    ensureParentDirs(path);
    hFile_ = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile_ == INVALID_HANDLE_VALUE) {
        err = "create index file failed: " + lastErrorText(::GetLastError());
        return false;
    }
    // Pre-allocate: the section size is fixed at CreateFileMapping time.
    LARGE_INTEGER li{};
    li.QuadPart = (LONGLONG)fileSize;
    if (!::SetFilePointerEx(hFile_, li, nullptr, FILE_BEGIN) || !::SetEndOfFile(hFile_)) {
        err = "preallocate failed: " + lastErrorText(::GetLastError());
        close();
        return false;
    }
    hMap_ = ::CreateFileMappingW(hFile_, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    if (!hMap_) { err = "CreateFileMapping failed: " + lastErrorText(::GetLastError()); close(); return false; }
    base_ = ::MapViewOfFile(hMap_, FILE_MAP_WRITE, 0, 0, 0);
    if (!base_) { err = "MapViewOfFile failed: " + lastErrorText(::GetLastError()); close(); return false; }
    readOnly_ = false;

    Header* h = header();
    Header tmp{};
    std::memcpy(tmp.magic, kMagic, 8);
    tmp.version         = kVersion;
    tmp.layoutHash      = layoutHash();
    tmp.generation      = generation;
    tmp.count           = 0;
    tmp.arenaSize       = 0;
    tmp.epoch           = 0;
    tmp.recordsCapacity = recordsCapacity;
    tmp.namesCapacity   = namesCapacity;
    tmp.recordsOffset   = kRecordsOffset;
    tmp.namesOffset     = (u32)namesOffset;
    tmp.serial          = serial;
    tmp.labelLen        = (u32)std::min<size_t>(label.size(), sizeof(tmp.label));
    std::memcpy(tmp.label, label.data(), tmp.labelLen);
    tmp.updateVersion   = 0;
    tmp.committedLength = namesOffset;
    tmp.mappedLength    = fileSize;
    *h = tmp;
    return flush(err);
}

bool Store::openForAppend(const std::wstring& path, std::string& err) {
    close();
    hFile_ = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile_ == INVALID_HANDLE_VALUE) {
        err = "open index file failed: " + lastErrorText(::GetLastError());
        return false;
    }
    hMap_ = ::CreateFileMappingW(hFile_, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    if (!hMap_) { err = "CreateFileMapping(rw) failed: " + lastErrorText(::GetLastError()); close(); return false; }
    base_ = ::MapViewOfFile(hMap_, FILE_MAP_WRITE, 0, 0, 0);
    if (!base_) { err = "MapViewOfFile(rw) failed: " + lastErrorText(::GetLastError()); close(); return false; }
    readOnly_ = false;

    const Header* h = header();
    if (std::memcmp(h->magic, kMagic, 8) != 0 || h->version != kVersion ||
        h->layoutHash != layoutHash()) {
        err = "index layout mismatch (rebuild required)";
        close();
        return false;
    }
    return true;
}

bool Store::openReadOnly(const std::wstring& path, std::string& err) {
    close();
    hFile_ = ::CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile_ == INVALID_HANDLE_VALUE) {
        err = "open index file (ro) failed: " + lastErrorText(::GetLastError());
        return false;
    }
    hMap_ = ::CreateFileMappingW(hFile_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap_) { err = "CreateFileMapping(ro) failed: " + lastErrorText(::GetLastError()); close(); return false; }
    base_ = ::MapViewOfFile(hMap_, FILE_MAP_READ, 0, 0, 0);
    if (!base_) { err = "MapViewOfFile(ro) failed: " + lastErrorText(::GetLastError()); close(); return false; }
    readOnly_ = true;

    const Header* h = header();
    if (std::memcmp(h->magic, kMagic, 8) != 0 || h->version != kVersion ||
        h->layoutHash != layoutHash()) {
        err = "index layout mismatch";
        close();
        return false;
    }
    return true;
}

void Store::close() {
    if (base_) { ::UnmapViewOfFile(base_); base_ = nullptr; }
    if (hMap_ != INVALID_HANDLE_VALUE && hMap_) { ::CloseHandle(hMap_); hMap_ = INVALID_HANDLE_VALUE; }
    if (hFile_ != INVALID_HANDLE_VALUE && hFile_) { ::CloseHandle(hFile_); hFile_ = INVALID_HANDLE_VALUE; }
    readOnly_ = false;
}

bool Store::appendRecord(u64 frn, u64 parentFrn, const std::string& nm, u32 attrs, u64 size,
                         u64 mtime, u32 parent, RecId& outId, std::string& err) {
    if (!base_ || readOnly_) { err = "store not writable"; return false; }
    Header* h = header();
    if (h->count >= h->recordsCapacity) { err = "records capacity exhausted"; return false; }
    if (h->arenaSize + nm.size() > h->namesCapacity) { err = "names capacity exhausted"; return false; }

    const RecId id = (RecId)h->count;
    Record r{};
    r.frn       = frn;
    r.parentFrn = parentFrn;
    setRecMtime(r, mtime);
    r.nameLen   = (u16)nm.size();
    r.parent    = parent;
    r.nameOff   = (u32)h->arenaSize;
    setRecSize(r, size);
    r.attrs       = (u16)attrs;
    r.nextVersion = 0;

    std::memcpy(recs() + id, &r, sizeof(Record));
    if (!nm.empty()) std::memcpy(names() + h->arenaSize, nm.data(), nm.size());

    // publish (spec §4.1): arenaSize -> committedLength -> count
    releaseFence();
    storeU64(h->arenaSize, h->arenaSize + nm.size());
    storeU64(h->committedLength, (u64)h->namesOffset + h->arenaSize);
    storeU64(h->count, (u64)id + 1);

    outId = id;
    return true;
}

void Store::publishBatch() {
    if (!base_ || readOnly_) return;
    Header* h = header();
    releaseFence();
    storeU64(h->updateVersion, h->updateVersion + 1);
    storeU64(h->epoch, h->epoch & ~1ull);
}

bool Store::tombstone(RecId id) {
    if (!base_ || readOnly_) return false;
    Header* h = header();
    if (id >= h->count) return false;
    releaseFence();
    recs()[id].attrs = (u16)(recs()[id].attrs | ATTR_TOMBSTONE);
    releaseFence();
    return true;
}

bool Store::linkVersion(RecId oldId, RecId newId) {
    if (!base_ || readOnly_) return false;
    Header* h = header();
    if (oldId >= h->count || newId >= h->count) return false;
    releaseFence();
    recs()[oldId].nextVersion = newId;
    releaseFence();
    return true;
}

u64 Store::tombstoneSubtree(RecId root) {
    if (!base_ || readOnly_) return 0;
    Header* h = header();
    if (root >= h->count) return 0;
    // 0 = unknown, 1 = at or below `root`, 2 = elsewhere. The verdict of a walk is memoized for
    // every row it visited, so a build pays this once per row and not once per level.
    std::vector<u8>    state((size_t)h->count, 0);
    std::vector<RecId> path;
    state[root] = 1;
    for (RecId start = 0; start < (RecId)h->count; ++start) {
        if (state[start]) continue;
        path.clear();
        RecId cur     = start;
        u8    verdict = 0;
        while (cur < h->count) {
            if (state[cur]) { verdict = state[cur]; break; }
            if (path.size() >= 512) break;             // corrupt chain: treat as unrelated
            path.push_back(cur);
            const RecId p = resolveLive(recs()[cur].parent);
            if (p == INVALID_REC) { verdict = 2; break; }
            cur = p;
        }
        if (!verdict) verdict = 2;
        for (RecId id : path) state[id] = verdict;
    }
    u64 dropped = 0;
    for (RecId id = 0; id < (RecId)h->count; ++id) {
        if (state[id] != 1 || tombstoned(recs()[id])) continue;
        recs()[id].attrs = (u16)(recs()[id].attrs | ATTR_TOMBSTONE);
        ++dropped;
    }
    return dropped;
}

bool Store::flush(std::string& err) {
    if (!base_) { err = "store not mapped"; return false; }
    const Header* h = header();
    const u64 committed = h->committedLength;
    if (committed && !::FlushViewOfFile(base_, (SIZE_T)committed)) {
        err = "FlushViewOfFile failed: " + lastErrorText(::GetLastError());
        return false;
    }
    if (hFile_ != INVALID_HANDLE_VALUE && !::FlushFileBuffers(hFile_)) {
        err = "FlushFileBuffers failed: " + lastErrorText(::GetLastError());
        return false;
    }
    return true;
}

bool Store::growNames(u64 newCapacity, std::string& err) {
    if (!base_ || readOnly_) { err = "store not writable"; return false; }
    if (newCapacity <= header()->namesCapacity) return true;
    if (hFile_ == INVALID_HANDLE_VALUE) { err = "store has no file"; return false; }

    const u64 newSize = (u64)header()->namesOffset + newCapacity;

    // Drop the old view + section first: the section size cannot change in place.
    if (base_) {
        ::UnmapViewOfFile(base_);
        base_ = nullptr;
    }
    if (hMap_ != INVALID_HANDLE_VALUE) {
        ::CloseHandle(hMap_);
        hMap_ = INVALID_HANDLE_VALUE;
    }

    LARGE_INTEGER li{};
    li.QuadPart = (LONGLONG)newSize;
    if (!::SetFilePointerEx(hFile_, li, nullptr, FILE_BEGIN) || !::SetEndOfFile(hFile_)) {
        err = "grow names: SetEndOfFile failed: " + lastErrorText(::GetLastError());
        return false;
    }
    hMap_ = ::CreateFileMappingW(hFile_, nullptr, PAGE_READWRITE, 0, 0, nullptr);
    if (!hMap_) {
        err = "grow names: CreateFileMapping failed: " + lastErrorText(::GetLastError());
        return false;
    }
    base_ = ::MapViewOfFile(hMap_, FILE_MAP_WRITE, 0, 0, 0);
    if (!base_) {
        err = "grow names: MapViewOfFile failed: " + lastErrorText(::GetLastError());
        return false;
    }

    Header* h        = header();
    h->namesCapacity = newCapacity;
    h->mappedLength  = newSize;
    return true;
}

RecId Store::resolveLive(RecId id) const {
    // A version chain grows by one per rename of the same file within one generation.
    // 64 was too tight for busy files (build output, browser state), which turned a
    // long-but-valid chain into a "corrupted generation" and forced a full rebuild at
    // every service start; ids only ever move forward, so a cycle is impossible and a
    // large bound is still safe.
    const Header* h = header();
    for (u32 hop = 0; hop < 512; ++hop) {
        if (!h || id >= h->count) return INVALID_REC;
        const RecId nv = recs()[id].nextVersion;
        if (nv == 0) return id;
        if (nv >= h->count) return INVALID_REC;
        id = nv;
    }
    return INVALID_REC;
}

std::string Store::fullPath(RecId id, u32 maxHops) const {
    const Header* h = header();
    if (!h) return std::string();
    std::string out = (h->labelLen && h->labelLen <= sizeof(h->label))
                          ? std::string(h->label, h->labelLen)
                          : std::string();

    // A row only has a path while its whole parent chain is live and belongs to the same
    // files: deleting a directory tombstones its record but not the children (NTFS emits no
    // delete event for them), and a reused MFT slot leaves a parent record of another file
    // behind. Such a row is unreachable - "" tells readers to drop it instead of showing a
    // file below a directory that no longer exists.
    std::vector<std::string> segs;
    RecId                    cur         = resolveLive(id);
    bool                     reachedRoot = false;
    for (u32 hop = 0; hop < maxHops && cur != INVALID_REC; ++hop) {
        const Record& r = recs()[cur];
        if (tombstoned(r)) return std::string();
        const char* nm         = (const char*)base_ + h->namesOffset + r.nameOff;
        const bool  isRootName = (r.nameLen == 1 && nm[0] == '.');
        if (r.nameLen && !isRootName) segs.emplace_back(nm, r.nameLen);
        // A record without a parent link is the volume root (the builder gives every other
        // row either a resolvable parent or the tombstone).
        if (r.parent == INVALID_REC) { reachedRoot = true; break; }
        const RecId   p  = resolveLive(r.parent);
        const Record* pr = p == INVALID_REC ? nullptr : recs() + p;
        if (!pr || p == cur || pr->frn != r.parentFrn) return std::string();
        cur = p;
    }
    if (!reachedRoot) return std::string();
    for (auto it = segs.rbegin(); it != segs.rend(); ++it) {
        if (out.empty() || out.back() != '\\') out += '\\';
        out += *it;
    }
    return out;
}

std::string Store::verify() const {
    const Header* h = header();
    if (!h) return "not mapped";
    if (std::memcmp(h->magic, kMagic, 8) != 0) return "magic mismatch";
    if (h->version != kVersion) return "version mismatch";
    if (h->layoutHash != layoutHash()) return "layoutHash mismatch";
    if (h->recordsOffset != kRecordsOffset) return "recordsOffset != 4096";
    if (h->namesOffset != namesOffsetFor(h->recordsCapacity)) return "namesOffset mismatch";
    if (h->mappedLength != h->namesOffset + h->namesCapacity) return "mappedLength mismatch";
    if (h->committedLength != (u64)h->namesOffset + h->arenaSize) return "committedLength mismatch";
    if (h->committedLength > h->mappedLength) return "committed beyond mapping";
    if (h->count > h->recordsCapacity) return "count > recordsCapacity";
    if (h->arenaSize > h->namesCapacity) return "arenaSize > namesCapacity";
    if ((u64)h->recordsOffset + h->count * sizeof(Record) > (u64)h->namesOffset)
        return "records overlap the name arena";

    u64 withParent = 0;
    for (u64 i = 0; i < h->count; ++i) {
        const Record& r = recs()[i];
        if ((u64)r.nameOff + r.nameLen > h->arenaSize) return "name out of arena";
        if (r.parent != INVALID_REC && r.parent >= h->count) return "parent out of range";
        if (r.nextVersion != 0 && r.nextVersion >= h->count) return "nextVersion out of range";
        if (resolveLive((RecId)i) == INVALID_REC) return "version chain broken";
        if (r.parent != INVALID_REC) ++withParent;
    }
    // Any real volume has directories; a generation with (almost) no parent links was
    // built with a broken FRN map, so the service rebuilds instead of serving it.
    if (h->count > 1000 && withParent * 100 < h->count)
        return "no parent links (built with a broken FRN map)";
    return std::string();
}

} // namespace mmf
} // namespace pti
