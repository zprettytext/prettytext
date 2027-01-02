#include "mmf_client_index.h"

#include <algorithm>
#include <cstring>

namespace pti {
namespace mmf {

namespace {

// ASCII case folding, same rule the service uses (foldByte in database.cpp).
inline unsigned char foldCh(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

// Case-insensitive compare of two raw names (no folded arena on the client).
inline int compareFolded(const char* a, unsigned la, const char* b, unsigned lb) {
    const unsigned n = la < lb ? la : lb;
    for (unsigned i = 0; i < n; ++i) {
        const int c = (int)foldCh((unsigned char)a[i]) - (int)foldCh((unsigned char)b[i]);
        if (c) return c < 0 ? -1 : 1;
    }
    if (la != lb) return la < lb ? -1 : 1;
    return 0;
}

} // namespace

bool ClientIndex::open(const std::wstring& storePath, std::string& err) {
    close();                                  // exclusive lock
    if (!st_.openReadOnly(storePath, err)) return false;
    {
        std::unique_lock<std::shared_mutex> lk(mtx_);
        index_.setLess([this](RecId a, RecId b) { return compare(a, b) < 0; });
    }
    rebuild();                                // exclusive lock
    return true;
}

void ClientIndex::close() {
    std::unique_lock<std::shared_mutex> lk(mtx_);
    index_.clear();
    reach_.clear();
    st_.close();
}

namespace {

// NTFS keeps its own bookkeeping files in the first 16 records of the volume: $MFT, $Bitmap,
// $LogFile, $Extend, ... Win32 never reports them (they cannot even be opened), so Explorer
// and Everything do not show them either. They are still ordinary records in a raw MFT dump,
// which is where our index comes from. The two real folders Windows does report ($Recycle.Bin,
// $WinREAgent) have record numbers beyond that range and are kept.
//
// Record numbers 0..15 of a volume are the filesystem's own records; the number lives in the
// low 48 bits of `frn` (high 16 = sequence). The volume root (name ".") stays.
constexpr u64 kSystemRecordLimit = 15;
constexpr u64 kNumberMask        = 0x0000FFFFFFFFFFFFull;

} // namespace

// A path only exists when every link up to the volume root is live and still belongs to the
// same file (see Store::fullPath()). This is what keeps children of a deleted directory out of
// the index: NTFS emits no delete event for them, so their own record stays live forever.
// The answer is memoized per row, and a row's parent was normally allocated before it, so the
// walk usually stops at the parent's memo entry after one hop.
bool ClientIndex::reachable(RecId id) {
    if (reach_.empty() || id >= reach_.size()) return false;
    if (const u8 memo = reach_[id]) return memo == 1;
    RecId cur = id;
    bool  ok  = false;
    for (u32 hop = 0; hop < 512; ++hop) {
        const Record* r = st_.record(cur);
        if (!r || tombstoned(*r) || r->nextVersion != 0) break;
        if (r->parent == INVALID_REC) { ok = true; break; }        // volume root
        const RecId   p  = st_.resolveLive(r->parent);
        const Record* pr = st_.record(p);
        if (!pr || p == cur || tombstoned(*pr) || pr->frn != r->parentFrn) break;
        if (const u8 memo = reach_[p]) { ok = (memo == 1); break; }
        cur = p;
    }
    reach_[id] = ok ? 1 : 2;
    return ok;
}

bool ClientIndex::isIndexable(RecId id, const Record& r) {
    const char* nm     = r.nameLen ? st_.name(r) : nullptr;
    const bool  isRoot = r.nameLen == 1 && nm[0] == '.';
    if ((r.frn & kNumberMask) <= kSystemRecordLimit && !isRoot) return false;
    // An unresolved parent means the directory it lived in was deleted: the file record is an
    // orphan that no directory reaches (`$FILE_NAME` still points at the freed record). NTFS
    // keeps such records until the space is reused, so a raw MFT scan sees them, but they are
    // not files any more - fullPath() could only render them as "C:\name".
    if (r.parent == INVALID_REC && !isRoot) return false;
    // Anything under a metadata directory ($Extend\$Quota, ...) is bookkeeping too.
    if (nm && nm[0] == '$') {
        const RecId   p  = st_.resolveLive(r.parent);
        const Record* pr = st_.record(p);
        if (pr && (pr->frn & kNumberMask) <= kSystemRecordLimit && pr->nameLen &&
            st_.name(*pr)[0] == '$')
            return false;
    }
    return reachable(id);
}

void ClientIndex::rebuild() {
    std::unique_lock<std::shared_mutex> lk(mtx_);
    std::vector<uint32_t> ids;
    if (!st_.valid()) {
        index_.clear();
        return;
    }
    const Header* h = st_.header();
    reach_.assign((size_t)h->count, 0);
    ids.reserve((size_t)h->count);
    for (u64 i = 0; i < h->count; ++i) {
        const RecId   id = (RecId)i;
        if (!isCurrent(id)) continue;
        const Record* r = st_.record(id);
        if (!r || !isIndexable(id, *r)) continue;
        ids.push_back((uint32_t)id);
    }
    index_.rebuild(ids);
}

void ClientIndex::applyDelta(const std::vector<RecId>& added,
                             const std::vector<RecId>& maybeDead) {
    std::unique_lock<std::shared_mutex> lk(mtx_);
    // Rows appended since the last rebuild need their memo slot. An entry that is already
    // resolved may go stale when an ancestor is deleted by this very delta; the row then stays
    // in the ordered index until the next rebuild and is dropped at render time (fullPath()
    // re-checks the chain), which is the same trade-off the rest of the delta protocol makes.
    const Header* h = st_.header();
    if (h && reach_.size() < h->count) reach_.resize((size_t)h->count, 0);
    for (RecId id : maybeDead)
        if (!isCurrent(id)) index_.erase(id);

    std::vector<uint32_t> ins;
    ins.reserve(added.size());
    for (RecId id : added) {
        if (!isCurrent(id)) continue;
        // An id reported as both "new" and "superseded" is an in-place update: erasing
        // and re-inserting it would duplicate the entry, so it is left untouched.
        if (std::find(maybeDead.begin(), maybeDead.end(), id) != maybeDead.end()) continue;
        const Record* r = st_.record(id);
        if (r && !isIndexable(id, *r)) continue;               // bookkeeping / unreachable row
        ins.push_back(id);
    }
    if (!ins.empty()) index_.insertBatch(ins);
}

bool ClientIndex::isCurrent(RecId id) const {
    const Record* r = st_.record(id);
    if (!r || tombstoned(*r)) return false;
    return r->nextVersion == 0;
}

int ClientIndex::compare(RecId a, RecId b) const {
    const Record* ra = st_.record(a);
    const Record* rb = st_.record(b);
    if (!ra || !rb) return (ra ? -1 : (rb ? 1 : 0));
    const int c = compareFolded(st_.name(*ra), ra->nameLen, st_.name(*rb), rb->nameLen);
    if (c) return c;
    if (ra->parentFrn != rb->parentFrn) return ra->parentFrn < rb->parentFrn ? -1 : 1;
    if (ra->frn != rb->frn) return ra->frn < rb->frn ? -1 : 1;
    return a < b ? -1 : (a > b ? 1 : 0);
}

bool ClientIndex::nameOf(RecId id, std::string& out) const {
    const RecId live = st_.resolveLive(id);
    const Record* r   = st_.record(live);
    if (!r) return false;
    out.assign(st_.name(*r), r->nameLen);
    return true;
}

std::string ClientIndex::fullPathOf(RecId id) const { return st_.fullPath(id); }

} // namespace mmf
} // namespace pti
