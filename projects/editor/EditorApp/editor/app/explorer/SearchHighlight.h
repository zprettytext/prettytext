#pragma once
// ---------------------------------------------------------------------------
// SearchHighlight.h - case-insensitive literal match ranges for highlighting.
//
// Shared by the sidebar tree and the result list so both mark hits identically.
// ---------------------------------------------------------------------------
#include <windows.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace editor_app {

// Appends [begin, end) ranges to highlight. The query is split like the search parser does
// (spaces separate terms, quotes group, `!` negates) and only the positive plain terms are
// marked: a wildcard term has no literal text and a path term is not in the name column.
inline void FindMatchRanges(const std::wstring& hay, const std::wstring& query,
                            std::vector<std::pair<size_t, size_t>>& ranges) {
    ranges.clear();
    if (hay.empty() || query.empty()) return;

    std::vector<std::wstring> terms;
    {
        std::wstring cur;
        bool         quoted = false;
        auto         flush  = [&] {
            bool negated = false;
            while (!cur.empty() && cur[0] == L'!') {
                negated = !negated;
                cur.erase(cur.begin());
            }
            if (!negated && !cur.empty()) terms.push_back(cur);
            cur.clear();
        };
        for (const wchar_t c : query) {
            if (c == L'"') {
                quoted = !quoted;
                continue;
            }
            if (!quoted && (c == L' ' || c == L'\t')) {
                flush();
                continue;
            }
            cur.push_back(c);
        }
        flush();
    }

    for (auto& needle : terms) {
        if (needle.find_first_of(L"*?") != std::wstring::npos) continue;   // no literal text
        if (needle.find(L'\\') != std::wstring::npos) continue;            // path term
        if (needle.size() > hay.size()) continue;

        std::wstring loweredHay    = hay;
        std::wstring loweredNeedle = needle;
        ::CharLowerBuffW(loweredHay.data(), (DWORD)loweredHay.size());
        ::CharLowerBuffW(loweredNeedle.data(), (DWORD)loweredNeedle.size());
        // CharLowerBuff can change the length for some locales; skip rather than highlight
        // the wrong characters.
        if (loweredHay.size() != hay.size() || loweredNeedle.size() != needle.size()) continue;

        size_t pos = 0;
        while ((pos = loweredHay.find(loweredNeedle, pos)) != std::wstring::npos) {
            ranges.emplace_back(pos, pos + loweredNeedle.size());
            pos += loweredNeedle.size();
        }
    }

    std::sort(ranges.begin(), ranges.end());
    // Merge overlapping/adjacent ranges so the painter never gets duplicates.
    size_t w = 0;
    for (size_t r = 0; r < ranges.size(); ++r) {
        if (w && ranges[r].first <= ranges[w - 1].second) {
            ranges[w - 1].second = (std::max)(ranges[w - 1].second, ranges[r].second);
        } else {
            ranges[w++] = ranges[r];
        }
    }
    ranges.resize(w);
}

} // namespace editor_app
