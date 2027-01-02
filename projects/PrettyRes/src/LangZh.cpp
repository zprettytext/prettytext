#include "pch.h"
#include "LangStrings.h"

namespace pretty_res {

const PrettyResStringEntry kStringsZh[] = {
#define PR_STRING(id, en, zh) { id, zh },
#include "LangStringList.h"
#undef PR_STRING
};

const std::size_t kStringsZhCount = sizeof(kStringsZh) / sizeof(kStringsZh[0]);

static_assert(sizeof(kStringsZh) / sizeof(kStringsZh[0]) == PR_STR_COUNT,
              "LangStringList.h is out of sync with PrettyResStringId.h");

} // namespace pretty_res
