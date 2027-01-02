#pragma once
// ---------------------------------------------------------------------------
// mmf_block_index.h - P8 client-side name-ordered RecId index.
//
// "1024 blocks + two-level array" (no balanced tree):
//
//   blocks_[i] : 1024 ids (sorted inside the block)     4 KB each, page friendly
//   firstKeys_ : blocks_[i].ids[0]                      parallel, for locate()
//   prefix_    : element count before block i           parallel, for at(rank)
//
// With ~3.9M ids this is ~3,840 blocks: locate() and at() are 12-step binary
// searches over ~15 KB of index arrays (L1/L2 resident), the whole collect is
// read in block order (nearly sequential), and insert costs one <=4 KB memmove.
//
// Ordering is supplied by a caller comparator (for us: name -> parentFrn -> frn).
// Single-threaded by contract: the caller serializes updates against scans
// (mmf::ClientIndex owns that lock).
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pti {
namespace mmf {

class BlockIndex {
public:
    static constexpr size_t kCap        = 1024;          // ids per block
    static constexpr size_t kMergeBelow = kCap / 4;      // merge when a block gets thin

    using Less = std::function<bool(uint32_t, uint32_t)>;   // true => a before b

    // Must be set before the index is filled.
    void setLess(Less less) { less_ = std::move(less); }

    size_t size() const { return total_; }
    bool   empty() const { return total_ == 0; }
    size_t blocks() const { return blocks_.size(); }

    void clear() {
        blocks_.clear();
        firstKeys_.clear();
        prefix_.clear();
        total_ = 0;
    }

    // Bulk build: sorts `ids` with the comparator and packs them into full blocks.
    void rebuild(std::vector<uint32_t>& ids) {
        clear();
        if (ids.empty()) return;
        std::sort(ids.begin(), ids.end(), less_);
        const size_t nb = (ids.size() + kCap - 1) / kCap;
        blocks_.reserve(nb);
        firstKeys_.reserve(nb);
        prefix_.reserve(nb);
        for (size_t b = 0; b < nb; ++b) {
            const size_t begin = b * kCap;
            const size_t n     = std::min(kCap, ids.size() - begin);
            auto         blk   = std::make_unique<Block>();
            std::memcpy(blk->ids, ids.data() + begin, n * sizeof(uint32_t));
            blk->n = (uint32_t)n;
            const uint32_t firstKey = blk->ids[0];      // read before the move
            blocks_.push_back(std::move(blk));
            firstKeys_.push_back(firstKey);
            prefix_.push_back(total_);
            total_ += n;
        }
    }

    // Rank lookup: the id at position `rank` in name order. O(log blocks).
    uint32_t at(size_t rank) const {
        if (rank >= total_) return INVALID;
        const size_t b = blockOfRank(rank);
        return blocks_[b]->ids[rank - prefix_[b]];
    }

    // In-order walk; ids inside a block are contiguous, so this is cache friendly.
    template <class Fn> void forEach(Fn&& fn) const {
        for (const auto& blk : blocks_)
            for (uint32_t i = 0; i < blk->n; ++i) fn(blk->ids[i]);
    }

    // In-order walk of ranks [begin, end), for splitting a scan across threads. `fn` returns
    // false to stop the walk early (used when a query is superseded mid-scan).
    template <class Fn> void forEachRange(size_t begin, size_t end, Fn&& fn) const {
        if (begin >= end || begin >= total_ || blocks_.empty()) return;
        if (end > total_) end = total_;
        size_t b = blockOfRank(begin);
        size_t i = begin - prefix_[b];
        for (; b < blocks_.size() && prefix_[b] < end; ++b) {
            const Block&    blk = *blocks_[b];
            const size_t    lim = (std::min)((size_t)blk.n, end - prefix_[b]);
            const uint32_t* ids = blk.ids;
            for (; i < lim; ++i)
                if (!fn(ids[i])) return;
            i = 0;
        }
    }

    // Returns the rank the id was inserted at, or INVALID on failure.
    size_t insert(uint32_t id) {
        if (blocks_.empty()) {
            auto blk = std::make_unique<Block>();
            blk->ids[0] = id;
            blk->n      = 1;
            blocks_.push_back(std::move(blk));
            firstKeys_.push_back(id);
            prefix_.push_back(0);
            total_ = 1;
            return 0;
        }

        size_t b = locateBlock(id);
        Block& blk = *blocks_[b];

        // position inside the block
        uint32_t lo = 0, hi = blk.n;
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (less_(blk.ids[mid], id)) lo = mid + 1;
            else                         hi = mid;
        }
        const size_t rank = prefix_[b] + lo;

        if (blk.n == kCap) {
            // Split the full block first, then insert into the half the id belongs to
            // (`lo` was computed against the full block, so subtracting half maps it).
            const uint32_t half = blk.n / 2;
            splitBlock(b);                     // b = lower half, b + 1 = upper half
            size_t target = b;
            size_t off    = lo;
            if (lo >= half) {
                target = b + 1;
                off    = lo - half;
            }
            Block& tb = *blocks_[target];
            std::memmove(tb.ids + off + 1, tb.ids + off, (tb.n - off) * sizeof(uint32_t));
            tb.ids[off] = id;
            ++tb.n;
            ++total_;
            resync(target);
            return prefix_[target] + off;
        }

        std::memmove(blk.ids + lo + 1, blk.ids + lo, (blk.n - lo) * sizeof(uint32_t));
        blk.ids[lo] = id;
        ++blk.n;
        ++total_;
        if (lo == 0) firstKeys_[b] = id;
        for (size_t i = b + 1; i < prefix_.size(); ++i) ++prefix_[i];
        return rank;
    }

    // Batch insert: sorting first makes each block move once instead of once per id.
    void insertBatch(std::vector<uint32_t>& ids) {
        if (ids.empty()) return;
        std::sort(ids.begin(), ids.end(), less_);
        for (uint32_t id : ids) insert(id);
    }

    // Removes one id (found via the comparator). Returns false when absent.
    bool erase(uint32_t id) {
        if (blocks_.empty()) return false;
        const size_t b = locateBlock(id);
        Block&       blk = *blocks_[b];
        uint32_t     lo = 0, hi = blk.n;
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (less_(blk.ids[mid], id)) lo = mid + 1;
            else                         hi = mid;
        }
        if (lo >= blk.n || less_(id, blk.ids[lo]) || less_(blk.ids[lo], id)) return false;

        std::memmove(blk.ids + lo, blk.ids + lo + 1, (blk.n - lo - 1) * sizeof(uint32_t));
        --blk.n;
        --total_;
        if (blk.n == 0) {
            // The block held its last id: drop it and rebuild the parallel arrays from
            // `b` on (every later prefix lost this one element).
            blocks_.erase(blocks_.begin() + (ptrdiff_t)b);
            firstKeys_.erase(firstKeys_.begin() + (ptrdiff_t)b);
            prefix_.erase(prefix_.begin() + (ptrdiff_t)b);
            resync(b);
            return true;
        }
        if (lo == 0) firstKeys_[b] = blk.ids[0];
        for (size_t i = b + 1; i < prefix_.size(); ++i) --prefix_[i];
        if (blk.n < kMergeBelow) tryMerge(b);
        return true;
    }

    // Memory actually held (ids + index arrays), for accounting/logging.
    size_t bytes() const {
        return blocks_.size() * sizeof(Block) + firstKeys_.size() * sizeof(uint32_t) +
               prefix_.size() * sizeof(size_t);
    }

    // Full invariant check; returns an empty string when everything holds.
    std::string verify() const {
        if (blocks_.size() != firstKeys_.size() || blocks_.size() != prefix_.size())
            return "parallel arrays out of sync";
        size_t expectPrefix = 0;
        for (size_t b = 0; b < blocks_.size(); ++b) {
            const Block& blk = *blocks_[b];
            if (blk.n == 0) return "empty block";
            if (blk.n > kCap) return "block over capacity";
            if (firstKeys_[b] != blk.ids[0]) return "firstKeys mismatch";
            if (prefix_[b] != expectPrefix) return "prefix mismatch";
            for (uint32_t i = 1; i < blk.n; ++i)
                if (less_(blk.ids[i], blk.ids[i - 1]) || (!less_(blk.ids[i - 1], blk.ids[i]) &&
                                                          (less_(blk.ids[i], blk.ids[i - 1]))))
                    return "block not ordered";
            if (b + 1 < blocks_.size()) {
                const uint32_t last = blk.ids[blk.n - 1];
                const uint32_t next = blocks_[b + 1]->ids[0];
                if (!less_(last, next)) return "blocks overlap / not ordered";
            }
            expectPrefix += blk.n;
        }
        if (expectPrefix != total_) return "total mismatch";
        return std::string();
    }

    // Snapshot of all ids in order (tests / iteration helpers).
    void toVector(std::vector<uint32_t>& out) const {
        out.clear();
        out.reserve(total_);
        forEach([&out](uint32_t id) { out.push_back(id); });
    }

    static constexpr uint32_t INVALID = 0xFFFFFFFFu;

private:
    struct Block {
        uint32_t ids[kCap];
        uint32_t n;
    };

    // Index of the last block whose first key is <= id (0 when id sorts before all).
    size_t locateBlock(uint32_t id) const {
        size_t lo = 0, hi = firstKeys_.size();
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (!less_(id, firstKeys_[mid])) lo = mid + 1;
            else                            hi = mid;
        }
        return lo == 0 ? 0 : lo - 1;
    }

    size_t blockOfRank(size_t rank) const {
        size_t lo = 0, hi = prefix_.size();
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (prefix_[mid] <= rank) lo = mid + 1;
            else                      hi = mid;
        }
        return lo == 0 ? 0 : lo - 1;
    }

    // Splits block b in half; returns b (the lower half stays at b).
    size_t splitBlock(size_t b) {
        Block& cur = *blocks_[b];
        auto   nxt = std::make_unique<Block>();
        const uint32_t half = cur.n / 2;
        nxt->n = cur.n - half;
        std::memcpy(nxt->ids, cur.ids + half, nxt->n * sizeof(uint32_t));
        cur.n = half;

        blocks_.insert(blocks_.begin() + (ptrdiff_t)b + 1, std::move(nxt));
        firstKeys_.insert(firstKeys_.begin() + (ptrdiff_t)b + 1, blocks_[b + 1]->ids[0]);
        prefix_.insert(prefix_.begin() + (ptrdiff_t)b + 1, prefix_[b] + cur.n);
        return b;
    }

    // Recomputes firstKeys_/prefix_ from block `from` on (bounded, cheap).
    void resync(size_t from) {
        for (size_t i = from; i < blocks_.size(); ++i) {
            firstKeys_[i] = blocks_[i]->ids[0];
            prefix_[i]    = (i == 0) ? 0 : prefix_[i - 1] + blocks_[i - 1]->n;
        }
    }

    // Merges a thin block with its neighbour when the result still fits.
    void tryMerge(size_t b) {
        if (b + 1 < blocks_.size() && blocks_[b]->n + blocks_[b + 1]->n <= kCap) {
            Block& a = *blocks_[b];
            Block& c = *blocks_[b + 1];
            std::memcpy(a.ids + a.n, c.ids, c.n * sizeof(uint32_t));
            a.n += c.n;
            // Drop the parallel entries FIRST, then resync: resync indexes blocks_ by
            // position, so it must run while all three arrays already have the new
            // length (doing it before the erase shifts every later entry by one).
            blocks_.erase(blocks_.begin() + (ptrdiff_t)b + 1);
            firstKeys_.erase(firstKeys_.begin() + (ptrdiff_t)b + 1);
            prefix_.erase(prefix_.begin() + (ptrdiff_t)b + 1);
            resync(b);
            return;
        }
        if (b > 0 && blocks_[b - 1]->n + blocks_[b]->n <= kCap) {
            Block& a = *blocks_[b - 1];
            Block& c = *blocks_[b];
            std::memcpy(a.ids + a.n, c.ids, c.n * sizeof(uint32_t));
            a.n += c.n;
            blocks_.erase(blocks_.begin() + (ptrdiff_t)b);
            firstKeys_.erase(firstKeys_.begin() + (ptrdiff_t)b);
            prefix_.erase(prefix_.begin() + (ptrdiff_t)b);
            resync(b - 1);
        }
    }

    std::vector<std::unique_ptr<Block>> blocks_;
    std::vector<uint32_t>               firstKeys_;
    std::vector<size_t>                 prefix_;
    size_t                              total_ = 0;
    Less                                less_;
};

} // namespace mmf
} // namespace pti
