// ---------------------------------------------------------------------------
// mmf_bench.cpp - substring-matcher benchmark over a real EVCM1 generation.
//
// Compares the production matcher (a folded byte loop, see LocalIndex.cpp) against two
// SIMD-assisted alternatives, using the same access pattern the GUI uses: walk the ordered
// index, read the record from the mapping, then its name. It also measures the
// iteration-only cost, which is the memory-access floor that no matcher can beat.
//
//   prettytext_srv --test-db <prettytext_srv.<serial>.db>     (needs PrettyTextSrvEnableTests=true)
//
// Everything is read-only and unprivileged: it maps the given file.
// ---------------------------------------------------------------------------
#include "tests.h"

#ifdef PRETTYTEXT_SRV_ENABLE_TESTS

#include <immintrin.h>
#include <intrin.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <unordered_map>
#include <cstdio>
#include <cstring>
#include <thread>
#include <string>
#include <vector>

#include "common.h"
#include "mmf/mmf_client_index.h"

namespace pti {
namespace tests {

namespace {

using u8 = unsigned char;

inline u8 foldAsc(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }

double nowMs() {
    static LONGLONG freq = 0;
    LARGE_INTEGER    c{};
    if (!freq) {
        LARGE_INTEGER f{};
        ::QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    ::QueryPerformanceCounter(&c);
    return 1000.0 * (double)c.QuadPart / (double)freq;
}

// 1) Production matcher: byte-for-byte the code in LocalIndex.cpp (containsFolded).
bool matchNaive(const char* nm, unsigned len, const std::string& needle) {
    const size_t n = needle.size();
    if (n == 0) return true;
    if (n > len) return false;
    for (unsigned i = 0; i + n <= len; ++i) {
        size_t k = 0;
        while (k < n && foldAsc((u8)nm[i + k]) == (u8)needle[k]) ++k;
        if (k == n) return true;
    }
    return false;
}

// 2) Boyer-Moore-Horspool with early exit. bmh_simd::BoyerMooreHorspoolSearcher (EditorApp)
//    implements the same skip loop but only exposes search_all(), which allocates a vector
//    per call - unusable per record, so the loop is reproduced here.
class Bmh {
public:
    explicit Bmh(const std::string& pat) : pat_(pat) {
        skip_.assign(256, pat.empty() ? 1 : pat.size());
        for (size_t i = 0; i + 1 < pat.size(); ++i)
            skip_[(u8)pat_[i]] = pat.size() - 1 - i;
    }

    bool contains(const char* t, size_t len) const {
        const size_t n = pat_.size();
        if (n == 0) return true;
        if (len < n) return false;
        const size_t last = n - 1;
        size_t       i    = 0;
        while (i <= len - n) {
            const u8 tc = foldAsc((u8)t[i + last]);
            if (tc == (u8)pat_[last]) {
                size_t k = 0;
                while (k < n && foldAsc((u8)t[i + k]) == (u8)pat_[k]) ++k;
                if (k == n) return true;
            }
            i += skip_[tc];
        }
        return false;
    }

private:
    std::string         pat_;    // folded
    std::vector<size_t> skip_;
};

// 3) memchr for 1-char needles (the CRT implementation is SSE-accelerated), naive otherwise.
bool matchMemchr(const char* nm, unsigned len, const std::string& pat) {
    if (pat.size() != 1) return matchNaive(nm, len, pat);
    const char lo = pat[0];
    const char up = (lo >= 'a' && lo <= 'z') ? (char)(lo - 32) : lo;
    if (std::memchr(nm, lo, len)) return true;
    if (up != lo && std::memchr(nm, up, len)) return true;
    return false;
}

// 4) AVX2 first-byte prefilter: fold 32 name bytes at once, compare against the needle's
//    first character in both cases, then verify each candidate scalar-wise.
bool matchAvx2(const char* nm, unsigned len, const std::string& pat) {
    const size_t n = pat.size();
    if (n == 0) return true;
    if (n > len) return false;

    const u8 c0  = (u8)pat[0];
    const u8 c0u = (c0 >= 'a' && c0 <= 'z') ? (u8)(c0 - 32) : c0;
    const __m256i vlo = _mm256_set1_epi8((char)c0);
    const __m256i vup = _mm256_set1_epi8((char)c0u);

    unsigned i = 0;
    for (; i + 32 <= len; i += 32) {
        const __m256i v = _mm256_loadu_si256((const __m256i*)(nm + i));
        const __m256i m = _mm256_or_si256(_mm256_cmpeq_epi8(v, vlo), _mm256_cmpeq_epi8(v, vup));
        unsigned      mask = (unsigned)_mm256_movemask_epi8(m);
        while (mask) {
            unsigned long bit = 0;
            _BitScanForward(&bit, mask);
            const unsigned pos = i + (unsigned)bit;
            mask &= mask - 1;
            if (pos + n > len) continue;
            size_t k = 0;
            while (k < n && foldAsc((u8)nm[pos + k]) == (u8)pat[k]) ++k;
            if (k == n) return true;
        }
    }
    for (; i < len; ++i) {
        if (i + n > len) break;
        if (foldAsc((u8)nm[i]) != c0 && foldAsc((u8)nm[i]) != c0u) continue;
        size_t k = 0;
        while (k < n && foldAsc((u8)nm[i + k]) == (u8)pat[k]) ++k;
        if (k == n) return true;
    }
    return false;
}

} // namespace

int runMatchBench(const std::wstring& dbPath) {
    mmf::ClientIndex ci;
    std::string      err;
    if (!ci.open(dbPath, err)) {
        logErr("bench: cannot open %ls: %s\n", dbPath.c_str(), err.c_str());
        return 1;
    }
    const mmf::Store& st = ci.store();
    if (!st.header()) {
        logErr("bench: %ls is not mapped\n", dbPath.c_str());
        return 1;
    }
    logMsg("\n-- matcher benchmark --\n");
    logMsg("file    : %ls\n", dbPath.c_str());
    logMsg("records : %zu (index order, mapping reads only)\n", ci.size());

    // Memory floor: touch every record and the first name byte, no matching at all.
    {
        u64 sink = 0;
        u64 live = 0;
        const double t0 = nowMs();
        ci.forEach([&](RecId id) {
            const mmf::Record* r = st.record(id);
            if (!r) return;
            sink += st.name(*r)[0];
            ++live;
        });
        const double ms = nowMs() - t0;
        logMsg("iterate : %.0f ms for %llu record(s) (%.0f ns/record, no matching)  [sink=%llu]\n",
               ms, (unsigned long long)live, ms * 1e6 / (double)(live ? live : 1),
               (unsigned long long)(sink & 1));
    }

    const char* pats[] = {
        "a", "aa", "aaa", "kernel", "kernel32.dll", "no-such-long-needle-0123456789abcdef",
    };

    std::vector<u8> marks(st.header()->count ? (size_t)st.header()->count : 1, 0);
    constexpr int   kReps = 2;

    for (const char* raw : pats) {
        std::string pat;
        for (const char* p = raw; *p; ++p) pat.push_back((char)foldAsc((u8)*p));

        logMsg("\nneedle '%s' (%zu chars)\n", raw, pat.size());

        // Reference run (production matcher): records the hit set.
        std::fill(marks.begin(), marks.end(), (u8)0);
        u64          hits      = 0;
        double       bestNaive = 1e18;
        double       firstNaive = 0;
        for (int rep = 0; rep < kReps; ++rep) {
            const double t0 = nowMs();
            u64          h  = 0;
            ci.forEach([&](RecId id) {
                const mmf::Record* r = st.record(id);
                if (!r) return;
                if (matchNaive(st.name(*r), r->nameLen, pat)) {
                    ++h;
                    marks[id] = 1;
                }
            });
            const double ms = nowMs() - t0;
            if (rep == 0) firstNaive = ms;
            bestNaive = std::min(bestNaive, ms);
            hits      = h;
        }

        // BMH.
        double bestBmh = 1e18;
        double firstBmh = 0;
        {
            const Bmh bmh(pat);
            for (int rep = 0; rep < kReps; ++rep) {
                const double t0 = nowMs();
                u64          h  = 0;
                ci.forEach([&](RecId id) {
                    const mmf::Record* r = st.record(id);
                    if (!r) return;
                    if (bmh.contains(st.name(*r), r->nameLen)) ++h;
                });
                const double ms = nowMs() - t0;
                if (rep == 0) firstBmh = ms;
                bestBmh = std::min(bestBmh, ms);
                if (h != hits) logErr("bench: bmh hit count %llu != %llu\n", (unsigned long long)h,
                                      (unsigned long long)hits);
            }
        }

        // AVX2.
        double bestAvx = 1e18;
        double firstAvx = 0;
        {
            for (int rep = 0; rep < kReps; ++rep) {
                const double t0 = nowMs();
                u64          h  = 0;
                ci.forEach([&](RecId id) {
                    const mmf::Record* r = st.record(id);
                    if (!r) return;
                    if (matchAvx2(st.name(*r), r->nameLen, pat)) ++h;
                });
                const double ms = nowMs() - t0;
                if (rep == 0) firstAvx = ms;
                bestAvx = std::min(bestAvx, ms);
                if (h != hits) logErr("bench: avx2 hit count %llu != %llu\n",
                                      (unsigned long long)h, (unsigned long long)hits);
            }
        }

        double bestMem = 1e18;
        double firstMem = 0;
        for (int rep = 0; rep < kReps; ++rep) {
            const double t0 = nowMs();
            u64          h  = 0;
            ci.forEach([&](RecId id) {
                const mmf::Record* r = st.record(id);
                if (!r) return;
                if (matchMemchr(st.name(*r), r->nameLen, pat)) ++h;
            });
            const double ms = nowMs() - t0;
            if (rep == 0) firstMem = ms;
            bestMem = std::min(bestMem, ms);
            if (h != hits)
                logErr("bench: memchr hit count %llu != %llu\n", (unsigned long long)h,
                       (unsigned long long)hits);
        }

        const double n = (double)(ci.size() ? ci.size() : 1);
        logMsg("  hits    : %llu\n", (unsigned long long)hits);
        logMsg("  naive   : %7.1f ms warm (first %7.1f)  (%.0f ns/record)\n", bestNaive,
               firstNaive, bestNaive * 1e6 / n);
        logMsg("  bmh     : %7.1f ms warm (first %7.1f)  (%.0f ns/record)  %.2fx\n", bestBmh,
               firstBmh, bestBmh * 1e6 / n, bestNaive / bestBmh);
        logMsg("  memchr  : %7.1f ms warm (first %7.1f)  (%.0f ns/record)  %.2fx\n", bestMem,
               firstMem, bestMem * 1e6 / n, bestNaive / bestMem);
        logMsg("  avx2    : %7.1f ms warm (first %7.1f)  (%.0f ns/record)  %.2fx\n", bestAvx,
               firstAvx, bestAvx * 1e6 / n, bestNaive / bestAvx);
    }
    ci.close();
    logMsg("\nbench done\n");
    return 0;
}

// ---------------------------------------------------------------------------
// Sorting pipeline benchmark.
//
// A column click orders the *current* result set. Two ways to do that over ~n ids:
//   A) comparator sort: every comparison dereferences the mapping (2 random record reads)
//   B) decorate sort  : extract (key, id) once per row, then sort/most-K on plain memory
// B splits into per-row key extraction (parallel, memory bound) and the sort (parallel by
// chunks + merge), and the top-K can be published long before the full order is ready.
// ---------------------------------------------------------------------------
namespace {

struct SortKey {
    u64 key = 0;
    u32 id  = 0;
};

inline bool keyLess(const SortKey& a, const SortKey& b) {
    return a.key != b.key ? a.key < b.key : a.id < b.id;
}

// Extracts (key, id) for ids[begin, end) into out[begin, end). One mapping read per row.
void extractRange(const mmf::Store& st, const std::vector<u32>& ids, size_t begin, size_t end,
                  bool bySize, std::vector<SortKey>& out) {
    for (size_t i = begin; i < end; ++i) {
        const mmf::Record* r = st.record((mmf::RecId)ids[i]);
        SortKey            k;
        k.id  = ids[i];
        k.key = (r && !mmf::tombstoned(*r)) ? (bySize ? mmf::recSize(*r) : mmf::recMtime(*r)) : 0;
        out[i] = k;
    }
}

// Chunked parallel sort: sort `parts` slices, then merge them pairwise.
void parallelSort(std::vector<SortKey>& v, int threads) {
    if (threads <= 1 || v.size() < (1u << 16)) {
        std::sort(v.begin(), v.end(), keyLess);
        return;
    }
    const size_t chunk = (v.size() + (size_t)threads - 1) / (size_t)threads;
    std::vector<std::thread> th;
    for (int t = 0; t < threads; ++t) {
        const size_t b = chunk * (size_t)t;
        const size_t e = (std::min)(v.size(), b + chunk);
        if (b >= e) break;
        th.emplace_back([&v, b, e] { std::sort(v.begin() + (ptrdiff_t)b, v.begin() + (ptrdiff_t)e, keyLess); });
    }
    for (auto& t : th) t.join();
    // Merge the sorted runs (few, big).
    std::vector<SortKey> tmp;
    size_t runs = th.empty() ? 0 : (v.size() + chunk - 1) / chunk;
    if (runs < 2) return;
    tmp.resize(v.size());
    for (size_t step = 1; step < runs; step *= 2) {
        for (size_t r = 0; r < runs; r += 2 * step) {
            const size_t mid = (std::min)(v.size(), chunk * (r + step));
            const size_t end = (std::min)(v.size(), chunk * (r + 2 * step));
            if (mid >= end) continue;
            std::merge(v.begin() + (ptrdiff_t)(chunk * r), v.begin() + (ptrdiff_t)mid,
                       v.begin() + (ptrdiff_t)mid, v.begin() + (ptrdiff_t)end,
                       tmp.begin() + (ptrdiff_t)(chunk * r), keyLess);
            std::copy(tmp.begin() + (ptrdiff_t)(chunk * r), tmp.begin() + (ptrdiff_t)end,
                      v.begin() + (ptrdiff_t)(chunk * r));
        }
    }
}

} // namespace

int runSortBench(const std::wstring& dbPath) {
    mmf::ClientIndex ci;
    std::string      err;
    if (!ci.open(dbPath, err)) {
        logErr("sort bench: cannot open %ls: %s\n", dbPath.c_str(), err.c_str());
        return 1;
    }
    const mmf::Store& st = ci.store();
    if (!st.header()) {
        logErr("sort bench: %ls is not mapped\n", dbPath.c_str());
        return 1;
    }

    // The hit set exactly as a query hands it over: name ordered, mixed volumes.
    std::vector<u32> ids;
    ids.reserve(ci.size());
    ci.forEach([&](RecId id) { ids.push_back((u32)id); });
    const size_t n = ids.size();
    logMsg("\n-- sorting benchmark --\n");
    logMsg("file    : %ls\n", dbPath.c_str());
    logMsg("rows    : %zu (name order, as a query produces them)\n", n);

    const int kThreads = 4;
    const size_t kTopK = 2000;

    for (int pass = 0; pass < 2; ++pass) {
        const bool bySize = (0 == pass);
        logMsg("\nkey     : %s\n", bySize ? "size" : "mtime");

        // A) current implementation: partial_sort with a comparator that reads the mapping.
        {
            std::vector<u32> work = ids;
            auto             less = [&](u32 a, u32 b) {
                const mmf::Record* ra = st.record((mmf::RecId)a);
                const mmf::Record* rb = st.record((mmf::RecId)b);
                if (!ra || !rb) return ra != nullptr;
                const u64 ka = bySize ? mmf::recSize(*ra) : mmf::recMtime(*ra);
                const u64 kb = bySize ? mmf::recSize(*rb) : mmf::recMtime(*rb);
                return ka != kb ? ka < kb : a < b;
            };
            const double t0 = nowMs();
            std::partial_sort(work.begin(), work.begin() + (ptrdiff_t)(std::min(kTopK, n)),
                              work.end(), less);
            logMsg("  A  partial_sort(comparator reads)  top-%zu : %7.1f ms\n", kTopK,
                   nowMs() - t0);
        }

        std::vector<SortKey> keys(n);

        // B) decorate: extract keys, single thread (name order = random mapping reads).
        {
            const double t0 = nowMs();
            extractRange(st, ids, 0, n, bySize, keys);
            logMsg("  B1 extract keys, 1 thread          : %7.1f ms  (%.0f ns/row)\n", nowMs() - t0,
                   (nowMs() - t0) * 1e6 / (double)n);
        }

        // C) decorate: extract keys, kThreads.
        {
            const double t0     = nowMs();
            const size_t chunk  = (n + (size_t)kThreads - 1) / (size_t)kThreads;
            std::vector<std::thread> th;
            for (int t = 1; t < kThreads; ++t) {
                const size_t b = chunk * (size_t)t;
                const size_t e = (std::min)(n, b + chunk);
                if (b >= e) break;
                th.emplace_back([&, b, e] { extractRange(st, ids, b, e, bySize, keys); });
            }
            extractRange(st, ids, 0, (std::min)(n, chunk), bySize, keys);
            for (auto& t : th) t.join();
            logMsg("  B2 extract keys, %d threads         : %7.1f ms\n", kThreads, nowMs() - t0);
        }

        // D) ids sorted ascending first -> the record reads become sequential.
        {
            std::vector<u32>     work = ids;
            std::vector<SortKey> seq(n);
            const double         t0 = nowMs();
            std::sort(work.begin(), work.end());
            const double         t1 = nowMs();
            extractRange(st, work, 0, n, bySize, seq);
            logMsg("  D  sort ids by id (%5.1f) + extract seq : %7.1f ms  (extract %.1f)\n",
                   t1 - t0, nowMs() - t0, nowMs() - t1);
        }

        // E) top-K on the decorated array (pure memory, no mapping access).
        {
            std::vector<SortKey> work = keys;
            const double         t0   = nowMs();
            std::nth_element(work.begin(), work.begin() + (ptrdiff_t)(std::min(kTopK, n)),
                             work.end(), keyLess);
            std::sort(work.begin(), work.begin() + (ptrdiff_t)(std::min(kTopK, n)), keyLess);
            logMsg("  E  top-%zu selection (decorated)     : %7.1f ms\n", kTopK, nowMs() - t0);
        }

        // F) full sort of the decorated array: 1 thread vs kThreads.
        {
            std::vector<SortKey> work = keys;
            const double         t0   = nowMs();
            std::sort(work.begin(), work.end(), keyLess);
            logMsg("  F1 full sort decorated, 1 thread   : %7.1f ms\n", nowMs() - t0);
        }
        {
            std::vector<SortKey> work = keys;
            const double         t0   = nowMs();
            parallelSort(work, kThreads);
            const double ms = nowMs() - t0;
            logMsg("  F2 full sort decorated, %d threads  : %7.1f ms\n", kThreads, ms);
            if (!std::is_sorted(work.begin(), work.end(), keyLess)) {
                logErr("  F2 produced an unsorted array!\n");
                ci.close();
                return 1;
            }
        }

        // Published plan: extract (threads) + top-K, then the rest of the order.
        logMsg("  => click to first correct screen : ~extract(%d) + top-K\n", kThreads);
    }

    // ---- folder (path) order: depth-first walk of the folder tree, every level sorted by
    // name. No path string is built; the walk order is the path order.
    {
        logMsg("\nkey     : folder (path)\n");
        constexpr u32 kNone    = 0xFFFFFFFFu;
        constexpr u32 kUnknown = 0xFFFFFFFEu;
        constexpr u64 kEmpty   = ~0ull;

        struct Node {
            u64         key     = 0;         // parent RecId
            const char* name    = nullptr;
            u32         parent  = kUnknown;
            u16         nameLen = 0;
        };
        std::vector<Node> nodes;
        std::vector<u32>  childStart, childList;
        size_t            cap = 1u << 10;
        std::vector<u64>  hKey(cap, kEmpty);
        std::vector<u32>  hVal(cap, 0);
        auto              rehash = [&](size_t newCap) {
            std::vector<u64> ok(newCap, kEmpty);
            std::vector<u32> ov(newCap, 0);
            ok.swap(hKey);
            ov.swap(hVal);
            cap = newCap;
            for (size_t i = 0; i < ok.size(); ++i) {
                if (ok[i] == kEmpty) continue;
                size_t k = (size_t)((ok[i] * 0x9E3779B97F4A7C15ull) >> 40) & (cap - 1);
                while (hKey[k] != kEmpty) k = (k + 1) & (cap - 1);
                hKey[k] = ok[i];
                hVal[k] = ov[i];
            }
        };
        auto indexOf = [&](u64 key, bool create) -> u32 {
            if ((nodes.size() + 1) * 10 >= cap * 7) rehash(cap * 2);
            size_t k = (size_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & (cap - 1);
            for (;;) {
                if (hKey[k] == key) return hVal[k];
                if (hKey[k] == kEmpty) {
                    if (!create) return kNone;
                    const u32 idx = (u32)nodes.size();
                    Node      nn;
                    nn.key = key;
                    nodes.push_back(nn);
                    hKey[k] = key;
                    hVal[k] = idx;
                    return idx;
                }
                k = (k + 1) & (cap - 1);
            }
        };
        auto ensureChain = [&](u64 key) {
            u32 idx = indexOf(key, true);
            for (size_t guard = 0; guard < 512; ++guard) {
                if (nodes[idx].parent != kUnknown) return;
                const RecId        id = (RecId)(u32)nodes[idx].key;
                const mmf::Record* r  = st.record(id);
                if (!r || mmf::tombstoned(*r)) {
                    nodes[idx].parent = kNone;
                    return;
                }
                nodes[idx].name    = st.name(*r);
                nodes[idx].nameLen = r->nameLen;
                const RecId parent = st.resolveLive(r->parent);
                if (parent == mmf::INVALID_REC || parent == id) {
                    nodes[idx].parent = kNone;
                    return;
                }
                const u32 pid     = indexOf((u64)parent, true);
                nodes[idx].parent = pid;
                idx               = pid;
            }
        };

        std::vector<u32> rowFolder(n);
        double           t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0;
        {
            const double     t0 = nowMs();
            std::vector<u64> parents(n);
            for (size_t i = 0; i < n; ++i) {
                const mmf::Record* r   = st.record((mmf::RecId)ids[i]);
                u64                key = kEmpty;
                if (r && !mmf::tombstoned(*r)) {
                    const RecId p = st.resolveLive(r->parent);   // live parent, like the provider
                    if (p != mmf::INVALID_REC) key = (u64)p;
                }
                parents[i] = key;
                if (key != kEmpty) ensureChain(key);
            }
            t1 = nowMs() - t0;
            const double t1b = nowMs();
            for (size_t i = 0; i < n; ++i)
                rowFolder[i] = (parents[i] == kEmpty) ? kNone : indexOf(parents[i], false);
            t2 = nowMs() - t1b;
        }
        {
            const double t0 = nowMs();
            childStart.assign(nodes.size() + 1, 0);
            for (size_t i = 0; i < nodes.size(); ++i)
                if (nodes[i].parent != kNone && nodes[i].parent != kUnknown)
                    ++childStart[nodes[i].parent + 1];
            for (size_t i = 1; i < childStart.size(); ++i) childStart[i] += childStart[i - 1];
            childList.resize(childStart.back());
            std::vector<u32> fill(childStart.begin(), childStart.end() - 1);
            for (size_t i = 0; i < nodes.size(); ++i) {
                const u32 p = nodes[i].parent;
                if (p == kNone || p == kUnknown) continue;
                childList[fill[p]++] = (u32)i;
            }
            auto foldByte = [](unsigned char c) {
                return (unsigned char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
            };
            auto nameLess = [&](u32 a, u32 b) {
                const Node& na = nodes[a];
                const Node& nb = nodes[b];
                const size_t m = (std::min)((size_t)na.nameLen, (size_t)nb.nameLen);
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
            t3 = nowMs() - t0;
        }
        std::vector<u32> rank(nodes.size(), kNone);
        {
            const double     t0 = nowMs();
            std::vector<u32> roots;
            for (size_t i = 0; i < nodes.size(); ++i)
                if (nodes[i].parent == kNone) roots.push_back((u32)i);
            std::sort(roots.begin(), roots.end());
            struct Frame {
                u32 node;
                u32 child;
            };
            std::vector<Frame> stack;
            u32                next = 0;
            for (const u32 root : roots) {
                stack.clear();
                rank[root] = next++;
                stack.push_back({ root, childStart[root] });
                while (!stack.empty()) {
                    Frame&    f = stack.back();
                    const u32 p = f.node;
                    if (f.child >= childStart[p + 1]) {
                        stack.pop_back();
                        continue;
                    }
                    const u32 child = childList[f.child++];
                    rank[child]     = next++;
                    stack.push_back({ child, childStart[child] });
                }
            }
            t4 = nowMs() - t0;
        }
        std::vector<SortKey> keys(n);
        {
            const double t0 = nowMs();
            for (size_t i = 0; i < n; ++i) {
                const u32 f = rowFolder[i];
                const u32 r = (f == kNone || rank[f] == kNone) ? 0u : rank[f];
                keys[i].id  = ids[i];
                keys[i].key = ((u64)r << 32) | (u32)i;
            }
            t5 = nowMs() - t0;
        }
        std::vector<SortKey> top = keys;
        const double         q0  = nowMs();
        std::nth_element(top.begin(), top.begin() + (ptrdiff_t)(std::min(kTopK, n)), top.end(),
                         keyLess);
        const double         tTopK = nowMs() - q0;
        std::vector<SortKey> full = keys;
        const double         f0   = nowMs();
        parallelSort(full, kThreads);
        const double tFull    = nowMs() - f0;
        const bool   sortedOk = std::is_sorted(full.begin(), full.end(), keyLess);
        logMsg("  nodes: %zu (distinct folders + ancestors) for %zu rows\n", nodes.size(), n);
        logMsg("  H1 chains: distinct folders + ancestors : %7.1f ms\n", t1);
        logMsg("  H2 rank per row (hash)                 : %7.1f ms\n", t2);
        logMsg("  H3 children CSR + sort each level      : %7.1f ms\n", t3);
        logMsg("  H4 depth-first walk -> ranks           : %7.1f ms\n", t4);
        logMsg("  H5 decorate rows                       : %7.1f ms\n", t5);
        logMsg("  H6 top-%zu selection                    : %7.1f ms\n", kTopK, tTopK);
        // Same top-N logic as the provider, with the real path of each row: this is what the
        // list shows for the Path column.
        {
            constexpr size_t     kN = 10;
            std::vector<SortKey> kk = keys;
            std::nth_element(kk.begin(), kk.begin() + (ptrdiff_t)kN, kk.end(), keyLess);
            std::sort(kk.begin(), kk.begin() + (ptrdiff_t)kN, keyLess);
            logMsg("  asc top-%zu:\n", kN);
            for (size_t i = 0; i < kN; ++i) {
                const u32          rid    = (u32)kk[i].key;
                const mmf::Record* r      = st.record((mmf::RecId)ids[rid]);
                const auto         parent = (mmf::RecId)(r ? r->parent : 0);
                logMsg("    %2zu rank=%u row=%u path='%s'\n", i, (u32)(kk[i].key >> 32), rid,
                       st.fullPath(parent).c_str());
            }
            std::vector<SortKey> dd = keys;
            std::nth_element(dd.begin(), dd.begin() + (ptrdiff_t)(n - kN), dd.end(), keyLess);
            std::sort(dd.end() - (ptrdiff_t)kN, dd.end(), keyLess);
            logMsg("  desc top-%zu:\n", kN);
            for (size_t i = 0; i < kN; ++i) {
                const SortKey&     e      = dd[n - 1 - i];
                const u32          rid    = (u32)e.key;
                const mmf::Record* r      = st.record((mmf::RecId)ids[rid]);
                const auto         parent = (mmf::RecId)(r ? r->parent : 0);
                logMsg("    %2zu rank=%u row=%u path='%s'\n", i, (u32)(e.key >> 32), rid,
                       st.fullPath(parent).c_str());
            }
        }
        // Same layout as the provider: [asc head][middle][desc head ascending]; reading it
        // backwards must produce the descending order. Print both from the real data.
        {
            constexpr size_t     kN = 5;
            std::vector<SortKey> kk = keys;
            std::nth_element(kk.begin(), kk.begin() + (ptrdiff_t)kTopK, kk.end(), keyLess);
            std::sort(kk.begin(), kk.begin() + (ptrdiff_t)kTopK, keyLess);
            std::vector<SortKey> dd = keys;
            std::nth_element(dd.begin(), dd.begin() + (ptrdiff_t)(n - kTopK), dd.end(), keyLess);
            std::sort(dd.end() - (ptrdiff_t)kTopK, dd.end(), keyLess);

            std::vector<u32> ordered;
            ordered.reserve(n);
            for (size_t i = 0; i < kTopK; ++i) ordered.push_back((u32)kk[i].key);
            for (size_t i = 0; i < kTopK; ++i) ordered.push_back((u32)dd[n - 1 - i].key);   // ascending
            for (int pass = 0; pass < 2; ++pass) {
                logMsg("  %s:\n", pass ? "reverse read (desc)" : "forward read (asc)");
                for (size_t i = 0; i < kN; ++i) {
                    const u32          rid = pass ? ordered[n - 1 - i] : ordered[i];
                    const mmf::Record* r   = st.record((mmf::RecId)ids[rid]);
                    const auto         par = (mmf::RecId)(r ? r->parent : 0);
                    logMsg("    %zu row=%u path='%s'\n", i, rid, st.fullPath(par).c_str());
                }
            }
        }
        logMsg("  H7 full sort, %d threads                : %7.1f ms%s\n", kThreads, tFull,
               sortedOk ? "" : "   <-- NOT SORTED");
        logMsg("  => first correct screen: H1..H6 = %.1f ms, complete = %.1f ms\n",
               t1 + t2 + t3 + t4 + t5 + tTopK, t1 + t2 + t3 + t4 + t5 + tTopK + tFull);
    }

    ci.close();
    logMsg("\nsort bench done\n");
    return 0;
}

} // namespace tests
} // namespace pti

#endif // PRETTYTEXT_SRV_ENABLE_TESTS
