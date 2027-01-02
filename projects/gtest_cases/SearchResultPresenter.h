#pragma once
#include <iostream>
#include <string>
#include <vector>
#include <algorithm> // for std::sort, std::max
#include <optional>  // for std::optional
#include <cctype>    // for std::isspace

/**
 * @brief Defines a single search match.
 */
struct SearchMatch {
  /**
   * @brief The absolute offset of the match in the original text.
   */
  size_t offset;
  /**
   * @brief The length of the match.
   */
  size_t len;
};

/**
 * @brief The type of a display segment.
 */
enum class SegmentType {
  Context,  // Surrounding text
  Match,    // A highlighted match
  Fold      // A folded (omitted) block of text
};

/**
 * @brief A segment of text for display.
 *
 * The UI can render these segments based on their type.
 */
struct DisplaySegment {
  std::string text;
  SegmentType type;

  /**
   * @brief If type == Match, this stores the absolute offset in the original text.
   */
  std::optional<size_t> originalOffset;

  DisplaySegment(std::string t, SegmentType ty, std::optional<size_t> o = std::nullopt)
    : text(std::move(t)), type(ty), originalOffset(o) {
  }
};


/**
 * @brief A search result presentation model.
 *
 * Implements the rules for generating a user-friendly view of search results.
 */
class SearchResultPresenter {
private:
  /**
   * @brief (Internal) Represents a display interval for the merge algorithm.
   */
  struct DisplayInterval {
    size_t start;
    size_t end;
    // Stores the original matches that fall within this interval.
    std::vector<SearchMatch> matches;

    bool operator<(const DisplayInterval& other) const {
      return start < other.start;
    }
  };

  /**
   * @brief A UTF-8 safe version of finding a character boundary.
   *
   * Steps backwards from desiredStart to find the beginning of a UTF-8 character.
   * This prevents splitting multi-byte characters.
   *
   * @param text The full UTF-8 text.
   * @param desiredStart The desired starting *byte* position.
   * @return The adjusted *byte* position that is on a UTF-8 character boundary.
   */
  size_t findCharBoundary_UTF8(const std::string& text, size_t desiredStart) {
    if (desiredStart == 0) {
      return 0;
    }
    if (desiredStart >= text.length()) {
      return text.length();
    }

    size_t p = desiredStart;

    // Step backwards while we are on UTF-8 "continuation bytes"
    // (binary 10xxxxxx, hex 0x80 to 0xBF)
    while (p > 0 && (static_cast<unsigned char>(text[p]) & 0xC0) == 0x80) {
      p--;
    }

    // p is now either at the start of the string (0),
    // or at the beginning byte of a UTF-8 character.
    return p;
  }

public:
  /**
   * @brief Processes search results to generate display segments.
   *
   * @param text The full original text.
   * @param results The raw search results (must be sorted by offset).
   * @return A vector of DisplaySegments for rendering.
   */
  std::vector<DisplaySegment> process(const std::string& text, std::vector<SearchMatch>& results) {
    std::cerr << "--- New Process Call ---" << std::endl;
    std::cerr << "Text length: " << text.length() << std::endl;
    std::cerr << "Initial match count: " << results.size() << std::endl;
    for(size_t i = 0; i < results.size(); ++i) {
        std::cerr << "  Match " << i << ": offset=" << results[i].offset << ", len=" << results[i].len << std::endl;
    }


    std::vector<DisplaySegment> output;
    if (results.empty() || text.empty()) {
      return output;
    }

    // 1. Ensure results are sorted by offset.
    std::sort(results.begin(), results.end(), [](const auto& a, const auto& b) {
      return a.offset < b.offset;
    });

    // 2. Create a "display interval" for each match, including context.
    const size_t context_size = 100;
    std::vector<DisplayInterval> intervals;
    for (const auto& match : results) {
      size_t desiredStart = (match.offset > context_size) ? (match.offset - context_size) : 0;
      size_t contextStart = findCharBoundary_UTF8(text, desiredStart);

      size_t desiredEnd = match.offset + match.len + context_size;
      size_t contextEnd = (std::min)(desiredEnd, text.length());
      
      intervals.push_back({ contextStart, contextEnd, {match} });
      std::cerr << "Created interval for match at " << match.offset << ": [" << contextStart << ", " << contextEnd << "]" << std::endl;
    }

    // 3. Merge overlapping "display intervals".
    std::vector<DisplayInterval> mergedIntervals;
    if (intervals.empty()) {
      return output;
    }

    mergedIntervals.push_back(intervals[0]);
    for (size_t i = 1; i < intervals.size(); ++i) {
      DisplayInterval& last = mergedIntervals.back();
      const DisplayInterval& current = intervals[i];

      if (current.start <= last.end) {
        last.end = (std::max)(last.end, current.end);
        last.matches.insert(last.matches.end(), current.matches.begin(), current.matches.end());
        std::cerr << "Merged interval. New last.end: " << last.end << std::endl;
      } else {
        mergedIntervals.push_back(current);
        std::cerr << "Pushed new interval." << std::endl;
      }
    }

    // 4. Generate display segments from the merged intervals.
    size_t lastIntervalEnd = 0;
    for (size_t i = 0; i < mergedIntervals.size(); ++i) {
      const auto& interval = mergedIntervals[i];
      std::cerr << "Processing merged interval " << i << ": [" << interval.start << ", " << interval.end << "]" << std::endl;

      if (interval.start > lastIntervalEnd) {
        output.emplace_back(" ... ", SegmentType::Fold);
        std::cerr << "  Added Fold segment." << std::endl;
      }

      size_t intervalCursor = interval.start;
      
      auto matches = interval.matches;
      std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b){
          return a.offset < b.offset;
      });

      for (const auto& match : matches) {
        std::cerr << "  Processing match: offset=" << match.offset << ", len=" << match.len << std::endl;
        if (match.offset > intervalCursor) {
          std::string context_str = text.substr(intervalCursor, match.offset - intervalCursor);
          output.emplace_back(context_str, SegmentType::Context);
          std::cerr << "    Added Context: substr(" << intervalCursor << ", " << match.offset - intervalCursor << ") -> '" << context_str << "'" << std::endl;
        }

        if (match.len > 0) {
            std::string match_str = text.substr(match.offset, match.len);
            output.emplace_back(match_str, SegmentType::Match, match.offset);
            std::cerr << "    Added Match: substr(" << match.offset << ", " << match.len << ") -> '" << match_str << "'" << std::endl;
        }

        intervalCursor = match.offset + match.len;
      }

      if (interval.end > intervalCursor) {
        std::string context_str = text.substr(intervalCursor, interval.end - intervalCursor);
        output.emplace_back(context_str, SegmentType::Context);
        std::cerr << "  Added Trailing Context: substr(" << intervalCursor << ", " << interval.end - intervalCursor << ") -> '" << context_str << "'" << std::endl;
      }

      lastIntervalEnd = interval.end;
    }

    return output;
  }
};
