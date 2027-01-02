// ---------------------------------------------------------------------------
// LocalIndex.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "LocalIndex.h"


#include "common.h"
#include "mmf/mmf_client_index.h"

namespace editor_app {

namespace {

// Query description for the in-process scan. It used to come from the service-side
// search engine (pti::QuerySpec); only these fields are consumed here.
struct QuerySpec {
    std::string              text;
    std::string              folder;
    std::vector<std::string> exts;
    uint32_t                 flags      = 0;
    uint32_t                 sort       = 0;
    size_t                   maxResults = 0;
    size_t                   offset     = 0;
    size_t                   partialM   = 0;
};

enum : uint32_t {
    kQueryFlagWildcards = 1u << 0,
    kQueryFlagMatchPath = 1u << 1,
};

// Result ids are packed as (volume slot << kVolShift) | RecId so a cached result set can
// mix volumes. 5 bits of slot (32 volumes) and 27 bits of RecId (134M per volume) are far
// beyond anything a single volume holds.
constexpr uint32_t kVolShift = 27;
constexpr uint32_t kIdMask   = (1u << kVolShift) - 1;

// Serial of the NTFS volume mounted at `letter`, 0 when it cannot be read. Used to bound a
// "d:\..." query to the volume that letter actually refers to.
uint32_t VolumeSerialOfDrive(char letter) {
    if (letter >= 'A' && letter <= 'Z') letter = (char)(letter - 'A' + 'a');
    if (letter < 'a' || letter > 'z') return 0;
    const wchar_t root[4] = { (wchar_t)(letter - 'a' + 'A'), L':', L'\\', 0 };
    DWORD         serial  = 0;
    if (!::GetVolumeInformationW(root, nullptr, 0, &serial, nullptr, nullptr, nullptr, 0)) return 0;
    return (uint32_t)serial;
}

// Tests one row against ONE query term, following the parent chain for path terms. Every scan
// shard owns its own set: the memos are per thread, and a folder's answer is shared by all of
// its files.
class TermMatcher {
public:
    TermMatcher(const pti::mmf::Store& st, const NameMatcher& m) : st_(st), m_(m) {
        if (m_.pathGlob()) {
            glob_.resize(16384);
            for (auto& e : glob_) e = GlobEntry{};
            return;
        }
        if (m_.needsAncestors() || m_.anchored()) {
            if (m_.parts() < kAnyPrefix) {
                walk_.resize(16384);
                for (auto& e : walk_) e = WalkEntry{};
            }
            info_.resize(16384);
            for (auto& e : info_) e = InfoEntry{};
        }
    }

    // `r` is the row's record, already known to be live.
    bool match(pti::mmf::RecId id, const pti::mmf::Record& r) const {
        if (!m_.path()) {                                          // name query: leaf only
            // A volume root stores the synthetic name "." (from its $FILE_NAME), which would
            // otherwise match patterns like "*." - it is not a real file name, so skip it.
            if (1 == r.nameLen && '.' == st_.name(r)[0]) return false;
            return m_.match(st_.name(r), r.nameLen);
        }
        if (m_.pathGlob()) {                                      // whole-path glob
            // The volume root itself has no path component: `d:\*` must not list "D:\".
            if (parentOf(id, r) == pti::mmf::INVALID_REC) return false;
            NameMatcher::GlobState st = 0;
            if (!globStateOf(id, r, 0, st)) return false;
            return m_.globAccept(st);
        }
        if (m_.parts() == 0) return true;                          // "c:\" / "\": any row
        // A path query matches a consecutive run of components. The run may end at this row
        // (so "d:\src" lists the folder itself) or above it (both "d:\src" and
        // "d:\src\" then list everything below it); a trailing separator excludes the
        // row the run ends at.
        const pti::mmf::RecId start = m_.aboveLeaf() ? parentOf(id, r) : id;
        if (start == pti::mmf::INVALID_REC) return false;
        return m_.anchored() ? anyPrefixRun(start, 0) : anyRun(start, 0);
    }

private:
    static constexpr uint32_t kEmptyId  = 0xFFFFFFFFu;
    static constexpr uint16_t kAnyRun    = 0xFFFFu;       // walk_ key for anyRun()
    static constexpr uint16_t kAnyPrefix = 0xFFFEu;       // walk_ key for anyPrefixRun()
    static constexpr size_t   kMaxDepth = 128;            // guards a broken parent chain

    struct WalkEntry {
        uint32_t id   = kEmptyId;
        uint16_t part = 0;
        bool     hit  = false;
    };
    // depth = nodes above the volume root; matched = components matched from the root on the
    // way to this node (0 as soon as one does not match, which keeps the run anchored).
    struct InfoEntry {
        uint32_t id      = kEmptyId;
        uint16_t depth   = 0;
        uint16_t matched = 0;
    };
    // Whole-path glob: state after this node's relative path (see globStateOf).
    struct GlobEntry {
        uint32_t              id = kEmptyId;
        NameMatcher::GlobState st = 0;
    };

    pti::mmf::RecId parentOf(pti::mmf::RecId id, const pti::mmf::Record& r) const {
        const pti::mmf::RecId p = st_.resolveLive(r.parent);
        return (p == id || p == pti::mmf::INVALID_REC) ? pti::mmf::INVALID_REC : p;
    }

    // Somewhere at or above `id` the component list is matched from the root.
    bool anyPrefixRun(pti::mmf::RecId id, size_t guard) const {
        if (guard > kMaxDepth) return false;
        bool cached = false;
        if (lookup(id, kAnyPrefix, cached)) return cached;

        uint16_t   depth = 0, matched = 0;
        infoOf(id, guard, depth, matched);
        bool        hit = (matched == m_.parts());
        const auto* r   = st_.record(id);
        if (!hit && r && !pti::mmf::tombstoned(*r)) {
            const pti::mmf::RecId p = parentOf(id, *r);
            hit = p != pti::mmf::INVALID_REC && anyPrefixRun(p, guard + 1);
        }
        remember(id, kAnyPrefix, hit);
        return hit;
    }

    // Depth above the volume root and how many components matched on the way (memoized per
    // node: a folder's answer is shared by every file in it).
    void infoOf(pti::mmf::RecId id, size_t guard, uint16_t& depth, uint16_t& matched) const {
        depth = matched = 0;
        if (guard > kMaxDepth) return;
        if (!info_.empty()) {
            const InfoEntry& e = info_[slotOfInfo(id)];
            if (e.id == (uint32_t)id) {
                depth   = e.depth;
                matched = e.matched;
                return;
            }
        }
        const auto* r = st_.record(id);
        if (r && !pti::mmf::tombstoned(*r)) {
            const pti::mmf::RecId p = parentOf(id, *r);
            if (p != pti::mmf::INVALID_REC) {                 // p is a real ancestor
                uint16_t pd = 0, pm = 0;
                infoOf(p, guard + 1, pd, pm);
                depth = (uint16_t)(pd + 1);
                if (pm == pd && m_.matchRootFirst(pd, st_.name(*r), r->nameLen))
                    matched = (uint16_t)(pd + 1);
            }
            // A node whose parent is the root itself (p == INVALID) is at depth 0.
        }
        if (!info_.empty()) {
            InfoEntry& e = info_[slotOfInfo(id)];
            e.id         = (uint32_t)id;
            e.depth      = depth;
            e.matched    = matched;
        }
    }

    // ---- unanchored path queries: components match at any depth, leaf last.
    bool chain(pti::mmf::RecId id, size_t part, size_t guard) const {
        if (part >= m_.parts()) return true;
        if (guard > kMaxDepth) return false;
        bool cached = false;
        if (lookup(id, (uint16_t)part, cached)) return cached;

        bool        hit = false;
        const auto* r   = st_.record(id);
        if (r && !pti::mmf::tombstoned(*r)) {
            hit = m_.matchAt(part, st_.name(*r), r->nameLen);
            if (hit && part + 1 < m_.parts()) {
                const pti::mmf::RecId p = parentOf(id, *r);
                hit = p != pti::mmf::INVALID_REC && chain(p, part + 1, guard + 1);
            }
        }
        remember(id, (uint16_t)part, hit);
        return hit;
    }

    // Somewhere at or above `id` the component run starts.
    bool anyRun(pti::mmf::RecId id, size_t guard) const {
        if (guard > kMaxDepth) return false;
        bool cached = false;
        if (lookup(id, kAnyRun, cached)) return cached;

        bool        hit = chain(id, 0, guard);
        const auto* r   = st_.record(id);
        if (!hit && r && !pti::mmf::tombstoned(*r)) {
            const pti::mmf::RecId p = parentOf(id, *r);
            hit = p != pti::mmf::INVALID_REC && anyRun(p, guard + 1);
        }
        remember(id, kAnyRun, hit);
        return hit;
    }

    // ---- whole-path glob (Everything style: `*` spans separators). ----------------------
    // State after the whole relative path of this node, memoized per node so a folder's answer
    // is shared by every row below it (the same trick as info_). The volume root itself has an
    // empty path, i.e. the start state.
    bool globStateOf(pti::mmf::RecId id, const pti::mmf::Record& r, size_t guard,
                     NameMatcher::GlobState& out) const {
        if (guard > kMaxDepth) return false;
        if (globLookup(id, out)) return true;

        NameMatcher::GlobState st = 0;
        const pti::mmf::RecId   p  = parentOf(id, r);
        if (p == pti::mmf::INVALID_REC) {
            st = m_.globStart();                                  // the volume root
        } else {
            const pti::mmf::Record* pr = st_.record(p);
            if (!pr || pti::mmf::tombstoned(*pr)) return false;
            NameMatcher::GlobState ps = 0;
            if (!globStateOf(p, *pr, guard + 1, ps)) return false;
            // A component right below the root has no separator in front of it.
            if (parentOf(p, *pr) != pti::mmf::INVALID_REC) ps = m_.globConsumeSep(ps);
            st = m_.globConsume(ps, st_.name(r), r.nameLen);
        }
        globRemember(id, st);
        out = st;
        return true;
    }

    size_t slotOfGlob(pti::mmf::RecId id) const {
        return ((size_t)id * 2654435761u) & (glob_.size() - 1);
    }
    bool globLookup(pti::mmf::RecId id, NameMatcher::GlobState& out) const {
        if (glob_.empty()) return false;
        const GlobEntry& e = glob_[slotOfGlob(id)];
        if (e.id != (uint32_t)id) return false;
        out = e.st;
        return true;
    }
    void globRemember(pti::mmf::RecId id, NameMatcher::GlobState st) const {
        if (glob_.empty()) return;
        GlobEntry& e = glob_[slotOfGlob(id)];
        e.id         = (uint32_t)id;
        e.st         = st;
    }

    // ---- memos (direct mapped, key checked)
    size_t slotOf(pti::mmf::RecId id, uint16_t part) const {
        return ((size_t)id * 2654435761u + part * 40503u) & (walk_.size() - 1);
    }
    size_t slotOfInfo(pti::mmf::RecId id) const {
        return ((size_t)id * 2246822519u) & (info_.size() - 1);
    }
    bool lookup(pti::mmf::RecId id, uint16_t part, bool& out) const {
        if (walk_.empty()) return false;
        const WalkEntry& e = walk_[slotOf(id, part)];
        if (e.id != (uint32_t)id || e.part != part) return false;
        out = e.hit;
        return true;
    }
    // Stores key and value together: a nested walk may have evicted this very slot.
    void remember(pti::mmf::RecId id, uint16_t part, bool hit) const {
        if (walk_.empty()) return;
        WalkEntry& e = walk_[slotOf(id, part)];
        e.id         = (uint32_t)id;
        e.part       = part;
        e.hit        = hit;
    }

    const pti::mmf::Store&      st_;
    const NameMatcher&          m_;
    mutable std::vector<WalkEntry> walk_;   // empty unless the query has path components
    mutable std::vector<InfoEntry> info_;   // anchored queries: per node depth / matched count
    mutable std::vector<GlobEntry> glob_;   // path glob queries: per node glob state
};

// Tests a row against every term of the query: positives first (name terms before path terms,
// so most rows are rejected by a cheap name test), then the negated ones.
class RowMatcher {
public:
    RowMatcher(const pti::mmf::Store& st, const QueryMatcher& q) {
        terms_.reserve(q.size());
        for (size_t i = 0; i < q.size(); ++i) {
            terms_.push_back(std::make_unique<TermMatcher>(st, q.term(i)));
            negated_.push_back(q.negated(i) ? 1 : 0);
            isPath_.push_back(q.term(i).path() ? 1 : 0);
        }
        for (int pass = 0; pass < 4; ++pass)
            for (size_t i = 0; i < terms_.size(); ++i) {
                const bool positive = 0 == negated_[i];
                const bool path     = 0 != isPath_[i];
                if ((pass == 0 && positive && !path) || (pass == 1 && positive && path) ||
                    (pass == 2 && !positive && !path) || (pass == 3 && !positive && path))
                    order_.push_back(i);
            }
    }

    // `r` is the row's record, already known to be live.
    bool match(pti::mmf::RecId id, const pti::mmf::Record& r) const {
        for (const size_t i : order_) {
            const bool hit = terms_[i]->match(id, r);
            if (negated_[i] ? hit : !hit) return false;
        }
        return true;
    }

private:
    std::vector<std::unique_ptr<TermMatcher>> terms_;
    std::vector<char>                         negated_;
    std::vector<char>                         isPath_;
    std::vector<size_t>                       order_;
};

// ---- sorting -------------------------------------------------------------
// Ordering the current result set by size/date is split in two phases: extracting one sort
// key per row (parallel, one mapping read each: ~15 ns/row) and ordering the decorated
// (key, id) array, which then needs no mapping access at all. The top rows are published as
// soon as they are known, so a column click paints in ~40 ms instead of waiting for the
// whole order.
namespace {

// Last component of a path ("D:\a\b.txt" -> "b.txt"), "" when there is none.
inline std::wstring LeafNameOf(const std::wstring& path) {
    const size_t p = path.find_last_of(L"\\/");
    if (p == std::wstring::npos) return std::wstring();      // drive root ("D:") has no leaf
    return path.substr(p + 1);
}

struct SortKey {
    uint64_t key = 0;      // size or mtime
    uint32_t id  = 0;      // packed volume slot | RecId
};

constexpr size_t kSortThreads = 4;
constexpr size_t kSortTopK    = 2000;   // rows made correct before the full order is ready
constexpr size_t kSortTopN    = 1000;   // folder column: rows ordered in each direction
// Sort key of "name, descending" (the model maps the Name header to 0 / 5): the name-ordered
// array read backwards.
constexpr uint32_t kSortNameDesc = 5;

inline bool keyLess(const SortKey& a, const SortKey& b) {
    return a.key != b.key ? a.key < b.key : a.id < b.id;
}
inline bool keyGreater(const SortKey& a, const SortKey& b) {
    return a.key != b.key ? a.key > b.key : a.id < b.id;
}

// Sorts chunks in parallel, then merges the runs pairwise.
template <class Less>
void parallelSort(std::vector<SortKey>& v, Less less) {
    const size_t chunk = (v.size() + kSortThreads - 1) / kSortThreads;
    if (v.size() < (size_t)(1 << 16) || chunk == 0) {
        std::sort(v.begin(), v.end(), less);
        return;
    }
    std::vector<std::thread> th;
    for (size_t t = 1; t < kSortThreads; ++t) {
        const size_t b = chunk * t;
        const size_t e = (std::min)(v.size(), b + chunk);
        if (b >= e) break;
        th.emplace_back([&v, b, e, less] {
            std::sort(v.begin() + (ptrdiff_t)b, v.begin() + (ptrdiff_t)e, less);
        });
    }
    std::sort(v.begin(), v.begin() + (ptrdiff_t)(std::min(v.size(), chunk)), less);
    for (auto& t : th) t.join();

    std::vector<SortKey> tmp(v.size());
    const size_t         runs = (v.size() + chunk - 1) / chunk;
    for (size_t step = 1; step < runs; step *= 2) {
        for (size_t r = 0; r < runs; r += 2 * step) {
            const size_t mid = (std::min)(v.size(), chunk * (r + step));
            const size_t end = (std::min)(v.size(), chunk * (r + 2 * step));
            if (mid >= end) continue;
            std::merge(v.begin() + (ptrdiff_t)(chunk * r), v.begin() + (ptrdiff_t)mid,
                       v.begin() + (ptrdiff_t)mid, v.begin() + (ptrdiff_t)end,
                       tmp.begin() + (ptrdiff_t)(chunk * r), less);
            std::copy(tmp.begin() + (ptrdiff_t)(chunk * r), tmp.begin() + (ptrdiff_t)end,
                      v.begin() + (ptrdiff_t)(chunk * r));
        }
    }
}

} // namespace

// High-resolution clock for the query breakdown log (scan vs sort).
inline double nowMs() {
    static LONGLONG    freq = 0;
    LARGE_INTEGER      c{};
    if (!freq) {
        LARGE_INTEGER f{};
        ::QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    ::QueryPerformanceCounter(&c);
    return 1000.0 * (double)c.QuadPart / (double)freq;
}

} // namespace

const char kQueryAborted[] = "aborted";

void LocalIndexProvider::CancelQuery() {
    _queryGen.fetch_add(1, std::memory_order_relaxed);
}

std::wstring DefaultIndexDir() {
    // Single definition lives in PrettyTextSrvClient.cpp (used when launching the service).
    return IndexDir();
}

// ---------------------------------------------------------------------------
// The loaded index. One EVCM1 generation per volume, replaced as a whole on reload, so a
// query never sees a half-built database.
// ---------------------------------------------------------------------------
struct LocalIndexProvider::Impl {
    struct VolumeIndex {
        uint32_t                              serial = 0;   // header serial = wire key
        uint64_t                              updateVersion = 0;   // what this snapshot has
        std::shared_ptr<pti::mmf::ClientIndex> mmf;
    };
    std::vector<VolumeIndex> vols;      // slot order = the packing used in result ids
    bool                     ready = false;

    // Last rendered row per packed id (volume slot | RecId). A row whose record dies after the
    // set was built (deleted, renamed, dropped by a reload) is served from here, so the list
    // keeps painting it instead of leaving a gap until the next query replaces the set. Bounded:
    // only rows the list actually asked for are stored, and the visible window is small; a full
    // table is dropped as a whole, exactly like the icon cache.
    // UI thread only (see RowAt): written and read by the list painting path alone, so no
    // lock is needed even though the owning Impl is shared with worker threads.
    static constexpr size_t                 kRowSnapshots = 4096;
    std::unordered_map<uint32_t, FileEntry> rowSnapshot;

    // Opens every `<dir>\prettytext_srv.<serial>.db`. A volume whose file is missing (the
    // service is still building it) or unreadable is skipped as long as at least one
    // volume loads; MSG_INDEX_READY makes the model reload once the build finished.
    bool Load(const std::wstring& dir, std::string& err) {
        vols.clear();

        // The service publishes one generation file per volume, one after the other. A client
        // that starts while that is happening sees a partial set - and since the index then
        // looks "ready", nothing ever retries and the missing volume stays invisible (searching
        // only found rows of the first drive). Count the files and retry until every one of them
        // is mapped, or give up after a few short waits.
        for (int attempt = 0; attempt < 40; ++attempt) {
            vols.clear();
            size_t files = 0;
            // First reason a generation file could not be mapped: reported upward when nothing
            // at all could be loaded, so the UI can distinguish "not written yet" from "written
            // by another build" (see ExplorerModel::EnsureIndexLoaded).
            std::string openError;

            WIN32_FIND_DATAW fd{};
            const std::wstring pattern = dir + L"\\prettytext_srv.*.db";
            HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) {
                err = "no index generation in " + ZW_W2UTF(dir);
                Sleep(500);                    // the service may not have written it yet
                continue;
            }
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                const std::wstring path = dir + L"\\" + fd.cFileName;
                auto ci = std::make_shared<pti::mmf::ClientIndex>();
                std::string e2;
                if (!ci->open(path, e2)) {
                    LOG(WARNING) << "[Explorer/index] cannot open " << ZW_W2UTF(path) << ": "
                                 << e2;
                    if (openError.empty()) openError = e2;
                    ++files;               // it exists, it just could not be mapped yet
                    continue;
                }
                VolumeIndex v;
                const pti::mmf::Header* hdr = ci->store().header();
                // Only accept real per-volume generations: the file name must match the serial
                // in the header, so leftovers with another layout are ignored instead of being
                // shown as stale rows.
                std::wstring want = L"prettytext_srv.";
                for (int k = 28; k >= 0; k -= 4)
                    want.push_back(
                        L"0123456789abcdef"[(hdr ? hdr->serial >> k : 0) & 0xF]);
                want += L".db";
                if (!hdr || want != fd.cFileName) {
                    LOG(WARNING) << "[Explorer/index] ignoring " << ZW_W2UTF(fd.cFileName)
                                 << " (not a per-volume generation)";
                    continue;
                }
                ++files;
                v.serial        = hdr->serial;
                v.updateVersion = hdr->updateVersion;
                v.mmf           = std::move(ci);
                LOG(INFO) << "[Explorer/index] volume " << v.serial << ": "
                          << v.mmf->size() << " records";
                vols.push_back(std::move(v));
            } while (::FindNextFileW(h, &fd));
            ::FindClose(h);

            if (vols.empty()) {
                err = "no readable index generation in " + ZW_W2UTF(dir);
                if (!openError.empty()) err += " (" + openError + ")";
                Sleep(500);
                continue;
            }
            if (vols.size() >= files) break;   // every generation is mapped
            LOG(WARNING) << "[Explorer/index] " << vols.size() << " of " << files
                         << " generation(s) mapped, retrying";
            Sleep(500);
        }

        if (vols.empty()) return false;
        ready = true;
        return true;
    }

    // Slot of the volume a delta belongs to, or -1.
    int SlotOf(uint32_t serial) const {
        for (size_t i = 0; i < vols.size(); ++i)
            if (vols[i].serial == serial) return (int)i;
        return -1;
    }
};

LocalIndexProvider::LocalIndexProvider() {}
LocalIndexProvider::~LocalIndexProvider() {}

bool LocalIndexProvider::Open(const std::wstring& indexDir, std::string& err) {
    auto fresh = std::make_shared<Impl>();
    if (!fresh->Load(indexDir, err)) {
        setError(err);
        return false;
    }
    uint64_t records = 0;
    for (const auto& v : fresh->vols) records += v.mmf->size();
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _impl = std::shared_ptr<Impl>(std::move(fresh));
        // Everything derived from the previous database: the ids, the matcher and the shape
        // used for narrowing.
        _ids.reset();
        _matcher.reset();
        _dirty      = false;
        _idsSeq     = 0;
        _resultVols = 0;
        _resultSort = 0;
        _cache.clear();
        _nameIds.reset();
        _sortedFully = false;
    }
    LOG(INFO) << "[Explorer/index] loaded " << records << " records from "
              << ZW_W2UTF(indexDir);
    return true;
}

bool LocalIndexProvider::Reload(const std::wstring& indexDir, std::string& err) {
    return Open(indexDir, err);
}

void LocalIndexProvider::Unload() {
    // Stop a running scan first: it holds its own snapshots, but it must not publish a set that
    // belongs to the generation being taken away.
    CancelQuery();
    std::lock_guard<std::mutex> lk(_mtx);
    _impl.reset();
    _ids.reset();
    _nameIds.reset();
    _matcher.reset();
    _cache.clear();
    _needle.clear();
    _dirty       = false;
    _canGrow     = false;
    _sortedFully = false;
    _idsSeq      = 0;
    _idsBorn     = 0;
    _resultSort  = 0;
    _resultVols  = 0;
}

bool LocalIndexProvider::Ready() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _impl && _impl->ready;
}

bool LocalIndexProvider::VolumePositions(std::vector<VolumePosition>& out) const {
    out.clear();
    std::shared_ptr<Impl> im;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        im = _impl;
    }
    if (!im || im->vols.empty()) return false;

    for (const auto& v : im->vols) {
        const pti::mmf::Header* h = v.mmf->store().header();
        if (!h) continue;
        VolumePosition p;
        p.index     = h->serial;           // the service keys both replay and deltas by serial
        p.journalId = h->serial;
        // The **live** header version, not the snapshot taken when the file was mapped: the
        // service appends into the same mapping, so this is what the next batch will carry.
        // Subscribing at the live version closes the window in which already-applied batches
        // would be swallowed by the service's gap tolerance and never replayed.
        p.lastUsn   = (int64_t)h->updateVersion;
        out.push_back(p);
    }
    return !out.empty();
}

// Inserts/replaces one result-cache entry and enforces the limits. Caller holds _mtx.
void LocalIndexProvider::cacheStore(const CacheEntry& e) {
    const uint64_t now = ::GetTickCount64();

    bool replaced = false;
    for (auto& c : _cache) {
        if (c.pattern == e.pattern && c.any == e.any && c.sort == e.sort && c.vols == e.vols) {
            c = e;
            replaced = true;
            break;
        }
    }
    if (!replaced) _cache.push_back(e);

    // TTL: an entry nobody asked for in kCacheTtlMs is dropped.
    for (auto it = _cache.begin(); it != _cache.end();) {
        if (now - it->tick > kCacheTtlMs) it = _cache.erase(it);
        else ++it;
    }

    auto idsBytes = [](const std::vector<CacheEntry>& v) {
        size_t b = 0;
        for (const auto& c : v) b += c.ids ? c.ids->size() * sizeof(uint32_t) : 0;
        return b;
    };
    // Count and memory budget, least recently used first (never evicts the entry just stored
    // unless it alone exceeds the budget, which kCacheMinIds/kCacheMaxBytes make unlikely).
    while (!_cache.empty() &&
           (_cache.size() > kCacheMaxEntries || idsBytes(_cache) > kCacheMaxBytes)) {
        auto lru = std::min_element(_cache.begin(), _cache.end(),
                                    [](const CacheEntry& a, const CacheEntry& b) {
                                        return a.tick < b.tick;
                                    });
        if (lru == _cache.end()) break;
        _cache.erase(lru);
    }
}

std::shared_ptr<const std::vector<uint32_t>> LocalIndexProvider::sortSet(
    const std::shared_ptr<Impl>& im, const std::shared_ptr<const std::vector<uint32_t>>& nameOrder,
    uint32_t sort, const std::atomic<bool>& aborted,
    const std::function<void()>& onRowsChanged, uint64_t seq) {
    const std::vector<uint32_t>& src    = *nameOrder;
    const bool                   desc   = (sort == 1 || sort == 3 || sort == 7);
    const bool                   bySize = (sort <= 2);
    const size_t                 n      = src.size();
    if (0 == n) return std::make_shared<const std::vector<uint32_t>>();

    // A keystroke cancels a sort the same way it cancels a scan.
    const uint64_t myGen = _queryGen.load(std::memory_order_relaxed);
    auto           gone  = [&]() -> bool {
        if (aborted.load(std::memory_order_relaxed)) return true;
        return _queryGen.load(std::memory_order_relaxed) != myGen;
    };

    std::vector<SortKey> keys(n);
    std::vector<uint8_t> live(n, 1);      // cleared for rows whose record has died
    if (sort >= 6) {
        // The same set is already laid out by folder: the opposite direction is that very
        // array read backwards (it is built as [asc head][middle][desc head ascending], so a
        // backward read starts at the largest path). A repeat click or the 5 s refresh on an
        // unchanged set lands here too.
        {
            std::lock_guard<std::mutex> lk(_mtx);
            if (_ids && _nameIds == nameOrder && _resultSort >= 6 && !_dirty) {
                _reverse     = desc;
                _resultSort  = sort;
                _canGrow     = false;
                _dirty       = false;
                _sortedFully = false;
                _idsBorn     = ::GetTickCount64();
                LOG(INFO) << "[Explorer/index] folder order reused for " << n
                          << " row(s) (" << (desc ? "desc" : "asc") << ")";
                return _ids;
            }
        }
    }
    if (sort >= 6) {
        // ---- folder order ----
        // Path order equals a depth-first walk of the folder tree with every level sorted by
        // name, so no path string is ever built. Measured on 2.8M rows / 258k folders: building
        // and sorting path strings took 273 ms, this walk takes 21 ms (the folder chains that
        // have to be materialised cost another 135 ms).
        constexpr uint32_t kNone    = 0xFFFFFFFFu;
        constexpr uint32_t kUnknown = 0xFFFFFFFEu;
        constexpr uint64_t kEmpty   = ~0ull;

        struct Node {
            uint64_t    key     = 0;                        // (slot << 32) | RecId
            const char* name    = nullptr;                  // points into the mapping
            uint64_t    prefix  = 0;                        // first 7 folded bytes, big endian
            uint32_t    parent  = kUnknown;                 // node index, kNone at a volume root
            uint16_t    nameLen = 0;
            uint8_t     slot    = 0;
        };
        std::vector<Node>     nodes;
        std::vector<uint32_t> childStart;                   // CSR, filled at the end
        std::vector<uint32_t> childList;

        // Flat key -> node index (open addressing, linear probe, doubles when 70% full).
        size_t                cap = 1u << 16;
        std::vector<uint64_t> hKey(cap, kEmpty);
        std::vector<uint32_t> hVal(cap, 0);
        auto rehash = [&](size_t newCap) {
            std::vector<uint64_t> oldKey(newCap, kEmpty);
            std::vector<uint32_t> oldVal(newCap, 0);
            oldKey.swap(hKey);
            oldVal.swap(hVal);
            cap = newCap;
            for (size_t i = 0; i < oldKey.size(); ++i) {
                if (oldKey[i] == kEmpty) continue;
                size_t k = (size_t)((oldKey[i] * 0x9E3779B97F4A7C15ull) >> 40) & (cap - 1);
                while (hKey[k] != kEmpty) k = (k + 1) & (cap - 1);
                hKey[k] = oldKey[i];
                hVal[k] = oldVal[i];
            }
        };
        auto indexOf = [&](uint64_t key, bool create) -> uint32_t {
            if ((nodes.size() + 1) * 10 >= cap * 7) rehash(cap * 2);
            size_t k = (size_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & (cap - 1);
            for (;;) {
                if (hKey[k] == key) return hVal[k];
                if (hKey[k] == kEmpty) {
                    if (!create) return kNone;
                    const uint32_t idx = (uint32_t)nodes.size();
                    Node           nn;
                    nn.key  = key;
                    nn.slot = (uint8_t)(key >> 32);
                    nodes.push_back(nn);
                    hKey[k] = key;
                    hVal[k] = idx;
                    return idx;
                }
                k = (k + 1) & (cap - 1);
            }
        };

        // Materialises a folder and its ancestors (name + parent link).
        auto ensureChain = [&](uint64_t key) {
            uint32_t idx = indexOf(key, true);
            for (size_t guard = 0; guard < 512; ++guard) {
                if (nodes[idx].parent != kUnknown) return;
                const size_t vi = (size_t)nodes[idx].slot;
                const auto   id = (pti::mmf::RecId)(uint32_t)nodes[idx].key;
                const pti::mmf::Record* r = nullptr;
                if (vi < im->vols.size()) r = im->vols[vi].mmf->store().record(id);
                if (!r || pti::mmf::tombstoned(*r)) {
                    nodes[idx].parent = kNone;
                    return;
                }
                nodes[idx].name    = im->vols[vi].mmf->store().name(*r);
                nodes[idx].nameLen = r->nameLen;
                {   // 7 folded bytes are enough to order almost every pair without touching
                    // the mapping again during the per-level sorts.
                    uint64_t pfx = 0;
                    const size_t n = (std::min)((size_t)r->nameLen, (size_t)7);
                    for (size_t b = 0; b < n; ++b) {
                        unsigned char c = (unsigned char)nodes[idx].name[b];
                        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
                        pfx = (pfx << 8) | c;
                    }
                    for (size_t b = n; b < 7; ++b) pfx = (pfx << 8) | 0xFF;
                    nodes[idx].prefix = pfx;
                }
                const pti::mmf::RecId parent =
                    im->vols[vi].mmf->store().resolveLive(r->parent);
                if (parent == pti::mmf::INVALID_REC || parent == id) {
                    nodes[idx].parent = kNone;                 // volume root
                    return;
                }
                const uint32_t pid = indexOf(((uint64_t)vi << 32) | parent, true);
                nodes[idx].parent  = pid;
                idx                = pid;
            }
        };

        std::vector<uint32_t> rowFolder(n);
        // (slot, RecId) -> node index, filled as chains are materialised. A direct array beats
        // a hash lookup for every row (the parent ids are dense record numbers).
        std::vector<std::vector<uint32_t>> nodeOfRec(im->vols.size());
        for (size_t vi = 0; vi < im->vols.size(); ++vi) {
            const pti::mmf::Header* h = im->vols[vi].mmf->store().header();
            nodeOfRec[vi].assign(h ? (size_t)h->count : 0, kNone);
        }
        double msParents = 0, msChains = 0, msRows = 0, msCsr = 0, msWalk = 0;
        {
            const double          tp = nowMs();
            std::vector<uint64_t> parents(n);
            {   // record read only: one per row, spread over the workers
                const size_t             chunk = (n + kSortThreads - 1) / kSortThreads;
                std::vector<std::thread> th;
                auto                     read = [&](size_t begin, size_t end) {
                    for (size_t i = begin; i < end; ++i) {
                        const uint32_t packed = src[i];
                        const size_t   vi     = (size_t)(packed >> kVolShift);
                        uint64_t       key    = kEmpty;
                        if (vi < im->vols.size()) {
                            const pti::mmf::Store&  st =
                                im->vols[vi].mmf->store();
                            const pti::mmf::Record* r =
                                st.record((pti::mmf::RecId)(packed & kIdMask));
                            if (r) {
                                if (pti::mmf::tombstoned(*r) || r->nextVersion != 0) {
                                    live[i] = 0;            // dead: never rendered
                                    continue;
                                }
                                // Same resolution as ensureChain(): a superseded parent record
                                // must map to the live one, or the folder gets two nodes.
                                const pti::mmf::RecId p = st.resolveLive(r->parent);
                                if (p != pti::mmf::INVALID_REC)
                                    key = ((uint64_t)vi << 32) | p;
                            }
                        }
                        parents[i] = key;
                    }
                };
                for (size_t t = 1; t < kSortThreads; ++t) {
                    const size_t b = chunk * t;
                    const size_t e = (std::min)(n, b + chunk);
                    if (b >= e) break;
                    th.emplace_back([&read, b, e] { read(b, e); });
                }
                read(0, (std::min)(n, chunk));
                for (auto& t : th) t.join();
            }
            msParents = nowMs() - tp;
            if (gone()) return nullptr;

            const double tc = nowMs();
            for (size_t i = 0; i < n; ++i) {
                const uint64_t key = parents[i];
                if (key == kEmpty) {
                    rowFolder[i] = kNone;
                    continue;
                }
                const size_t   vi  = (size_t)(key >> 32);
                const uint32_t rec = (uint32_t)key;
                if (vi >= nodeOfRec.size() || rec >= nodeOfRec[vi].size()) {
                    rowFolder[i] = kNone;
                    continue;
                }
                uint32_t idx = nodeOfRec[vi][rec];    // one direct lookup per row, no hashing
                if (idx == kNone) {                   // first row in this folder
                    idx = indexOf(key, true);
                    ensureChain(key);
                    nodeOfRec[vi][rec] = idx;
                }
                rowFolder[i] = idx;
            }
            msChains = nowMs() - tc;
            if (gone()) return nullptr;
            std::vector<uint64_t>().swap(parents);    // 8 bytes per row, not needed any more
        }
        if (gone()) return nullptr;

        // Children in a CSR, so each level can be sorted on its own.
        const double tCsr = nowMs();
        childStart.assign(nodes.size() + 1, 0);
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].parent != kNone && nodes[i].parent != kUnknown)
                ++childStart[nodes[i].parent + 1];
        for (size_t i = 1; i < childStart.size(); ++i) childStart[i] += childStart[i - 1];
        childList.resize(childStart.back());
        {
            std::vector<uint32_t> fill(childStart.begin(), childStart.end() - 1);
            for (size_t i = 0; i < nodes.size(); ++i) {
                const uint32_t p = nodes[i].parent;
                if (p == kNone || p == kUnknown) continue;
                childList[fill[p]++] = (uint32_t)i;
            }
        }

        auto foldByte = [](unsigned char c) {
            return (unsigned char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
        };
        auto nameLess = [&](uint32_t a, uint32_t b) {
            const Node& na = nodes[a];
            const Node& nb = nodes[b];
            if (na.prefix != nb.prefix) return na.prefix < nb.prefix;   // no mapping read
            const size_t m  = (std::min)((size_t)na.nameLen, (size_t)nb.nameLen);
            const char*  pa = na.name ? na.name : "";
            const char*  pb = nb.name ? nb.name : "";
            for (size_t i = 0; i < m; ++i) {
                const unsigned char fa = foldByte((unsigned char)pa[i]);
                const unsigned char fb = foldByte((unsigned char)pb[i]);
                if (fa != fb) return fa < fb;
            }
            if (na.nameLen != nb.nameLen) return na.nameLen < nb.nameLen;
            return na.key < nb.key;
        };
        for (size_t i = 0; i < nodes.size(); ++i)
            if (childStart[i + 1] - childStart[i] > 1)
                std::sort(childList.begin() + (ptrdiff_t)childStart[i],
                          childList.begin() + (ptrdiff_t)childStart[i + 1], nameLess);
        msCsr = nowMs() - tCsr;
        if (gone()) return nullptr;

        // Roots ordered by volume (the label used to be the head of every path).
        std::vector<uint32_t> roots;
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].parent == kNone) roots.push_back((uint32_t)i);
        std::sort(roots.begin(), roots.end(), [&](uint32_t a, uint32_t b) {
            return nodes[a].key < nodes[b].key;      // slot in the high word, then RecId
        });

        const double tWalk = nowMs();
        // Pre-order walk = path order; the rank is the visit index.
        std::vector<uint32_t> rank(nodes.size(), kNone);
        uint32_t              next = 0;
        struct Frame {
            uint32_t node;
            uint32_t child;
        };
        std::vector<Frame> stack;
        for (const uint32_t root : roots) {
            stack.clear();
            rank[root] = next++;
            stack.push_back({ root, childStart[root] });
            while (!stack.empty()) {
                Frame&          f  = stack.back();
                const uint32_t  p  = f.node;
                if (f.child >= childStart[p + 1]) {
                    stack.pop_back();
                    continue;
                }
                const uint32_t child = childList[f.child++];
                rank[child]          = next++;
                stack.push_back({ child, childStart[child] });
            }
        }
        if (gone()) return nullptr;
        msWalk = nowMs() - tWalk;

        const double tRows = nowMs();
        for (size_t i = 0; i < n; ++i) {
            const uint32_t f  = rowFolder[i];
            const uint32_t r  = (f == kNone || rank[f] == kNone) ? kNone : rank[f];
            keys[i].id        = src[i];
            keys[i].key       = ((uint64_t)(r == kNone ? 0u : r) << 32) | (uint32_t)i;
        }
        msRows = nowMs() - tRows;
        if (gone()) return nullptr;
        if (n >= 100000)
            LOG(INFO) << "[Explorer/index] folder order: " << nodes.size() << " node(s) for "
                      << n << " rows: parents " << (long)msParents << " ms, chains "
                      << (long)msChains << " ms, rank " << (long)msRows << " ms, levels "
                      << (long)msCsr << " ms, walk " << (long)msWalk << " ms";
    } else {
        auto extract = [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                const uint32_t packed = src[i];
                keys[i].id            = packed;
                const size_t vi       = (size_t)(packed >> kVolShift);
                const pti::mmf::Record* r = nullptr;
                if (vi < im->vols.size())
                    r = im->vols[vi].mmf->store().record((pti::mmf::RecId)(packed & kIdMask));
                if (!r || pti::mmf::tombstoned(*r) || r->nextVersion != 0) {
                    live[i]     = 0;                 // dead: dropped when the list is assembled
                    keys[i].key = 0;
                    continue;
                }
                keys[i].key = bySize ? pti::mmf::recSize(*r) : pti::mmf::recMtime(*r);
            }
        };
        const size_t             chunk = (n + kSortThreads - 1) / kSortThreads;
        std::vector<std::thread> th;
        for (size_t t = 1; t < kSortThreads; ++t) {
            const size_t b = chunk * t;
            const size_t e = (std::min)(n, b + chunk);
            if (b >= e) break;
            th.emplace_back([&extract, b, e] { extract(b, e); });
        }
        extract(0, (std::min)(n, chunk));
        for (auto& t : th) t.join();
    }
    if (gone()) return nullptr;

    // Rows whose record died since the set was built can never be rendered: drop them now so
    // the order and the count are exact (a scan filters them too).
    size_t nl = n;
    if (std::find(live.begin(), live.end(), (uint8_t)0) != live.end()) {
        size_t w = 0;
        for (size_t i = 0; i < n; ++i)
            if (live[i]) keys[w++] = keys[i];
        keys.resize(w);
        nl = w;
        if (0 == nl) return std::make_shared<const std::vector<uint32_t>>();
    }

    if (sort >= 6) {
        // ---- folder column: only the first kSortTopN rows are ordered, in both directions at
        // once. A direction toggle then costs nothing and the whole-list sort is not needed.
        // Each sort key carries its row index in the low 32 bits, so the head is marked in one
        // pass instead of being searched for.
        struct Top {
            std::shared_ptr<std::vector<uint32_t>> asc, desc, tail;
            bool                                   split = false;
        };
        auto top = std::make_shared<Top>();
        const size_t         k   = (std::min)(kSortTopN, nl);
        if (nl > 2 * k) {
            std::vector<uint8_t> taken(n, 0);
            std::nth_element(keys.begin(), keys.begin() + (ptrdiff_t)k, keys.end(), keyLess);
            std::sort(keys.begin(), keys.begin() + (ptrdiff_t)k, keyLess);
            auto asc = std::make_shared<std::vector<uint32_t>>();
            asc->resize(k);
            for (size_t i = 0; i < k; ++i) {
                (*asc)[i]                    = keys[i].id;
                taken[(uint32_t)keys[i].key] = 1;
            }
            top->asc = asc;
            if (gone()) return nullptr;
            // The other end: bring the k largest keys to the tail of the array.
            std::nth_element(keys.begin() + (ptrdiff_t)k, keys.end() - (ptrdiff_t)k, keys.end(),
                             keyLess);
            std::sort(keys.end() - (ptrdiff_t)k, keys.end(), keyLess);
            auto descTop = std::make_shared<std::vector<uint32_t>>();
            descTop->resize(k);
            for (size_t i = 0; i < k; ++i) {
                const SortKey& e       = keys[nl - 1 - i];
                (*descTop)[i]          = e.id;
                taken[(uint32_t)e.key] = 1;
            }
            top->desc = descTop;
            auto tail = std::make_shared<std::vector<uint32_t>>();
            tail->reserve(nl - 2 * k);
            for (size_t i = 0; i < n; ++i)
                if (!taken[i] && live[i]) tail->push_back(src[i]);
            top->tail  = tail;
            top->split = true;
        } else {
            // Small set: order it fully and take both ends of that order.
            std::sort(keys.begin(), keys.end(), keyLess);
            auto asc  = std::make_shared<std::vector<uint32_t>>();
            auto dsc  = std::make_shared<std::vector<uint32_t>>();
            asc->resize(nl);
            dsc->resize(nl);
            for (size_t i = 0; i < nl; ++i) {
                (*asc)[i] = keys[i].id;
                (*dsc)[i] = keys[nl - 1 - i].id;
            }
            top->asc  = asc;
            top->desc = dsc;
            top->tail = std::make_shared<std::vector<uint32_t>>();
        }
        if (gone()) return nullptr;
        // One array for both directions: [asc head][middle][desc head ascending]. Reading it
        // forward is ascending, reading it backwards (the _reverse flag) is descending, and
        // the first 1000 rows are correct either way.
        auto ordered = std::make_shared<std::vector<uint32_t>>();
        ordered->reserve(nl);
        if (top->split) {
            ordered->insert(ordered->end(), top->asc->begin(), top->asc->end());
            ordered->insert(ordered->end(), top->tail->begin(), top->tail->end());
            for (size_t i = top->desc->size(); i-- > 0;)
                ordered->push_back((*top->desc)[i]);          // ascending, largest last
        } else {
            ordered->insert(ordered->end(), top->asc->begin(), top->asc->end());
        }
        {
            std::lock_guard<std::mutex> lk(_mtx);
            _reverse = desc;
        }
        LOG(INFO) << "[Explorer/index] folder order: top " << k << " of " << n
                  << " row(s), both directions";
        return ordered;
    }

    // ---- size / date: the whole list is ordered ----
    auto         less = desc ? keyGreater : keyLess;
    const size_t k    = (std::min)(kSortTopK, nl);
    if (k < nl) std::nth_element(keys.begin(), keys.begin() + (ptrdiff_t)k, keys.end(), less);
    std::sort(keys.begin(), keys.begin() + (ptrdiff_t)k, less);
    {
        // Live rows in scan order, with the ordered head written over the first k entries
        // (the same transient shape as before: the head rows still sit later in the tail until
        // the full order replaces this array).
        auto partial = std::make_shared<std::vector<uint32_t>>();
        partial->reserve(nl);
        for (size_t i = 0; i < n; ++i)
            if (live[i]) partial->push_back(src[i]);
        for (size_t i = 0; i < k; ++i) (*partial)[i] = keys[desc ? (k - 1 - i) : i].id;
        {
            std::lock_guard<std::mutex> lk(_mtx);
            _reverse = false;                // built in the requested direction
            _ids         = partial;
            _nameIds     = nameOrder;
            _resultSort  = sort;
            _canGrow     = false;
            _dirty       = false;
            _sortedFully = false;
            _idsSeq      = seq;
            _idsBorn     = ::GetTickCount64();
        }
        if (onRowsChanged) onRowsChanged();
    }
    if (gone()) return nullptr;
    parallelSort(keys, less);
    if (gone()) return nullptr;
    auto ordered = std::make_shared<std::vector<uint32_t>>();
    ordered->resize(nl);
    for (size_t i = 0; i < nl; ++i) (*ordered)[i] = keys[i].id;
    return ordered;
}

bool LocalIndexProvider::ApplyDelta(uint32_t volume, uint64_t updateVersion,
                                    const std::vector<uint32_t>& added,
                                    const std::vector<uint32_t>& dead) {
    std::shared_ptr<Impl> im;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        im = _impl;
    }
    if (!im) return false;
    const int slot = im->SlotOf(volume);
    if (slot < 0) return false;            // a volume that is not mapped yet

    pti::mmf::ClientIndex& ci = *im->vols[(size_t)slot].mmf;
    ci.applyDelta(added, dead);
    im->vols[(size_t)slot].updateVersion = updateVersion;

    // Marks every cached result set as no longer an exact answer (see Query).
    const uint64_t changeSeq = _changeSeq.fetch_add(1, std::memory_order_relaxed) + 1;

    // Patching the displayed set: snapshot what it is based on, do the expensive part with no
    // lock held (merging or filtering every id takes tens of milliseconds on a 2M row set, and
    // RowAt() on the UI thread must not wait behind that), then publish only if the set is
    // still the one we started from.
    std::shared_ptr<const std::vector<uint32_t>> ids;
    std::shared_ptr<const QueryMatcher>          matcher;
    bool                                         canGrow    = false;
    bool                                         anyFlag    = false;
    uint32_t                                     resultSort = 0;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        ids        = _ids;
        matcher    = _matcher;
        canGrow    = _canGrow;
        anyFlag    = _any;
        resultSort = _resultSort;
    }

    constexpr size_t kMaxMergeIds = 1u << 21;      // ~8 MB of ids
    const uint32_t   vslot        = (uint32_t)slot << kVolShift;

    // Died-in-this-batch lookup: the old linear scan cost O(n x dead) with the lock held.
    bool                         dropped = false;
    std::unordered_set<uint32_t> deadSet;
    if (!dead.empty()) {
        deadSet.reserve(dead.size() * 2);
        for (uint32_t d : dead) deadSet.insert(d & kIdMask);
    }

    if (canGrow && ids && matcher) {
        // ---- name order: new rows are merged in, dead rows dropped, in one new array ----
        std::shared_ptr<std::vector<uint32_t>> grown;
        if (!added.empty()) {
            if (ids->size() > kMaxMergeIds) {
                std::lock_guard<std::mutex> lk(_mtx);
                if (_ids == ids) _dirty = true;     // too big to copy per batch: rebuild later
            } else {
                auto less = [&im](uint32_t a, uint32_t b) {
                    const uint32_t sa = a >> kVolShift;
                    const uint32_t sb = b >> kVolShift;
                    if (sa != sb) return sa < sb;             // volume slot order = scan order
                    if (sa >= im->vols.size()) return false;
                    return im->vols[sa].mmf->compare((pti::mmf::RecId)(a & kIdMask),
                                                     (pti::mmf::RecId)(b & kIdMask)) < 0;
                };
                std::vector<uint32_t> ins;
                ins.reserve(added.size());
                RowMatcher rows(ci.store(), *matcher);
                for (uint32_t id : added) {
                    const pti::mmf::RecId rid = (pti::mmf::RecId)(id & kIdMask);
                    if (!ci.isCurrent(rid)) continue;                 // superseded already
                    const pti::mmf::Record* r = ci.store().record(rid);
                    if (!r) continue;
                    if (!anyFlag && !rows.match(rid, *r)) continue;
                    const uint32_t packed = vslot | rid;
                    if (std::binary_search(ids->begin(), ids->end(), packed, less)) continue;
                    ins.push_back(packed);
                }
                if (!ins.empty()) {
                    std::sort(ins.begin(), ins.end(), less);
                    grown = std::make_shared<std::vector<uint32_t>>();
                    grown->reserve(ids->size() + ins.size());
                    std::merge(ids->begin(), ids->end(), ins.begin(), ins.end(),
                               std::back_inserter(*grown), less);
                }
            }
        }
        if (!deadSet.empty()) {
            const std::vector<uint32_t>& base = grown ? *grown : *ids;
            auto kept = std::make_shared<std::vector<uint32_t>>();
            kept->reserve(base.size());
            for (uint32_t packed : base) {
                if ((packed & ~kIdMask) == vslot && deadSet.count(packed & kIdMask) &&
                    !ci.isCurrent((pti::mmf::RecId)(packed & kIdMask)))
                    continue;                                    // this row died
                kept->push_back(packed);
            }
            if (kept->size() != base.size()) {
                grown   = std::move(kept);
                dropped = true;
            }
        }
        if (grown) {
            std::lock_guard<std::mutex> lk(_mtx);
            if (_ids == ids) {                       // still the same set: publish the patch
                _ids     = grown;
                _nameIds = grown;                    // same set: the name-ordered copy follows
                _idsSeq  = changeSeq;                // complete up to this batch again
                _idsBorn = ::GetTickCount64();       // and still fresh: keep the grace open
            }
        }
    } else if (ids && matcher && resultSort >= 1 && (!added.empty() || !deadSet.empty())) {
        // Ordered by size/date/folder: re-sorting for a handful of new rows would cost a full
        // pass, so they are put at the end (the next refresh re-orders everything). The rows
        // stay visible within one batch, which is what matters here. Rows this batch superseded
        // are dropped right away: leaving them in the set made RowAt() refuse a row it could
        // no longer rebuild, which the list painted as a blank line.
        //
        // The folder order is laid out as [ascending head 1k][middle][descending head 1k
        // ascending], so its first and last 1000 rows are the two windows the list shows. New
        // rows are inserted just *before* that tail: both windows keep their contents and their
        // indices, so nothing a user is looking at moves - only the unordered middle grows.
        std::vector<uint32_t> extra;
        if (!added.empty()) {
            RowMatcher rows(ci.store(), *matcher);
            for (uint32_t id : added) {
                const pti::mmf::RecId   rid = (pti::mmf::RecId)(id & kIdMask);
                const pti::mmf::Record* r   = ci.store().record(rid);
                if (!r || !rows.match(rid, *r)) continue;
                // Reported as dead and yet still current: this is an in-place metadata update
                // of a row the set already holds (a rename/link swap uses a new RecId).
                // Appending it again would show the same file twice, so it is skipped here as
                // well - the name order above detects the same case with its binary search.
                if (deadSet.count(rid) && ci.isCurrent(rid)) continue;
                extra.push_back(vslot | rid);
            }
        }
        std::shared_ptr<std::vector<uint32_t>> grown;
        if (!extra.empty()) {
            grown    = std::make_shared<std::vector<uint32_t>>(*ids);
            size_t at = grown->size();                  // size/date: at the end (fully ordered)
            if (resultSort >= 6 && grown->size() > 2 * kSortTopN)
                at = grown->size() - kSortTopN;         // folder: into the middle, before the tail
            grown->insert(grown->begin() + (ptrdiff_t)at, extra.begin(), extra.end());
        }
        if (!deadSet.empty()) {
            // The ordered tail cannot be re-sorted here, but a dead row must not stay in the
            // set either: RowAt() cannot rebuild one that was never rendered, which showed up
            // as a blank line until the next refresh.
            const std::vector<uint32_t>& base = grown ? *grown : *ids;
            auto kept = std::make_shared<std::vector<uint32_t>>();
            kept->reserve(base.size());
            for (uint32_t packed : base) {
                if ((packed & ~kIdMask) == vslot && deadSet.count(packed & kIdMask) &&
                    !ci.isCurrent((pti::mmf::RecId)(packed & kIdMask)))
                    continue;                            // this row died
                kept->push_back(packed);
            }
            if (kept->size() != base.size()) {
                grown   = std::move(kept);
                dropped = true;
            }
        }
        if (grown) {
            std::lock_guard<std::mutex> lk(_mtx);
            if (_ids == ids) {
                _ids = grown;
                if (!extra.empty())
                    _sortedFully = false;                // the tail is no longer part of the order
                _idsSeq      = changeSeq;
                _idsBorn     = ::GetTickCount64();
            }
        }
    }

    // Only a row that really disappeared can make an in-flight scan stale; write-only and
    // no-op batches must not force a rescan (they arrive every few hundred ms).
    if (dropped) _deltaSeq.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool LocalIndexProvider::ResultCount(size_t& out) const {
    std::lock_guard<std::mutex> lk(_mtx);
    if (!_ids) return false;
    out = _ids->size();
    return true;
}

bool LocalIndexProvider::ResultsCanGrow() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _canGrow && _ids != nullptr && !_dirty;
}

uint64_t LocalIndexProvider::Generation() const {
    std::shared_ptr<Impl> im;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        im = _impl;
    }
    if (!im) return 0;
    uint64_t gen = 0;
    for (const auto& v : im->vols) {
        const pti::mmf::Header* h = v.mmf->store().header();
        if (h) gen = std::max(gen, h->generation);
    }
    return gen;
}


bool LocalIndexProvider::ResultsSortedByField() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _resultSort >= 1 && kSortNameDesc != _resultSort;   // the name column is still a name order
}

size_t LocalIndexProvider::VolumeCount() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _impl ? _impl->vols.size() : 0;
}

void LocalIndexProvider::DropStaleResults() {
    std::lock_guard<std::mutex> lk(_mtx);
    _cache.clear();      // a cached set can be seconds old: rebuild instead of re-serving it
    _dirty = true;       // and never take the displayed set as a complete narrowing source
}

bool LocalIndexProvider::HasResults() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _ids != nullptr && !_ids->empty();
}

bool LocalIndexProvider::SortCurrent(uint32_t sort, uint32_t& total, std::string& err,
                                     std::function<void()> onRowsChanged) {
    total = 0;
    std::shared_ptr<Impl>                        im;
    std::shared_ptr<const std::vector<uint32_t>> nameIds;
    uint64_t                                     seq  = 0;
    uint64_t                                     sortNow = 0;
    const uint64_t                               myGen = _queryGen.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(_mtx);
        if (!_impl || !_nameIds || _nameIds->empty()) {
            err = "no result set to sort";
            return false;
        }
        im        = _impl;
        nameIds   = _nameIds;
        seq       = _idsSeq;
        sortNow   = _resultSort;
    }

    if (0 == sort || kSortNameDesc == sort) {
        // Name order: the array is already in it (the query produces it), so both directions
        // are the same array with the flag set - no sort at all.
        total = (uint32_t)nameIds->size();
        {
            std::lock_guard<std::mutex> lk(_mtx);
            _reverse     = (kSortNameDesc == sort);
            _ids         = nameIds;
            _nameIds     = nameIds;
            _resultSort  = sort;
            _canGrow     = true;             // name order: deltas can merge new rows in place
            _dirty       = false;
            _sortedFully = true;
            _idsSeq      = seq;
            _idsBorn     = ::GetTickCount64();
        }
        if (onRowsChanged) onRowsChanged();
        return true;
    }

    // Reversing a fully ordered list is a copy, not a sort: that is what a header toggles.
    // Only size/date are fully ordered; the folder column keeps its tail in name order and is
    // served by its cached heads instead.
    if (sort >= 1 && sort <= 4 && ((sortNow == sort + 1) || (sortNow == sort - 1))) {
        bool flip = false;
        {
            std::lock_guard<std::mutex> lk(_mtx);
            flip = _sortedFully && _ids != nullptr;      // one array, read backwards
        }
        if (flip) {
            {
                std::lock_guard<std::mutex> lk(_mtx);
                _reverse    = !_reverse;                 // no copy at all
                _resultSort = sort;
                _idsBorn    = ::GetTickCount64();
                total       = (uint32_t)_ids->size();
            }
            if (onRowsChanged) onRowsChanged();
            return true;
        }
    }

    std::atomic<bool> aborted{false};
    auto ordered = sortSet(im, nameIds, sort, aborted, onRowsChanged, seq);
    if (!ordered) {
        err = kQueryAborted;
        return false;
    }
    if (_queryGen.load(std::memory_order_relaxed) != myGen) {
        err = kQueryAborted;
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _ids   = ordered;
        total  = (uint32_t)_ids->size();
        _resultSort  = sort;
        _canGrow     = false;
        _dirty       = false;
        _sortedFully = (sort <= 4);          // the folder column only orders its top rows
        _idsSeq      = seq;
        _idsBorn     = ::GetTickCount64();   // the refresh may reuse this set inside the window
    }
    if (onRowsChanged) onRowsChanged();
    LOG(INFO) << "[Explorer/index] sorted " << total << " row(s) by "
              << (sort >= 6 ? "folder" : sort <= 2 ? "size" : "mtime") << " ("
              << ((sort & 1) ? "desc" : "asc") << ") without rescanning";
    return true;
}

bool LocalIndexProvider::Query(const std::wstring& text, const std::wstring& folder,
                               uint32_t sort, uint32_t& total, std::string& err,
                               std::function<void()> onRowsChanged) {
    total = 0;
    std::shared_ptr<Impl> im;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        im = _impl;
    }
    if (!im || !im->ready) {
        err = "index not loaded";
        setError(err);
        return false;
    }

    // Same query parsing as the service side: a separator means "match the path",
    // `*.ext` is an extension filter and other wildcards are whole-name globs.
    const std::wstring pathQuery = NormalizeQuerySeparators(text);
    const bool         byPath    = LooksLikePathQuery(pathQuery);

    uint32_t flags = 0;
    if (HasWildcard(pathQuery)) flags |= (uint32_t)kQueryFlagWildcards;
    if (byPath) flags |= (uint32_t)kQueryFlagMatchPath;

    QuerySpec spec;
    // "*.xml" reaches the matcher as a whole-name glob (its suffix shape), which is the same
    // comparison an extension filter would do - one code path for every wildcard query.
    spec.text       = ZW_W2UTF(pathQuery);
    spec.folder     = ZW_W2UTF(folder);
    spec.flags      = flags;
    spec.sort       = sort;
    spec.maxResults = 0;              // collect every match; rows are built on demand
    spec.offset     = 0;
    // Size/date orders still return every match, but only the first 20000 rows need to
    // be ordered (std::partial_sort): the tail stays in scan order. 10000 rows is far
    // past anything a user scrolls through, and it turns a ~1.4 s full sort into ~50 ms.
    spec.partialM   = 10000;

    // The scan walks each volume's name-ordered block index and matches names straight
    // out of the mapping; result ids are packed with the volume slot (kVolShift).
    {
        const double   t0     = nowMs();
        // CancelQuery() bumps this; a superseded query stops within a few thousand records.
        const uint64_t myGen   = _queryGen.load(std::memory_order_relaxed);
        std::atomic<bool> aborted{ false };
        auto cancelled = [&]() -> bool {
            if (_queryGen.load(std::memory_order_relaxed) == myGen) return false;
            aborted = true;
            return true;
        };
        std::string needle = spec.text;
        for (char& c : needle)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        // One matcher per query (term split + skip tables built once), used for every record
        // below and kept for ApplyDelta so an incremental insert makes the same decision.
        // An empty box and "*" produce no terms at all, which means "match everything".
        auto       matcher = std::make_shared<const QueryMatcher>(needle);
        const bool any     = matcher->any();

        // A "d:\..." term only concerns the volume that letter refers to today; two different
        // drives in one query can never be satisfied at once.
        std::vector<bool> volOk(im->vols.size(), true);
        if (const char drive = matcher->drive(); drive && !matcher->driveConflict()) {
            const uint32_t serial = VolumeSerialOfDrive(drive);
            for (size_t vi = 0; vi < im->vols.size(); ++vi)
                volOk[vi] = (serial != 0 && im->vols[vi].serial == serial);
        } else if (matcher->driveConflict()) {
            volOk.assign(im->vols.size(), false);
        }

        // First page: publish the first kFirstPage rows to the UI while the rest of the scan
        // continues, so a wide query paints in ~10 ms instead of waiting for every name.
        // It only helps when nothing is on screen yet: re-running the same query (the automatic
        // refresh while files change) must keep the rows that are already painted, otherwise
        // everything below row 200 blanks out until the scan finishes - a visible band of empty
        // rows on every refresh.
        constexpr size_t kFirstPage = 200;
        bool             firstPageSent = false;
        const std::string priorPattern = matcher->pattern();
        bool              keepPainted  = false;
        {
            std::lock_guard<std::mutex> lk(_mtx);
            keepPainted = _ids && !_ids->empty() && _needle == priorPattern;
        }
        auto publishFirstPage = [&](const std::vector<uint32_t>& hits) {
            if (keepPainted) return;                 // same query already on screen
            if (firstPageSent || !onRowsChanged || hits.size() < kFirstPage) return;
            firstPageSent = true;
            auto snapshot = std::make_shared<std::vector<uint32_t>>(
                hits.begin(), hits.begin() + (ptrdiff_t)kFirstPage);
            {
                std::lock_guard<std::mutex> lk(_mtx);
                // Display only: the partial set must not be taken as a complete narrowing
                // source (the final publish replaces it).
                _reverse = false;
                _ids     = snapshot;
                _matcher.reset();
                _canGrow = false;
                _dirty   = true;
                _idsSeq  = 0;
            }
            onRowsChanged();
            LOG(INFO) << "[Explorer/index] first " << kFirstPage << " row(s) ready after "
                      << (nowMs() - t0) << " ms";
        };

        // Full pass over every record, split into rank ranges so several threads can read
        // names at once (the scan is memory-latency bound, not CPU bound). Shards keep name
        // order inside them and are concatenated in (volume, rank) order, so the result is
        // already ordered and needs no re-sort. Shard 0 covers the first names, so its first
        // rows are a valid prefix for the first page.
        auto scan = [&]() {
            struct Shard {
                size_t vol   = 0;
                size_t begin = 0;
                size_t end   = 0;
            };
            constexpr size_t kMaxShards = 4;
            size_t           ranks      = 0;
            for (const auto& v : im->vols) ranks += v.mmf->size();

            std::vector<Shard> shards;
            const size_t       perShard = (std::max)(size_t(1), ranks / kMaxShards);
            for (size_t vi = 0; vi < im->vols.size(); ++vi) {
                const size_t n = volOk[vi] ? im->vols[vi].mmf->size() : 0;
                for (size_t b = 0; b < n; b += perShard)
                    shards.push_back({ vi, b, (std::min)(n, b + perShard) });
            }
            if (shards.empty()) shards.push_back({ 0, 0, 0 });

            std::vector<std::vector<uint32_t>> part(shards.size());
            auto work = [&](size_t si) {
                try {
                    const Shard&                 sh = shards[si];
                    if (sh.begin >= sh.end) return;
                    const pti::mmf::ClientIndex& ci = *im->vols[sh.vol].mmf;
                    const pti::mmf::Store&       st = ci.store();
                    const uint32_t               slot = (uint32_t)sh.vol << kVolShift;
                    std::vector<uint32_t>&       out = part[si];
                    out.reserve((sh.end - sh.begin) / 8);
                    // Match-all ("*", empty box): the ordered index only ever holds live
                    // ids (rebuild() filters, applyDelta() erases), so every id is a hit and
                    // no record or name has to be read at all.
                    const bool dumpAll = any && 0 == matcher->drive();
                    RowMatcher rows(st, *matcher);
                    size_t     seen = 0;
                    ci.forEachRange(sh.begin, sh.end, [&](uint32_t id) -> bool {
                        if (0 == (++seen & 4095) && cancelled()) return false;
                        if (!dumpAll) {
                            const pti::mmf::Record* r = st.record((pti::mmf::RecId)id);
                            // Same liveness test as RowAt(): a superseded record (renamed or
                            // overwritten) would be listed but could never be built.
                            if (!r || pti::mmf::tombstoned(*r) || r->nextVersion != 0)
                                return true;
                            if (!rows.match((pti::mmf::RecId)id, *r)) return true;
                        }
                        out.push_back(slot | id);
                        if (0 == si) publishFirstPage(out);
                        return true;
                    });
                } catch (...) {
                    LOG(ERROR) << "[Explorer/index] scan shard " << si << " failed";
                }
            };

            if (shards.size() <= 1) {
                work(0);
            } else {
                std::vector<std::thread> threads;
                threads.reserve(shards.size() - 1);
                for (size_t si = 1; si < shards.size(); ++si)
                    threads.emplace_back(work, si);
                work(0);                                       // the caller keeps the first shard
                for (auto& t : threads) t.join();
            }

            auto   out = std::make_shared<std::vector<uint32_t>>();
            size_t total = 0;
            for (const auto& p : part) total += p.size();
            out->reserve(total);
            for (const auto& p : part) out->insert(out->end(), p.begin(), p.end());
            return out;
        };

        // Resolves a packed id to its record (and keeps the comparators a strict weak order
        // when a volume disappears between the scan and the sort).
        auto recOf = [&im](uint32_t packed) -> const pti::mmf::Record* {
            const size_t vi = (size_t)(packed >> kVolShift);
            if (vi >= im->vols.size()) return nullptr;
            const pti::mmf::Store& st = im->vols[vi].mmf->store();
            return st.record((pti::mmf::RecId)(packed & kIdMask));
        };
        // Name order of the index: volume slot, then the index's own comparator.
        auto recOfLess = [&im](uint32_t a, uint32_t b) {
            const uint32_t sa = a >> kVolShift;
            const uint32_t sb = b >> kVolShift;
            if (sa != sb) return sa < sb;
            if (sa >= im->vols.size()) return false;
            return im->vols[sa].mmf->compare((pti::mmf::RecId)(a & kIdMask),
                                             (pti::mmf::RecId)(b & kIdMask)) < 0;
        };

        // Filters a superset down to the rows that match this query. Order is preserved, so a
        // name-ordered source stays name-ordered (no re-sort needed).
        auto narrow = [&](const std::vector<uint32_t>& src) {
            auto   out  = std::make_shared<std::vector<uint32_t>>();
            size_t seen = 0;
            out->reserve(src.size());
            std::vector<std::pair<const pti::mmf::Store*, std::unique_ptr<RowMatcher>>> rows;
            auto rowsFor = [&](size_t vi) -> RowMatcher& {
                for (auto& e : rows)
                    if (e.first == &im->vols[vi].mmf->store()) return *e.second;
                rows.emplace_back(&im->vols[vi].mmf->store(),
                                  std::make_unique<RowMatcher>(im->vols[vi].mmf->store(), *matcher));
                return *rows.back().second;
            };
            for (uint32_t packed : src) {
                if (0 == (++seen & 4095) && cancelled()) break;
                const size_t vi = (size_t)(packed >> kVolShift);
                if (vi >= im->vols.size() || !volOk[vi]) continue;
                const pti::mmf::Store&  st = im->vols[vi].mmf->store();
                const pti::mmf::Record* r  = st.record((pti::mmf::RecId)(packed & kIdMask));
                if (!r || pti::mmf::tombstoned(*r) || r->nextVersion != 0) continue;
                if (!rowsFor(vi).match((pti::mmf::RecId)(packed & kIdMask), *r)) continue;
                out->push_back(packed);
                publishFirstPage(*out);
            }
            return out;
        };

        // ---- result cache / narrowing source ------------------------------
        // Both need a set that is a SUPERSET of the answer:
        //   * exact hit : the same query is still cached -> no work at all;
        //   * narrowing : the new needle contains a cached one (typing forward) or a cached
        //                 needle is a prefix of the new one (backspace).
        // Only name-ordered sets qualify: the size/date orders are partially sorted.
        // The sort step below publishes its own early rows; the scan's first page is only
        // meaningful for the name order.
        if (spec.sort != 0) onRowsChanged = {};
        const std::string               pattern = matcher->pattern();   // full text (cache key)
        const std::vector<std::string>& patKeys = matcher->keys();      // positive name literals
        std::shared_ptr<const std::vector<uint32_t>> exactIds;
        std::shared_ptr<const std::vector<uint32_t>> srcIds;
        uint64_t    exactSeq   = 0;
        bool        exactStale = false;      // served from the grace window, not re-validated
        uint64_t    srcSeq      = 0;
        bool        srcSameText = false;
        uint64_t    seqNow     = 0;
        {
            std::lock_guard<std::mutex> lk(_mtx);
            seqNow = _changeSeq.load(std::memory_order_relaxed);
            const uint64_t nowTick = ::GetTickCount64();
            auto consider = [&](const std::shared_ptr<const std::vector<uint32_t>>& ids,
                                const std::string& pat, bool anyFlag, uint64_t seq,
                                uint64_t born, bool exactOnly) {
                if (!ids) return;
                // A source set is usable when it holds every name this query accepts. Only a
                // single positive plain name term qualifies (`xml`): its set is exactly "every
                // name containing xml", so it covers our results when `xml` sits inside one of
                // our required literals. Glob, path and multi-term sources are only reused for
                // the exact same text (handled above), since they narrow the set.
                const QueryMatcher src(pat);
                const bool plainSource = src.size() == 1 && !src.negated(0) && !src.drive() &&
                                         !src.term(0).path() &&
                                         !NameMatcher::hasWildcard(src.term(0).pattern());
                bool superset = anyFlag;
                if (!superset && plainSource && src.pattern() == pat) {
                    for (const auto& key : patKeys)
                        if (!key.empty() && key.find(pat) != std::string::npos) {
                            superset = true;
                            break;
                        }
                }
                if (!superset) return;
                if (pat == pattern && anyFlag == any && !exactIds) {
                    if (seq == seqNow) {
                        exactIds   = ids;                   // nothing changed since it was built
                        exactSeq   = seq;
                        exactStale = false;
                        return;
                    }
                    // Wide set inside its grace window: serve it as produced rather than
                    // re-validating every name (nothing is synced into it either).
                    if (born && ids->size() >= kGraceMinIds && nowTick - born < kStaleGraceMs) {
                        exactIds   = ids;
                        exactSeq   = seq;
                        exactStale = true;
                        return;
                    }
                }
                if (exactOnly) return;      // this candidate may only answer, not narrow
                // Prefer a set produced by this very text over a smaller one from another text:
                // it is the freshest description of the answer (`_ids` above all), while a
                // smaller foreign set may have been built before the newest files existed.
                const bool sameText = (pat == pattern && anyFlag == any);
                if (!srcIds || (sameText && !srcSameText) ||
                    (sameText == srcSameText && ids->size() < srcIds->size())) {
                    srcIds     = ids;                       // re-validated by narrow()
                    srcSeq     = seq;
                    srcSameText = sameText;
                }
            };
            // The set on screen is a cached candidate too: same grace window as a cache entry,
            // so re-running a wide query after a batch does not re-validate every name.
            // What is on screen answers an exact hit (it is kept current by the deltas), while
            // the name-ordered copy is what may narrow a different text (a sorted view's set is
            // not in name order, so it must not become a narrowing source).
            if (_ids && _matcher && !_dirty && _idsSeq && _resultVols == im->vols.size())
                consider(_ids, _needle, _any, _idsSeq, _idsBorn, true);
            if (_nameIds && _matcher && _resultVols == im->vols.size())
                consider(_nameIds, _needle, _any, 0, 0, false);
            const bool allVols = std::find(volOk.begin(), volOk.end(), false) == volOk.end();
            if (spec.sort == 0) {
                for (const auto& c : _cache) {
                    if (c.vols != im->vols.size() || c.sort != 0) continue;
                    // A set built for one volume must not answer a query that spans all of them.
                    if (!c.anyVol && (allVols || c.pattern != pattern)) continue;
                    consider(c.ids, c.pattern, c.any, c.seq, c.born, false);
                }
            }
        }

        // ---- produce the hit list -----------------------------------------
        std::shared_ptr<const std::vector<uint32_t>> hits;
        double scanMs = 0;
        double sortMs = 0;
        bool   narrowed = false;

        // Narrowing re-reads one name per source id with a random access; the scan walks the
        // ordered index (mostly sequential) to read one name per record. Measured on 3.93M
        // records: narrow ~0.4 us/id, scan 145 ms (1 char) to 220 ms (3+ chars), so they
        // cross at ~400-550k source ids. Below that, narrowing wins; above it, the scan does.
        constexpr size_t kPreferScanIds = 1u << 19;      // 524288
        if (exactIds) {
            hits = exactIds;                                 // zero work
        } else if (srcIds && srcIds->size() <= kPreferScanIds) {
            hits     = narrow(*srcIds);
            narrowed = true;
        } else {
            // A USN delta may land while we scan (the scan only holds the index's shared lock).
            // Publishing such a hit list would bring back ids the delta just killed, so publish
            // only a set scanned after the last structural change.
            for (int attempt = 0;; ++attempt) {
                const uint64_t seq0 = _deltaSeq.load(std::memory_order_relaxed);
                const double   s0   = nowMs();
                auto           fresh = scan();
                const double   s1    = nowMs();
                scanMs += s1 - s0;
                hits = fresh;
                (void)sortMs;
                std::unique_lock<std::mutex> lk(_mtx);
                if (_deltaSeq.load(std::memory_order_relaxed) == seq0 || attempt >= 2) break;
                lk.unlock();
                LOG(INFO) << "[Explorer/index] query raced with a USN batch; rescanning";
            }
        }

        if (aborted) {
            err = kQueryAborted;                 // a newer keystroke superseded this query
            return false;
        }
        total = (uint32_t)hits->size();

        // Order by size/date on request: the set above is name ordered (scan or narrow), so it
        // doubles as the narrowing source while the sorted order is displayed.
        std::shared_ptr<const std::vector<uint32_t>> nameOrder;
        bool                                         sortedFully = false;
        // 0 / 5 are the name column (the scan already produces it); 1-4 and 6-7 are field orders.
        if ((spec.sort >= 1 && spec.sort <= 4) || spec.sort >= 6) {
            const double s0 = nowMs();
            nameOrder       = hits;
            auto ordered    = sortSet(im, hits, spec.sort, aborted, onRowsChanged, seqNow);
            if (!ordered) {
                err = kQueryAborted;
                return false;
            }
            hits        = ordered;
            sortedFully = (spec.sort <= 4);     // the folder column only orders its top rows
            sortMs     += nowMs() - s0;
        }

        {
            std::lock_guard<std::mutex> lk(_mtx);
            const auto& newName = nameOrder ? nameOrder : hits;
            // 0 = forwards; 5 (name) and 7 (folder) are the same array read backwards. The
            // folder order is built ascending in both of its windows, so its descending
            // direction must keep the flag sortSet() set.
            _reverse = (kSortNameDesc == spec.sort) || (7 == spec.sort);
            _ids         = hits;
            _nameIds     = newName;
            _sortedFully = sortedFully;
            _needle      = pattern;
            _any         = any;
            // Only a name-ordered set can be extended in place: the size/date orders are
            // partially sorted (partialM), so their tail cannot be merged into. Both name
            // directions share one ascending array (see _reverse), so both are mergeable.
            // A set served from the grace window is not current: do not let it be taken as
            // exact, and do not merge deltas into it.
            _canGrow     = (0 == spec.sort || kSortNameDesc == spec.sort) && !exactStale;
            _matcher     = matcher;
            _dirty       = false;
            _resultSort  = spec.sort;
            _resultVols  = im->vols.size();
            _idsSeq      = exactStale ? exactSeq : seqNow;
            _idsBorn     = ::GetTickCount64();

            // Cache the set for the next few queries (no tiny results). The name-ordered copy
            // is stored, so it serves both the name column and later sorts.
            // A set that was itself served stale keeps its original age, so the grace window
            // is not extended by re-running the same query.
            if (total >= kCacheMinIds && !exactStale) {
                CacheEntry e;
                e.pattern = pattern;
                e.any     = any;
                e.sort    = 0;                               // the ids are always name ordered
                e.vols    = im->vols.size();
                e.anyVol  = volOk.size() == im->vols.size() &&
                            std::find(volOk.begin(), volOk.end(), false) == volOk.end();
                // A narrowed set may be missing rows added after its source was produced:
                // keep the source's sequence so it is never taken as an exact answer.
                e.seq     = narrowed ? srcSeq : seqNow;
                e.tick    = ::GetTickCount64();
                e.born    = e.tick;
                e.ids     = _nameIds;
                cacheStore(e);
            }
        }

        LOG(INFO) << "[Explorer/index] query '" << needle << "' (" << matcher->size()
                  << " term(s)) -> " << total << " ids over "
                  << im->vols.size() << " volume(s) in " << (nowMs() - t0) << " ms (scan "
                  << scanMs << ", sort " << sortMs
                  << (exactIds ? (exactStale ? ", cache hit (5s grace)" : ", cache hit") : "")
                  << (narrowed ? (srcIds->size() == total
                                      ? std::string(", narrowed (same set)")
                                      : ", narrowed from " + std::to_string(srcIds->size()))
                               : "")
                  << ")";
        return true;
    }
}
bool LocalIndexProvider::RowAt(size_t index, FileEntry& out) const {
    std::shared_ptr<Impl>                        im;
    std::shared_ptr<const std::vector<uint32_t>> ids;
    bool reverse = false;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        im      = _impl;
        ids     = _ids;
        reverse = _reverse;
    }
    if (!im || !ids || index >= ids->size()) return false;
    const uint32_t packed = (*ids)[reverse ? ids->size() - 1 - index : index];
    const size_t   vi     = (size_t)(packed >> kVolShift);
    if (vi >= im->vols.size()) return false;

    const pti::mmf::ClientIndex& ci = *im->vols[vi].mmf;
    const pti::mmf::Store&       st = ci.store();
    const pti::mmf::RecId        id = (pti::mmf::RecId)(packed & kIdMask);
    const pti::mmf::Record*      r  = st.record(id);
    // A superseded record (renamed/deleted while the result set was cached) must not be built
    // from the index: fullPath() would resolve it to its current version and show that row at
    // the old position (e.g. a deleted file popping up as "$R...txt" in $Recycle.Bin). Serve
    // the values this row had the last time it was rendered instead - the list keeps it until
    // the next query replaces the set, which every USN batch schedules.
    if (!r || pti::mmf::tombstoned(*r) || r->nextVersion != 0) {
        auto it = im->rowSnapshot.find(packed);
        if (it != im->rowSnapshot.end()) {
            out = it->second;
            return true;
        }
        if (r) {
            LOG(WARNING) << "[Explorer/index] row " << index << ": id " << id
                         << " is dead (attrs=" << r->attrs << ", nextVersion=" << r->nextVersion
                         << ", frn=" << r->frn << ") and was never rendered";
        } else {
            LOG(WARNING) << "[Explorer/index] row " << index << ": id " << id
                         << " is outside the generation (count="
                         << (st.header() ? st.header()->count : 0) << ")";
        }
        return false;
    }
    out.path  = ZW_UTF2W(ci.fullPathOf(id));
    if (out.path.empty() || L"" == LeafNameOf(out.path)) {
        LOG(WARNING) << "[Explorer/index] row " << index << ": id " << id
                     << " has an unusable path '" << out.path << "' (frn=" << r->frn
                     << ", parent=" << r->parent << ")";
    }
    out.size  = pti::mmf::recSize(*r);
    out.mtime = (int64_t)pti::mmf::recMtime(*r);
    out.attrs = (uint32_t)r->attrs;
    if (im->rowSnapshot.size() >= Impl::kRowSnapshots) im->rowSnapshot.clear();
    im->rowSnapshot[packed] = out;
    return true;
}


} // namespace editor_app
