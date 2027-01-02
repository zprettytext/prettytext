#pragma once
#include <immintrin.h>
#include <intrin.h>
#include <vector>
#include <cstring>
#include <cstdint>

namespace bmh_simd {

    using sz_size_t                 = size_t;
    static constexpr sz_size_t npos = size_t(-1);

    class BoyerMooreHorspoolSearcher
    {
      private:
        std::vector<unsigned char> pattern_data_;
        sz_size_t pat_len_ = 0;
        sz_size_t skip_[256]{}; 
        bool case_insensitive_ = false;

        enum class SimdLevel { Scalar, AVX2, AVX512 } simd_level_;

        using ConfirmFn       = bool (*)(const char *, const char *, sz_size_t, bool);
        ConfirmFn confirm_fn_ = nullptr;

        static SimdLevel detect_simd()
        {
            int info[4] = {};
            __cpuid(info, 1);
            bool has_avx  = (info[2] & (1 << 28)) != 0; // AVX
            bool has_avx2 = false;
            if (has_avx) {
                __cpuidex(info, 7, 0);
                has_avx2 = (info[1] & (1 << 5)) != 0; // AVX2
                if ((info[1] & (1 << 16)) != 0)       // AVX-512F
                    return SimdLevel::AVX512;
            }
            return has_avx2 ? SimdLevel::AVX2 : SimdLevel::Scalar;
        }

        static bool confirm_avx512(const char *text, const char *pat, sz_size_t len, bool insensitive)
        {
            auto tolower512 = [](__m512i v) -> __m512i {
                const __m512i A    = _mm512_set1_epi8('A');
                const __m512i Z    = _mm512_set1_epi8('Z');
                const __m512i bits = _mm512_set1_epi8(0x20);
                __mmask64 m        = _mm512_cmpge_epu8_mask(v, A) & _mm512_cmple_epu8_mask(v, Z);
                return _mm512_mask_add_epi8(v, m, v, bits);
            };

            sz_size_t o = 0;
            if (!insensitive) {
                for (; o + 64 <= len; o += 64) {
                    __m512i a = _mm512_loadu_si512(text + o);
                    __m512i b = _mm512_loadu_si512(pat + o);
                    if (_mm512_cmpeq_epi8_mask(a, b) != ~0ull)
                        return false;
                }
            }
            else {
                for (; o + 64 <= len; o += 64) {
                    __m512i a = tolower512(_mm512_loadu_si512(text + o));
                    __m512i b = _mm512_loadu_si512(pat + o);
                    if (_mm512_cmpeq_epi8_mask(a, b) != ~0ull)
                        return false;
                }
            }
            while (o < len) {
                unsigned char a = text[o], b = pat[o];
                if (insensitive ? (ascii_tolower_uc(a) != ascii_tolower_uc(b)) : (a != b))
                    return false;
                ++o;
            }
            return true;
        }

        static bool confirm_avx2(const char *text, const char *pat, sz_size_t len, bool insensitive)
        {
            const __m256i bits = _mm256_set1_epi8(0x20);
            const __m256i Amin = _mm256_set1_epi8('A' - 1);
            const __m256i Zmax = _mm256_set1_epi8('Z' + 1);

            sz_size_t o = 0;
            if (!insensitive) {
                for (; o + 32 <= len; o += 32) {
                    __m256i a = _mm256_loadu_si256((const __m256i *)(text + o));
                    __m256i b = _mm256_loadu_si256((const __m256i *)(pat + o));
                    if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(a, b)) != -1)
                        return false;
                }
            }
            else {
                for (; o + 32 <= len; o += 32) {
                    __m256i a  = _mm256_loadu_si256((const __m256i *)(text + o));
                    __m256i b  = _mm256_loadu_si256((const __m256i *)(pat + o));
                    __m256i ma = _mm256_and_si256(_mm256_cmpgt_epi8(a, Amin), _mm256_cmpgt_epi8(Zmax, a));
                    // b is already lowercased, no need to process it
                    a          = _mm256_or_si256(a, _mm256_and_si256(ma, bits));
                    
                    if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(a, b)) != -1)
                        return false;
                }
            }
            while (o < len) {
                unsigned char a = text[o], b = pat[o];
                if (insensitive ? (ascii_tolower_uc(a) != ascii_tolower_uc(b)) : (a != b))
                    return false;
                ++o;
            }
            return true;
        }

        static bool confirm_scalar(const char *text, const char *pat, sz_size_t len, bool insensitive)
        {
            if (!insensitive)
                return std::memcmp(text, pat, len) == 0;
            for (sz_size_t i = 0; i < len; ++i) {
                if (ascii_tolower_uc(text[i]) != (unsigned char)pat[i])
                    return false;
            }
            return true;
        }

        static inline unsigned char ascii_tolower_uc(unsigned char c)
        {
             // Optimized: 'A'-'Z' are 65-90. (c - 'A') <= 25u covers the range.
            // << 5 multiplies by 32 (0x20), turning 'A' (0x41) into 'a' (0x61).
            return c | ((unsigned char)((c - 'A') <= 25u) << 5);
        }


        template <typename ConfirmPolicy>
        std::vector<sz_size_t> search_all_impl(const char *text, sz_size_t text_len, ConfirmPolicy confirm_policy) const
        {
            std::vector<sz_size_t> results;
            if (pat_len_ == 0 || text_len < pat_len_)
                return results;

            sz_size_t i          = 0;
            const sz_size_t last = pat_len_ - 1;
            
            // The skip table relies on the pattern being lowercased if case_insensitive is true.
            // pattern_data_ is already processed in constructor.

            while (i <= text_len - pat_len_) {
                unsigned char tc = text[i + last];
                if (case_insensitive_) tc = ascii_tolower_uc(tc);

                if (tc == pattern_data_[last]) {
                    if (confirm_policy(text + i, (const char *)pattern_data_.data(), pat_len_, case_insensitive_)) {
                        results.push_back(i);
                        i += 1;
                    }
                    else {
                        i += skip_[tc];
                    }
                }
                else {
                    i += skip_[tc];
                }
            }
            return results;
        }

      public:
        BoyerMooreHorspoolSearcher(const char *pattern, sz_size_t pat_len, bool case_insensitive = false)
            : pat_len_(pat_len), case_insensitive_(case_insensitive), simd_level_(detect_simd())
        {
            if (pat_len == 0)
                return;

            pattern_data_.resize(pat_len);
            for (sz_size_t i = 0; i < pat_len; ++i) {
                pattern_data_[i] = case_insensitive ? ascii_tolower_uc(pattern[i]) : (unsigned char)pattern[i];
            }

            for (int i = 0; i < 256; ++i)
                skip_[i] = pat_len;
            for (sz_size_t i = 0; i < pat_len - 1; ++i) {
                unsigned char c = pattern_data_[i];
                skip_[c]        = pat_len - 1 - i;
            }
        }

        BoyerMooreHorspoolSearcher(const BoyerMooreHorspoolSearcher &)            = delete;
        BoyerMooreHorspoolSearcher &operator=(const BoyerMooreHorspoolSearcher &) = delete;

        BoyerMooreHorspoolSearcher(BoyerMooreHorspoolSearcher &&)            = default;
        BoyerMooreHorspoolSearcher &operator=(BoyerMooreHorspoolSearcher &&) = default;

        std::vector<sz_size_t> search_all(const char *text, sz_size_t text_len) const
        {
            if (simd_level_ == SimdLevel::AVX512)
                return search_all_impl(text, text_len, confirm_avx512);
            else if (simd_level_ == SimdLevel::AVX2)
                return search_all_impl(text, text_len, confirm_avx2);
            else
                return search_all_impl(text, text_len, confirm_scalar);
        }

        sz_size_t pattern_length() const { return pat_len_; }
    };

} // namespace bmh_simd