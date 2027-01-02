#pragma once
// ---------------------------------------------------------------------------
// mmf_client_index.h - P8 client view: read-only generation + name-ordered index.
//
// Combines the two pieces built earlier:
//   mmf::Store      : read-only mapping of one EVCM1 generation (records + names)
//   mmf::BlockIndex : 1024-ids-per-block name-ordered index (insert/erase/rank/walk)
//
// Threading: the GUI scans the index on a query thread while the change-stream thread
// applies deltas, so every access to the block array goes through mtx_ (shared for
// scans/reads, exclusive for rebuild/applyDelta/close). Without it a concurrent
// insert reallocates blocks_ under a forEach() and the scan iterates freed memory.
//
// The comparator is (folded name, parentFrn, frn) - the same key order the GUI sorts
// by - and dead records (tombstone or superseded version) are never inserted.
// Folded compare is done on the fly (no folded arena; AVX2 folding is a later step).
// ---------------------------------------------------------------------------
#include "mmf_block_index.h"
#include "mmf_store.h"

#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

namespace pti {
namespace mmf {

class ClientIndex {
public:
    // Opens a generation and builds the name-ordered index from it.
    bool open(const std::wstring& storePath, std::string& err);
    void close();

    // Rebuilds the ordered index from scratch (used at startup / after a remap).
    void rebuild();

    // Incremental maintenance from an IPC delta: new ids are inserted, ids that are
    // now dead (tombstone or superseded version) are erased.
    void applyDelta(const std::vector<RecId>& added, const std::vector<RecId>& maybeDead);

    size_t size() const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        return index_.size();
    }
    size_t blocks() const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        return index_.blocks();
    }
    size_t bytes() const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        return index_.bytes();
    }
    RecId idAt(size_t rank) const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        return index_.at(rank);
    }

    const Store& store() const { return st_; }

    // Name / path helpers (resolve through the version chain when needed). They only
    // read the mapping, so they take no index lock.
    bool        nameOf(RecId id, std::string& out) const;
    std::string fullPathOf(RecId id) const;

    // In-order walk of the ordered index (the scan path). The shared lock keeps a
    // concurrent applyDelta()/rebuild() from reallocating the block array underneath.
    template <class Fn> void forEach(Fn&& fn) const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        index_.forEach(std::forward<Fn>(fn));
    }
    // Same, restricted to a rank range: several threads can walk disjoint ranges at once,
    // each holding the shared lock on its own.
    template <class Fn> void forEachRange(size_t begin, size_t end, Fn&& fn) const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        index_.forEachRange(begin, end, std::forward<Fn>(fn));
    }

    // True when the record is the current, live version. Reads the mapping only; it is
    // called from applyDelta()/rebuild() while they already hold the exclusive lock.
    bool isCurrent(RecId id) const;

    std::string verify() const {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        return index_.verify();
    }
    // Comparator used by the index (exposed for tests). No lock: the index calls it
    // while it is already locked, and it only reads the mapping.
    int compare(RecId a, RecId b) const;

private:
    // True when the record belongs in the ordered index (no bookkeeping record, no orphan).
    // Fills reach_ as it walks, so a rebuild pays this once per row and not once per level.
    bool isIndexable(RecId id, const Record& r);
    // True when every link from `id` up to the volume root is live and belongs to the same
    // file. Memoized: deleting a directory makes every row below it unreachable at once, and
    // a row that is not reachable has no path to show (Store::fullPath() reports "" too).
    bool reachable(RecId id);

    Store           st_;
    BlockIndex      index_;
    mutable std::shared_mutex mtx_;
    std::vector<u8> reach_;        // 0 = unknown, 1 = reachable, 2 = unreachable
};

} // namespace mmf
} // namespace pti
