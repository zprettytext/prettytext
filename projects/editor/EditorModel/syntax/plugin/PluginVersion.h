#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace syntax {
namespace plugin {

// Compares "0.25.0-1" style versions by their numeric components instead of
// byte order: plain string comparison gets both 0.9 vs 0.10 and -9 vs -10 wrong.
// Missing trailing components count as zero, so "1.2" == "1.2.0".
// Returns <0 when a < b, 0 when equal, >0 when a > b.
inline int CompareVersions(const std::string& a, const std::string& b) {
  auto digit_runs = [](const std::string& text) {
    std::vector<uint64_t> parts;
    size_t i = 0;
    while (i < text.size()) {
      if (text[i] < '0' || text[i] > '9') {
        ++i;
        continue;
      }
      uint64_t value = 0;
      while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        value = value * 10 + static_cast<uint64_t>(text[i] - '0');
        ++i;
      }
      parts.push_back(value);
    }
    return parts;
  };

  const std::vector<uint64_t> lhs = digit_runs(a);
  const std::vector<uint64_t> rhs = digit_runs(b);
  const size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
  for (size_t i = 0; i < common; ++i) {
    if (lhs[i] != rhs[i]) return lhs[i] < rhs[i] ? -1 : 1;
  }
  for (size_t i = common; i < lhs.size(); ++i) {
    if (lhs[i] != 0) return 1;
  }
  for (size_t i = common; i < rhs.size(); ++i) {
    if (rhs[i] != 0) return -1;
  }
  return 0;
}

}  // namespace plugin
}  // namespace syntax
