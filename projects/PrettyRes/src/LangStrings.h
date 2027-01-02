#pragma once
#include "PrettyUtils/PrettyRes.h"

namespace pretty_res {

struct PrettyResStringEntry {
  int         id;
  const char* text;
};

extern const PrettyResStringEntry kStringsEn[];
extern const std::size_t          kStringsEnCount;
extern const PrettyResStringEntry kStringsZh[];
extern const std::size_t          kStringsZhCount;

} // namespace pretty_res
