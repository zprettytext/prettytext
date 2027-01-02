#pragma once

#include <cmath>
#include <stdexcept>
#include <string>

namespace syncdb::detail {

// Fractional index used for stable sibling ordering.
//
// Keys are base62 strings ordered by `ORDER BY sort_key ASC, id ASC`.
// Inserting between two keys does not renumber other rows, so a move never triggers
// a wide rewrite. Based on the fractional-indexing midpoint algorithm.

inline const std::string& b62() {
  static const std::string s =
      "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  return s;
}

// Returns key k with a < k < b (lexicographic).
// - a == "" means -inf; hasB == false means +inf.
// - requires a < b; generated keys never end with '0'.
inline std::string midpoint(const std::string& a, const std::string& b, bool hasB) {
  const std::string& D = b62();
  if (hasB) {
    if (!(a < b)) throw std::runtime_error("midpoint: lower bound >= upper bound");
    if (!b.empty() && b.back() == D[0]) throw std::runtime_error("midpoint: upper ends with zero");
  }
  if (!a.empty() && a.back() == D[0]) throw std::runtime_error("midpoint: lower ends with zero");

  if (hasB) {
    size_t n = 0;
    while (n < b.size()) {
      char ca = (n < a.size()) ? a[n] : D[0];
      if (ca != b[n]) break;
      ++n;
    }
    if (n > 0) {
      std::string aRest = (a.size() > n) ? a.substr(n) : std::string();
      std::string bRest = b.substr(n);
      return b.substr(0, n) + midpoint(aRest, bRest, !bRest.empty());
    }
  }

  int digitA = a.empty() ? 0 : static_cast<int>(D.find(a[0]));
  int digitB = hasB ? static_cast<int>(D.find(b[0])) : static_cast<int>(D.size());
  if (digitA < 0 || digitB < 0) throw std::runtime_error("midpoint: invalid digit");

  if (digitB - digitA > 1) {
    int mid = static_cast<int>(std::lround(0.5 * (digitA + digitB)));
    return std::string(1, D[mid]);
  }
  if (hasB && b.size() > 1) {
    return b.substr(0, 1);
  }
  std::string aRest = (a.size() > 1) ? a.substr(1) : std::string();
  return std::string(1, D[digitA]) + midpoint(aRest, std::string(), false);
}

inline std::string firstKey() { return midpoint("", "", false); }

// Append after `last` (empty => first key).
inline std::string keyAfter(const std::string& last) {
  if (last.empty()) return firstKey();
  return midpoint(last, std::string(), false);
}

// Insert between prev and next (prev empty => head; next empty => tail).
inline std::string keyBetween(const std::string& prev, const std::string& next) {
  bool hasNext = !next.empty();
  return midpoint(prev, next, hasNext);
}

}  // namespace syncdb::detail
