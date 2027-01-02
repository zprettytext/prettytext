#pragma once
// ---------------------------------------------------------------------------
// LocalIndex.h - query the index inside the GUI process (Everything's model).
//
// The service stays the only writer: it scans the MFT, applies USN deltas and
// saves one EVCM1 generation per volume. The GUI maps it read-only and keeps only a
// name-ordered id index, so any row can be built on demand (parent chain + name
// arena, ~2 us) with no IPC per page and no shared result segments.
//
// The service-side mmf reader (Store + ClientIndex) is compiled into this module;
// the pimpl keeps `common.h` out of the other headers.
// ---------------------------------------------------------------------------
#include "FileSource.h"
#include "usn.h"

namespace editor_app {

// Directory holding one `prettytext_srv.<serial>.db` per volume (override with PRETTYTEXT_MMF_DB).
std::wstring DefaultIndexDir();

// ---------------------------------------------------------------------------
// Matcher for one (folded) query: built ONCE per query, then applied to every indexed row.
// The tables must never be rebuilt per record (3.9M of them).
//
// NAME query (no separator): the pattern is a case-insensitive SUBSTRING of the leaf name,
// or - when it contains `*` / `?` - a WHOLE-NAME glob (`a?b.xml`, `*.xml`, `*tmp*`).
//
// PATH query (contains `\`): split on the separator and every component has to match one
// ancestor, leaf last (`c:\users\*.xml`). Components follow the name rules above.
//
//   A component with a wildcard turns the whole term into a WHOLE-PATH glob (Everything
//   style): `*` then also spans separators, so `d:\*.txt` is every .txt below D: (not only
//   the root) and `d:\*\*.txt` every .txt at least one folder down. `?` stays one
//   non-separator byte.
//
//   leading `c:` or `\`  -> ANCHORED: the components start at the volume root, so
//                             `c:\src\x.txt` does not match `c:\work\src\x.txt`.
//   bare `users\x.txt`  -> matches at any depth (Everything style).
//   `c:\src` / `c:\src\`  -> the folder and everything below it (Everything style:
//                             the component run may end at the row or above it); the trailing
//                             separator only drops the folder row itself.
//
//   plain, key size 0  -> match everything (empty box / "*")
//   plain, key size 1  -> two memchr calls (the CRT one is SSE accelerated)
//   plain, key size 2  -> memchr on the first byte, then check the next byte
//   plain, key size 3+ -> Boyer-Moore-Horspool with early exit (1.1-2.0x over a byte loop)
//
// Wildcards are first reduced to one of four cheap shapes ("*lit", "lit*", "*lit*") and
// only genuinely mixed patterns ("a?b.xml") run the backtracking glob walk; those still
// get the literal-run filter first, so most names are rejected by one memchr/BMH pass.
//
// Matching is ASCII case-insensitive on raw UTF-8 bytes, which is safe for ASCII patterns
// (they cannot appear inside a multi-byte sequence).
// ---------------------------------------------------------------------------
class NameMatcher {
public:
    explicit NameMatcher(std::string foldedQuery) : full_(std::move(foldedQuery)) {
        // Components are matched leaf-first, so the walk over ancestors starts at parts_[1].
        std::vector<std::string> comps;
        size_t                   from = 0;
        for (size_t i = 0; i <= full_.size(); ++i) {
            if (i < full_.size() && full_[i] != '\\') continue;
            comps.push_back(full_.substr(from, i - from));
            from = i + 1;
        }
        const bool driveOnly = comps.size() == 1 && comps[0].size() == 2 &&
                               comps[0][1] == ':';
        path_ = comps.size() > 1 || driveOnly ||
                full_.find('\\') != std::string::npos;
        // "c:" / "\users" are anchored at the volume root; "users\x" is not.
        anchored_ = path_ && !full_.empty() &&
                    (full_[0] == '\\' ||
                     (full_.size() >= 2 && full_[1] == ':'));
        if (!path_) {
            parts_.emplace_back(full_);
            return;
        }
        // Drop empty components ("c:\\\\users" / "\\\\users\\\\"), keep a drive aside.
        std::vector<std::string> kept;
        for (auto& c : comps) {
            if (c.size() == 2 && c[1] == ':') {
                drive_ = c[0];
                continue;
            }
            if (!c.empty()) kept.push_back(std::move(c));
        }
        // A trailing separator means "anything below": the leaves themselves are not
        // constrained, the remaining components only have to appear on the ancestor chain.
        aboveLeaf_ = !kept.empty() && !full_.empty() && full_.back() == '\\';
        if (kept.empty()) aboveLeaf_ = true;    // "c:\" or "\"
        for (auto it = kept.rbegin(); it != kept.rend(); ++it)    // leaf first
            parts_.emplace_back(*it);

        // Everything-style whole-path glob: once the path query contains a wildcard, `*` also
        // spans separators, so `d:\*.txt` is every .txt below D: and `d:\*\*.txt` every .txt at
        // least one folder down (with one-component-per-level rules both return only the few
        // rows that sit exactly at that depth). Unanchored patterns are prefixed with `*`
        // (match at any depth) and a trailing separator gets an implicit `\*` (anything below),
        // exactly how the component rules read.
        if (hasWildcard(full_)) {
            std::string g;
            if (!anchored_) g.push_back('*');
            for (size_t i = 0; i < kept.size(); ++i) {
                if (i != 0) g.push_back('\\');
                g += kept[i];
            }
            if (aboveLeaf_ && !g.empty()) g += "\\*";
            // A longer pattern than the state machine can hold keeps the component rules.
            if (!g.empty() && g.size() <= kMaxGlobLen) {
                glob_     = std::move(g);
                pathGlob_ = true;
                buildGlobMasks();
            }
        }
    }

    // Leaf component (or the whole pattern for a name query).
    bool match(const char* nm, unsigned len) const {
        return parts_.empty() ? true : parts_[0].match(nm, len);
    }
    bool matchAt(size_t part, const char* nm, unsigned len) const {
        return part >= parts_.size() ? true : parts_[part].match(nm, len);
    }
    size_t parts() const { return parts_.size(); }

    // True when every remaining component is satisfied by the ancestors of the current node.
    // `nextName(out)` must yield the parent's name and move to it, false at the root.
    template <class NextName> bool matchAncestors(NextName&& nextName) const {
        std::string nm;
        for (size_t k = 1; k < parts_.size(); ++k) {
            nm.clear();
            if (!nextName(nm)) return false;
            if (!parts_[k].match(nm.data(), (unsigned)nm.size())) return false;
        }
        return true;
    }

    const std::string& pattern() const { return full_; }
    // Every row this query accepts has a leaf containing this literal run ("" = the leaf is
    // not constrained); used as the narrowing / cache key.
    const std::string& key() const {
        // A path query matches rows whose *ancestors* also count, so its name-key cannot
        // describe the result set: only exact-text reuse is allowed for it.
        return (path_ || aboveLeaf_ || parts_.empty()) ? kEmpty : parts_[0].key();
    }
    // A trailing separator leaves the leaf unconstrained ("users\" = anything below).
    bool aboveLeaf() const { return aboveLeaf_; }
    // True when matching a row needs the parent chain (path query).
    bool needsAncestors() const { return aboveLeaf_ || parts_.size() > 1; }
    // True when this term accepts every name ( "*", "**" ): keeping it only costs a test.
    bool universal() const {
        return !path_ && (parts_.empty() || (parts_.size() == 1 && parts_[0].all()));
    }
    bool               path() const { return path_; }
    // "c:" or a leading separator: components must start at the volume root.
    bool anchored() const { return anchored_; }
    // Component `k` counted from the root (0 = topmost), for the anchored walk.
    bool matchRootFirst(size_t k, const char* nm, unsigned len) const {
        return k >= parts_.size() ? true : parts_[parts_.size() - 1 - k].match(nm, len);
    }
    char               drive() const { return drive_; }        // 0 when the query has none
    bool               wild() const {
        for (const auto& p : parts_)
            if (p.wild()) return true;
        return false;
    }

    static bool hasWildcard(const std::string& pat) {
        return pat.find('*') != std::string::npos || pat.find('?') != std::string::npos;
    }

    // ---- whole-path glob (see pathGlob) ----------------------------------------------------
    // The caller walks the ancestor chain and feeds the path components through the state
    // machine: `globStart()`, then for a top-level component `globConsume(state, name)`, and
    // for every deeper one `globConsume(globConsumeSep(state), name)`. `globAccept(state)` is
    // the answer for the row. A state is one bit per pattern position (bit p = position p is
    // reachable); position glob_.size() is the accept bit.
    static constexpr size_t kMaxGlobLen = 63;    // 64-bit state, accept bit included
    using GlobState = uint64_t;

    bool               pathGlob() const { return pathGlob_; }
    const std::string& globPattern() const { return glob_; }
    GlobState          globStart() const { return globClose(1ull); }
    bool               globAccept(GlobState st) const {
        return ((st >> glob_.size()) & 1ull) != 0;
    }
    GlobState globConsume(GlobState st, const char* nm, unsigned len) const {
        for (unsigned i = 0; i < len; ++i) st = globStep(st, foldByte((unsigned char)nm[i]));
        return st;
    }
    GlobState globConsumeSep(GlobState st) const {
        return globStep(st, (unsigned char)'\\');
    }
    // Longest run of characters that is not broken by `*` or `?`: a necessary substring of
    // every match, so it can be used as the narrowing / cache key.
    static std::string literalRun(const std::string& pat) {
        size_t bestFrom = 0, bestLen = 0;
        for (size_t i = 0; i < pat.size();) {
            if ('*' == pat[i] || '?' == pat[i]) {
                ++i;
                continue;
            }
            const size_t from = i;
            while (i < pat.size() && '*' != pat[i] && '?' != pat[i]) ++i;
            if (i - from > bestLen) {
                bestLen  = i - from;
                bestFrom = from;
            }
        }
        return pat.substr(bestFrom, bestLen);
    }

    // One path component (or the whole pattern of a name query).
    class Part {
    public:
        explicit Part(std::string folded) : pat_(std::move(folded)) {
            wild_ = hasWildcard(pat_);
            key_  = literalRun(pat_);
            if (!wild_) {
                shape_ = Shape::Plain;
                sub_   = pat_;
            } else if (key_.empty()) {
                // No literal run at all: "**" accepts everything, "??" exactly two bytes.
                shape_ = (pat_.find('?') == std::string::npos) ? Shape::All : Shape::Glob;
                sub_.clear();
            } else if (pat_.size() == key_.size() + 1 && pat_[0] == '*') {
                shape_ = Shape::Suffix;                 // "*.xml"
                sub_   = key_;
            } else if (pat_.size() == key_.size() + 1 && pat_.back() == '*') {
                shape_ = Shape::Prefix;                 // "report*"
                sub_   = key_;
            } else if (pat_.size() == key_.size() + 2 && pat_[0] == '*' && pat_.back() == '*') {
                shape_ = Shape::Contains;               // "*tmp*"
                sub_   = key_;
            } else {
                shape_ = Shape::Glob;                   // "a?b*.xml"
                sub_   = key_;
            }
            const size_t ns = sub_.empty() ? 1 : sub_.size();
            skip_.fill(ns);
            for (size_t i = 0; i + 1 < sub_.size(); ++i)
                skip_[(unsigned char)sub_[i]] = sub_.size() - 1 - i;
        }

        bool match(const char* nm, unsigned len) const {
            switch (shape_) {
                case Shape::All:
                    return true;
                case Shape::Plain:
                case Shape::Contains:
                    return subMatch(nm, len);
                case Shape::Prefix:
                    return len >= key_.size() && equalFolded(nm, key_);
                case Shape::Suffix:
                    return len >= key_.size() && equalFolded(nm + len - key_.size(), key_);
                case Shape::Glob:
                    if (!subMatch(nm, len)) return false;     // literal run must be present
                    return globMatch(nm, len, pat_.data(), pat_.size());
            }
            return false;
        }

        const std::string& pat() const { return pat_; }
        const std::string& key() const { return key_; }
        bool               wild() const { return wild_; }
        bool               all() const { return Shape::All == shape_; }

    private:
        enum class Shape { All, Plain, Prefix, Suffix, Contains, Glob };

        static unsigned char foldAsc(unsigned char c) {
            return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
        }

        static bool equalFolded(const char* nm, const std::string& s) {
            for (size_t i = 0; i < s.size(); ++i)
                if (foldAsc((unsigned char)nm[i]) != (unsigned char)s[i]) return false;
            return true;
        }

        // Anchored glob: `*` matches any run of bytes, `?` exactly one.
        static bool globMatch(const char* nm, size_t len, const char* pat, size_t npat) {
            size_t si = 0, pi = 0;
            size_t star = (size_t)-1;                 // last '*' in the pattern
            size_t mark = 0;                          // where that '*' currently ends
            while (si < len) {
                if (pi < npat && (pat[pi] == '?' ||
                                  foldAsc((unsigned char)nm[si]) == (unsigned char)pat[pi])) {
                    ++si;
                    ++pi;
                } else if (pi < npat && pat[pi] == '*') {
                    star = pi++;
                    mark = si;
                } else if (star != (size_t)-1) {
                    pi = star + 1;                    // backtrack: let '*' swallow one more byte
                    si = ++mark;
                } else {
                    return false;
                }
            }
            while (pi < npat && pat[pi] == '*') ++pi;
            return pi == npat;
        }

        // Substring test of sub_ inside the name (memchr for 1-2 bytes, BMH above).
        bool subMatch(const char* nm, unsigned len) const {
            const size_t n = sub_.size();
            if (n == 0) return true;
            if (n > len) return false;
            if (n == 1) {
                const char lo = sub_[0];
                const char up = (lo >= 'a' && lo <= 'z') ? (char)(lo - 32) : lo;
                if (std::memchr(nm, lo, len)) return true;
                return up != lo && std::memchr(nm, up, len) != nullptr;
            }
            if (n == 2) {
                const unsigned char p0  = (unsigned char)sub_[0];
                const unsigned char p1  = (unsigned char)sub_[1];
                const unsigned char lo1 = p1;
                const unsigned char up1 = (p1 >= 'a' && p1 <= 'z') ? (unsigned char)(p1 - 32) : p1;
                const char          c0  = (char)p0;
                const char          c0u = (p0 >= 'a' && p0 <= 'z') ? (char)(p0 - 32) : c0;
                for (int variant = 0; variant < 2; ++variant) {
                    if (variant && c0u == c0) break;     // no upper-case form to look for
                    const char* p    = nm;
                    size_t      left = len - 1;          // a hit needs one more byte
                    while (left) {
                        const char* hit = (const char*)std::memchr(p, variant ? c0u : c0, left);
                        if (!hit) break;
                        const unsigned char nxt = (unsigned char)hit[1];
                        if (nxt == lo1 || nxt == up1) return true;
                        const size_t used = (size_t)(hit - p) + 1;
                        p += used;
                        left -= used;
                    }
                }
                return false;
            }

            const size_t last = n - 1;
            size_t       i    = 0;
            while (i <= len - n) {
                const unsigned char tc = foldAsc((unsigned char)nm[i + last]);
                if (tc == (unsigned char)sub_[last]) {
                    size_t k = 0;
                    while (k < n && foldAsc((unsigned char)nm[i + k]) == (unsigned char)sub_[k]) ++k;
                    if (k == n) return true;
                }
                i += skip_[tc];
            }
            return false;
        }

        std::string               pat_;      // folded component
        std::string               key_;      // longest literal run
        std::string               sub_;      // needle for the substring test (pat_ or key_)
        std::array<unsigned, 256> skip_{};
        Shape                     shape_ = Shape::Plain;
        bool                      wild_  = false;
    };

private:
    inline static const std::string kEmpty;

    static unsigned char foldByte(unsigned char c) {
        return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
    }

    // Skips the `*` runs a state can pass for free.
    GlobState globClose(GlobState st) const {
        for (;;) {
            const GlobState add = (st & starMask_) << 1;
            if ((st | add) == st) return st;
            st |= add;
        }
    }

    // One folded byte through the pattern: `*` keeps consuming, a literal / `?` advances.
    GlobState globStep(GlobState st, unsigned char c) const {
        return globClose((st & starMask_) | ((st & charMask_[c]) << 1));
    }

    void buildGlobMasks() {
        starMask_ = 0;
        for (size_t p = 0; p < glob_.size(); ++p)
            if (glob_[p] == '*') starMask_ |= (1ull << p);
        for (unsigned c = 0; c < 256; ++c) {
            uint64_t m = 0;
            for (size_t p = 0; p < glob_.size(); ++p) {
                const char pc = glob_[p];
                if (pc == '*') continue;                       // handled by starMask_
                // `?` is one byte but never a separator: it must not swallow a folder level.
                if (pc == '?') { if (c != (unsigned char)'\\') m |= (1ull << p); }
                else if ((unsigned char)pc == c) m |= (1ull << p);
            }
            charMask_[c] = m;
        }
    }

    std::string     glob_;        // relative to the volume root; empty when not a path glob
    std::array<uint64_t, 256> charMask_{};
    uint64_t        starMask_  = 0;
    bool            pathGlob_  = false;

    std::string            full_;    // folded query as typed (cache key, logging)
    std::vector<Part>      parts_;   // leaf first; empty pattern list = match everything
    char                   drive_    = 0;
    bool                   path_     = false;
    bool                   anchored_ = false;
    bool                   aboveLeaf_ = false;
};

// ---------------------------------------------------------------------------
// One query: space separated terms, all of them required (AND), each optionally negated
// with a leading `!`. Double quotes keep a phrase together, so `"my report" -x` style
// names still work:
//
//   report 2024        both words must match (the order does not matter)
//   *.log !debug       .log files whose name has no "debug"
//   "my report"        the space is part of the name
//   d:\src *.xml   a path term and a name term combined
//
// Each term uses the rules of NameMatcher (and becomes a path query on its own when it
// contains a separator). A term that constrains nothing (`*`, `**`) is dropped, so an
// empty box and `*` still mean "everything".
// ---------------------------------------------------------------------------
class QueryMatcher {
public:
    explicit QueryMatcher(std::string foldedText) : full_(std::move(foldedText)) {
        std::vector<std::string> raw;
        std::string              cur;
        bool                     quoted = false;
        for (const char c : full_) {
            if (c == '"') {
                quoted = !quoted;
                continue;
            }
            if (!quoted && (c == ' ' || c == '\t')) {
                if (!cur.empty()) raw.push_back(std::move(cur)), cur.clear();
                continue;
            }
            cur.push_back(c);
        }
        if (!cur.empty()) raw.push_back(std::move(cur));

        for (auto& text : raw) {
            bool        negated = false;
            std::string term    = text;
            while (!term.empty() && term[0] == '!') {
                negated = !negated;
                term.erase(term.begin());
            }
            if (term.empty()) continue;
            NameMatcher m(term);
            if (!negated) {
                if (m.drive()) {
                    if (drive_ && drive_ != m.drive()) conflict_ = true;
                    else drive_ = m.drive();
                }
                if (!m.key().empty()) keys_.push_back(m.key());
            }
            // A term that accepts everything ("*", "**") or only pins the volume has no test.
            if (m.parts() == 0 || m.universal()) continue;
            terms_.push_back(std::move(m));
            negated_.push_back(negated ? 1 : 0);
        }
    }

    const std::string& pattern() const { return full_; }      // cache key, as typed
    bool               any() const { return terms_.empty(); } // "" / "*" / "d:"
    size_t             size() const { return terms_.size(); }
    const NameMatcher& term(size_t i) const { return terms_[i]; }
    bool               negated(size_t i) const { return negated_[i] != 0; }
    // Required literals of the positive name terms: a cached plain-name set containing one
    // of them is a superset of our results, so it can answer this query by narrowing.
    const std::vector<std::string>& keys() const { return keys_; }
    // Volume implied by the positive path terms (0 = none).
    char drive() const { return drive_; }
    bool driveConflict() const { return conflict_; }          // two drives required: no row

private:
    std::string              full_;
    std::vector<NameMatcher> terms_;
    std::vector<char>        negated_;
    std::vector<std::string> keys_;
    char                     drive_    = 0;
    bool                     conflict_ = false;
};

// Query() sets this in `err` (and returns false) when CancelQuery() stopped it: the
// caller is expected to run the newer request instead of reporting a failure.
extern const char kQueryAborted[];

class LocalIndexProvider : public ProviderError {
public:
    LocalIndexProvider();
    ~LocalIndexProvider();
    LocalIndexProvider(const LocalIndexProvider&) = delete;
    LocalIndexProvider& operator=(const LocalIndexProvider&) = delete;

    // Loads every generation found in `indexDir` (one per volume) and builds the sorted
    // index for each. Blocking (a few hundred ms for several million records): call
    // from a worker.
    bool Open(const std::wstring& indexDir, std::string& err);
    // Stops a running Query() (a newer keystroke arrived). The scan checks this every few
    // thousand records, so it returns within ~1 ms; Query() then reports kQueryAborted.
    void CancelQuery();

    // Loads a fresh copy and swaps it in; queries keep using the old index until
    // the swap, so a reload never blocks a scroll.
    bool Reload(const std::wstring& indexDir, std::string& err);
    bool Ready() const;

    // Releases the mapping and every set derived from it (MSG_MAINTENANCE): the service can
    // only replace a generation file once nobody maps it, and every RecId handed out before is
    // stale afterwards. An in-flight query is cancelled and publishes nothing.
    void Unload();

    // Volume positions of the loaded databases (for the change-stream subscribe).
    // `index` is the volume serial, the key MSG_USN_BATCH also carries; `lastUsn` is the
    // updateVersion this client has actually applied (NOT the one in the live mapping -
    // the service keeps publishing into that header, so reading it would claim to be
    // up to date after a replay the client never saw).
    struct VolumePosition {
        uint32_t index = 0;
        uint64_t journalId = 0;
        int64_t  lastUsn = 0;
    };
    bool VolumePositions(std::vector<VolumePosition>& out) const;
    // Apply one IPC delta to the in-memory ordered index (ids the service just
    // created, ids it superseded). `volume` is the volume serial the batch belongs to,
    // `updateVersion` the service version it brings us to. The cached result set drops the
    // rows that just died; new rows appear on the next query.
    bool ApplyDelta(uint32_t volume, uint64_t updateVersion, const std::vector<uint32_t>& added,
                    const std::vector<uint32_t>& dead);
    // Size of the cached result set. Returns false when no result set exists yet (index
    // being reloaded), which callers must not confuse with "the query found nothing".
    bool ResultCount(size_t& out) const;
    // True when the cached set is in name order, i.e. deltas extend it in place and a USN
    // batch needs no requery (only a repaint).
    bool ResultsCanGrow() const;
    // Generation currently mapped (0 when nothing is loaded).
    uint64_t Generation() const;
    // Runs the query in-process and caches its result set (the ids). Blocking:
    // call from a worker. Safe to re-run while rows of the previous set are being
    // read - the new id array is swapped in as a whole.
    // `onRowsChanged` (optional) is called from the worker thread whenever the displayed set
    // changed but is not final yet: the first page of a scan, or the top rows of a sort. The
    // caller repaints and reads the count back from ResultCount().
    bool Query(const std::wstring& text, const std::wstring& folder, uint32_t sort,
               uint32_t& total, std::string& err,
               std::function<void()> onRowsChanged = {});

    // True when the rows are ordered by size/date/folder (not by name): a re-order costs a
    // full pass, so the automatic refresh must not run on every batch.
    bool ResultsSortedByField() const;

    // True when a result set is available for SortCurrent().
    bool HasResults() const;

    // How many volume generations are mapped (the service publishes one file per volume).
    size_t VolumeCount() const;

    // Forgets the result sets that may still hold rows which died since they were built (the
    // cache's grace window serves sets a few seconds old, and RowAt() refuses a dead row, which
    // the list can only paint as a gap). The next query rebuilds from the index.
    void DropStaleResults();

    // Orders the result set the last query produced, without scanning anything: the rows are
    // reused and re-ordered by size (1/2) or modification time (3/4), direction included.
    // `sort == 0` restores the name order. The top rows are published early through
    // `onRowsChanged`, the rest of the order follows.
    bool SortCurrent(uint32_t sort, uint32_t& total, std::string& err,
                     std::function<void()> onRowsChanged = {});
    // Builds one row of the cached result set (parent chain + name arena, ~2 us).
    // UI thread only: it reads the published set while a query runs on a worker, and it keeps
    // the per-row snapshot table (see Impl::rowSnapshot) without a lock.
    bool RowAt(size_t index, FileEntry& out) const;


private:

    struct Impl;
    // The database copy is shared so a row build keeps it alive across a reload.
    std::shared_ptr<Impl> _impl;                    // guarded by _mtx
    std::shared_ptr<const std::vector<uint32_t>> _ids;   // current result set
    // The opposite direction of any sorted column is the same array read backwards, so a
    // header toggle is a flag, not a copy. The folder column builds its array as
    // [asc head][middle][desc head ascending], which makes a backward read start at the
    // largest path.
    bool _reverse = false;
    // Name-ordered ids of the same set: equal to _ids unless a size/date order is shown. Kept
    // so the name column (and narrowing while sorted) never needs a rescan.
    std::shared_ptr<const std::vector<uint32_t>> _nameIds;
    bool _sortedFully = false;      // _ids is completely ordered (enables the reverse shortcut)
    uint64_t _idsBorn = 0;          // GetTickCount64 when _nameIds was produced (grace window)

    // Query parameters of the cached result set, so a delta can extend it in place instead
    // of forcing a full rescan (see ApplyDelta).
    std::string           _needle;            // folded search text ("" = everything)
    bool                  _any   = true;      // matches every record
    bool                  _canGrow = false;   // ids are in name order: new ones can be merged
    // Matcher of the cached result set (built once per query; ApplyDelta reuses it so the
    // incremental filter picks the same rows the scan would).
    std::shared_ptr<const QueryMatcher> _matcher;
    // A delta could not be merged into _ids (too large to copy per batch): the next query
    // has to rebuild it instead of patching.
    bool                  _dirty = false;
    // Shape of the cached result set: only a set produced under the same sort order and the
    // same volume set may be narrowed (see Query).
    uint32_t              _resultSort  = 0;
    size_t                _resultVols  = 0;

    // _changeSeq at which _ids was last patched to completeness (0 = unusable).
    uint64_t              _idsSeq = 0;

    // ---- result cache -----------------------------------------------------
    // The last few hit lists, so going back to an earlier query (backspace, undo, re-running
    // the same search) is a lookup instead of a full scan. Only name-ordered sets are kept
    // (size/date orders are partially sorted and are always recomputed).
    struct CacheEntry {
        std::string  pattern;                // folded needle, "" = match everything
        bool         any   = false;
        uint32_t     sort  = 0;
        size_t       vols  = 0;
        uint64_t     seq   = 0;              // _changeSeq up to which the set is complete
        uint64_t     tick  = 0;              // last use: TTL + LRU
        uint64_t     born  = 0;              // production time: start of the grace window
        bool         anyVol = true;          // built without a drive restriction
        std::shared_ptr<const std::vector<uint32_t>> ids;
    };
    static constexpr size_t   kCacheMaxEntries = 10;
    static constexpr size_t   kCacheMaxBytes   = 64u << 20;      // hard memory cap
    static constexpr size_t   kCacheMinIds  = 64;                // cache even small sets
    static constexpr uint64_t kCacheTtlMs   = 30000;             // unused entries expire
    // Grace window: a wide set (>= kGraceMinIds) is served as-is for this long even when
    // USN batches arrived, instead of being re-validated. Only the large sets need it - they
    // are the ones a re-validation costs 40-220 ms on, and a row that went stale in a list of
    // 100k+ is invisible. Small sets stay exact: re-running them costs 0.2-3 ms.
    static constexpr uint64_t kStaleGraceMs = 5000;
    static constexpr size_t   kGraceMinIds  = 1u << 17;         // 131072

    // A cached set is reused as an exact answer while nothing changed since it was produced,
    // or within the grace window above; otherwise it is just a narrowing source and is
    // re-validated. Cached sets are never patched with the batches that arrive in between.
    std::vector<CacheEntry> _cache;      // guarded by _mtx
    // Bumped for every applied batch (adds included). _deltaSeq above only tracks structural
    // prunes, which are what invalidate an in-flight scan.
    std::atomic<uint64_t> _changeSeq{ 0 };
    // Bumped by CancelQuery(): a Query() whose captured value differs stops early.
    std::atomic<uint64_t> _queryGen{ 0 };

    void cacheStore(const CacheEntry& e);           // caller holds _mtx

    // Sorts `src` by size/mtime with several workers and publishes the top rows early.
    // Returns the fully ordered array (nullptr when the query was cancelled).
    std::shared_ptr<const std::vector<uint32_t>> sortSet(
        const std::shared_ptr<Impl>& im,
        const std::shared_ptr<const std::vector<uint32_t>>& nameOrder, uint32_t sort,
        const std::atomic<bool>& aborted, const std::function<void()>& onRowsChanged,
        uint64_t seq);
    // Bumped by every ApplyDelta(): a query that scanned the index before a delta landed
    // must not publish its (now stale) hit list, or a deleted/renamed row comes back.
    std::atomic<uint64_t> _deltaSeq{ 0 };
    mutable std::mutex    _mtx;
};

} // namespace editor_app
