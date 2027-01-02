#include "pch.h"
#include "LangStrings.h"
#include <atomic>

namespace {

std::atomic<int> g_language{PRETTYRES_LANG_EN};

using StringTable = const char* [PR_STR_COUNT];
StringTable g_tableEn{};
StringTable g_tableZh{};

void BuildTables()
{
  for (std::size_t i = 0; i < pretty_res::kStringsEnCount; ++i) {
    const auto& entry = pretty_res::kStringsEn[i];
    if (entry.id >= 0 && entry.id < PR_STR_COUNT) {
      g_tableEn[entry.id] = entry.text;
    }
  }
  for (std::size_t i = 0; i < pretty_res::kStringsZhCount; ++i) {
    const auto& entry = pretty_res::kStringsZh[i];
    if (entry.id >= 0 && entry.id < PR_STR_COUNT) {
      g_tableZh[entry.id] = entry.text;
    }
  }
}

} // namespace

void PrettyRes_SetLanguage(int lang)
{
  g_language.store(lang == PRETTYRES_LANG_ZH ? PRETTYRES_LANG_ZH : PRETTYRES_LANG_EN);
}

int PrettyRes_GetLanguage()
{
  return g_language.load();
}

const char* PrettyRes_GetString(int stringId)
{
  if (stringId < 0 || stringId >= PR_STR_COUNT) {
    return "";
  }

  static const bool initialized = [] {
    BuildTables();
    return true;
  }();
  (void)initialized;

  const char* const* table =
      (g_language.load() == PRETTYRES_LANG_ZH) ? g_tableZh : g_tableEn;
  return table[stringId] != nullptr ? table[stringId] : "";
}

std::string PrettyRes_Format(int stringId, const std::vector<std::string>& args)
{
  const std::string fmt = PrettyRes_GetString(stringId);
  std::string out;
  out.reserve(fmt.size());

  for (size_t i = 0; i < fmt.size();) {
    if (fmt[i] == '{') {
      const size_t end = fmt.find('}', i + 1);
      if (end != std::string::npos && end > i + 1) {
        bool numeric = true;
        for (size_t k = i + 1; k < end; ++k) {
          if (fmt[k] < '0' || fmt[k] > '9') {
            numeric = false;
            break;
          }
        }
        if (numeric) {
          const int index = std::stoi(fmt.substr(i + 1, end - i - 1));
          if (index >= 0 && index < static_cast<int>(args.size())) {
            out += args[index];
          }
          i = end + 1;
          continue;
        }
      }
    }
    out += fmt[i++];
  }

  return out;
}
