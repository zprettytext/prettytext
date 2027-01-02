#include "pch.h"
#include "LangStrings.h"

namespace pretty_res {

const PrettyResStringEntry kStringsEn[] = {
#define PR_STRING(id, en, zh) { id, en },
#include "LangStringList.h"
#undef PR_STRING
};

const std::size_t kStringsEnCount = sizeof(kStringsEn) / sizeof(kStringsEn[0]);

static_assert(sizeof(kStringsEn) / sizeof(kStringsEn[0]) == PR_STR_COUNT,
              "LangStringList.h is out of sync with PrettyResStringId.def");

} // namespace pretty_res
