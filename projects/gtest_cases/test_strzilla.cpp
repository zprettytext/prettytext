#include "pch.h"
#include <immintrin.h>
#include <intrin.h>
#include <vector>
#include <cstring>
#include <cstdint>

namespace bmh_simd {

    using sz_size_t                 = size_t;
    using sz_cptr_t                 = const char *;
    static constexpr sz_size_t npos = size_t(-1);

    inline unsigned char ascii_tolower_uc(unsigned char c)
    {
        return (c >= 'A' && c <= 'Z') ? c + 0x20 : c;
    }

    // ==================== AVX2 确认函数 ====================
    static inline bool confirm_avx2(const char *textPos, const char *pat, sz_size_t patLen,
        bool case_insensitive)
    {
        sz_size_t offset       = 0;
        const sz_size_t stride = 32;

        if (!case_insensitive) {
            while (offset + stride <= patLen) {
                __m256i a  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(textPos + offset));
                __m256i b  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pat + offset));
                __m256i eq = _mm256_cmpeq_epi8(a, b);
                if (_mm256_movemask_epi8(eq) != 0xFFFFFFFF)
                    return false;
                offset += stride;
            }
        }
        else {
            const __m256i lower_bits = _mm256_set1_epi8(0x20);
            const __m256i upper_min  = _mm256_set1_epi8('A');
            const __m256i upper_max  = _mm256_set1_epi8('Z');
            while (offset + stride <= patLen) {
                __m256i a      = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(textPos + offset));
                __m256i b      = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pat + offset));
                __m256i mask_a = _mm256_and_si256(_mm256_cmpgt_epi8(a, _mm256_set1_epi8('A' - 1)),
                    _mm256_cmpgt_epi8(_mm256_set1_epi8('Z' + 1), a));
                __m256i mask_b = _mm256_and_si256(_mm256_cmpgt_epi8(b, _mm256_set1_epi8('A' - 1)),
                    _mm256_cmpgt_epi8(_mm256_set1_epi8('Z' + 1), b));
                a              = _mm256_or_si256(a, _mm256_and_si256(mask_a, lower_bits));
                b              = _mm256_or_si256(b, _mm256_and_si256(mask_b, lower_bits));
                if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(a, b)) != 0xFFFFFFFF)
                    return false;
                offset += stride;
            }
        }

        while (offset < patLen) {
            unsigned char ca = textPos[offset];
            unsigned char cb = pat[offset];
            if (case_insensitive) {
                if (ascii_tolower_uc(ca) != ascii_tolower_uc(cb))
                    return false;
            }
            else {
                if (ca != cb)
                    return false;
            }
            ++offset;
        }
        return true;
    }

    static inline bool confirm_avx512(const char *textPos, const char *pat, sz_size_t patLen,
        bool case_insensitive)
    {
        sz_size_t offset       = 0;
        const sz_size_t stride = 64;

        auto tolower512 = [](__m512i v) -> __m512i {
            const __m512i A    = _mm512_set1_epi8('A');
            const __m512i Z    = _mm512_set1_epi8('Z');
            const __m512i bits = _mm512_set1_epi8(0x20);
            __mmask64 mask     = _mm512_cmpge_epu8_mask(v, A) & _mm512_cmple_epu8_mask(v, Z);
            return _mm512_mask_add_epi8(v, mask, v, bits);
        };

        if (!case_insensitive) {
            while (offset + stride <= patLen) {
                __m512i a = _mm512_loadu_si512(textPos + offset);
                __m512i b = _mm512_loadu_si512(pat + offset);
                if (_mm512_cmpeq_epi8_mask(a, b) != 0xFFFFFFFFFFFFFFFFull)
                    return false;
                offset += stride;
            }
        }
        else {
            while (offset + stride <= patLen) {
                __m512i a = tolower512(_mm512_loadu_si512(textPos + offset));
                __m512i b = tolower512(_mm512_loadu_si512(pat + offset));
                if (_mm512_cmpeq_epi8_mask(a, b) != 0xFFFFFFFFFFFFFFFFull)
                    return false;
                offset += stride;
            }
        }

        while (offset < patLen) {
            if (ascii_tolower_uc(textPos[offset]) != ascii_tolower_uc(pat[offset]) && !case_insensitive)
                if (textPos[offset] != pat[offset])
                    return false;
            ++offset;
        }
        return true;
    }

    inline std::vector<sz_size_t> bmh_search_all(sz_cptr_t text, sz_size_t textLen, sz_cptr_t pat,
        sz_size_t patLen, bool ascii_case_insensitive = false)
    {
        std::vector<sz_size_t> results;
        if (patLen == 0 || textLen < patLen)
            return results;

        sz_size_t skip[256];
        std::memset(skip, 0, sizeof(skip));
        for (int i = 0; i < 256; ++i)
            skip[i] = patLen;

        if (ascii_case_insensitive) {
            for (sz_size_t i = 0; i < patLen - 1; ++i) {
                unsigned char c = ascii_tolower_uc(static_cast<unsigned char>(pat[i]));
                skip[c]         = patLen - 1 - i;
            }
            unsigned char last = ascii_tolower_uc(static_cast<unsigned char>(pat[patLen - 1]));
            skip[last]         = patLen;
        }
        else {
            for (sz_size_t i = 0; i < patLen - 1; ++i) {
                skip[(unsigned char)pat[i]] = patLen - 1 - i;
            }
        }

        sz_size_t i          = 0;
        const sz_size_t last = patLen - 1;

        while (i <= textLen - patLen) {
            unsigned char tc = ascii_case_insensitive ? ascii_tolower_uc(text[i + last]) : text[i + last];

            unsigned char pc = ascii_case_insensitive ? ascii_tolower_uc(pat[last]) : pat[last];

            if (tc == pc) {
                bool match = confirm_avx512(text + i, pat, patLen, ascii_case_insensitive);
                if (match) {
                    results.push_back(i);
                    i += 1;  
                }
                else {
                    i += skip[tc];
                }
            }
            else {
                i += skip[tc];
            }
        }
        return results;
    }
} 

TEST(StrZilla01, StrZillaTest) {

  const char *haystack = "tABc ddddd abc ssss ABC";
    auto pos             = bmh_simd::bmh_search_all(haystack, std::strlen(haystack), "abc", 3, true);
    for (auto p : pos)
        std::cout << "Found at: " << p << std::endl;
    // 输出：0, 11, 20
}