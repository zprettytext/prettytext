#include "ThemeManager.h"
#include "ThemeLoader.h"
#include "PrettyUtils/PrettyRes.h"

#include <algorithm>
#include <system_error>

namespace pretty_theme {

ThemeManager& ThemeManager::Instance() {
  static ThemeManager instance;
  return instance;
}

void ThemeManager::Scan() {
  list_.clear();

  std::error_code ec;
  if (!std::filesystem::is_directory(dir_, ec)) return;

  for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec)) continue;
    if (entry.path().extension() != ".json") continue;

    ThemeInfo info;
    if (!ThemeLoader::ReadMeta(entry.path(), info)) continue;
    if (info.id.empty()) info.id = entry.path().stem().string();
    if (info.name.empty()) info.name = info.id;
    list_.push_back(std::move(info));
  }

  std::sort(list_.begin(), list_.end(),
            [](const ThemeInfo& a, const ThemeInfo& b) { return a.id < b.id; });
}

bool ThemeManager::LoadActive() {
  if (list_.empty()) return false;

  const auto known = [this](const std::string& id) {
    return std::any_of(list_.begin(), list_.end(),
                       [&id](const ThemeInfo& info) { return info.id == id; });
  };

  std::string id = active_id_;
  if (id.empty() || !known(id)) id = list_.front().id;

  const std::filesystem::path path = dir_ / (id + ".json");
  return ApplyTheme(path, id);
}

bool ThemeManager::ApplyLoaded(ThemeLoader& loader, const std::string& fallback_id) {
  active_id_ = loader.id().empty() ? fallback_id : loader.id();
  is_dark_ = loader.is_dark();

  styles_.clear();

  // One canonical colour table; styles that don't override colours share it.
  auto global = std::make_unique<Style>(loader.ResolveGlobal());
  colors_ = global->colors;
  styles_.emplace(kGlobalStyle, std::move(global));

  for (const std::string& key : loader.AppKeys()) {
    auto style = std::make_unique<Style>(loader.Resolve(key));
    if (!loader.HasColorOverrides(key)) style->colors = colors_;
    styles_.emplace(key, std::move(style));
  }
  if (change_fn_) {
    change_fn_();
  }
  return true;
}

bool ThemeManager::ApplyTheme(const std::filesystem::path& path,
                              const std::string& fallback_id) {
  ThemeLoader loader;
  if (!loader.LoadFromFile(path)) return false;
  return ApplyLoaded(loader, fallback_id);
}

// Built-in themes shipped in PrettyRes.dll. The id is read from each JSON.
namespace {
struct ResourceTheme { int resId; const char* fallbackId; };
constexpr ResourceTheme kResourceThemes[] = {
    {IDR_JSON_THEME_DARK,            "dark"},
    {IDR_JSON_THEME_AMOYLY,          "amoyly"},
    {IDR_JSON_THEME_CUSTOM_DARK,     "custom-dark"},
    {IDR_JSON_THEME_DARK_AND_SMOOTH, "dark-and-smooth"},
};

bool ReadResourceJson(int resId, std::string& text) {
  void* data = nullptr;
  int size = 0;
  if (!PrettyRes_GetRes(resId, L"JSON", data, size) || data == nullptr || size <= 0)
    return false;
  text.assign(static_cast<const char*>(data), static_cast<size_t>(size));
  return true;
}
} // namespace

bool ThemeManager::InitializeFromResources(const std::string& active_id) {
  styles_.clear();
  colors_ = std::make_shared<Color[]>(kColorTableSize);
  auto global = std::make_unique<Style>();
  global->colors = colors_;
  styles_.emplace(kGlobalStyle, std::move(global));

  list_.clear();
  resource_ids_.clear();
  for (const auto& rt : kResourceThemes) {
    std::string text;
    if (!ReadResourceJson(rt.resId, text)) continue;
    ThemeLoader loader;
    if (!loader.LoadFromString(text)) continue;
    ThemeInfo info;
    info.id = loader.id().empty() ? rt.fallbackId : loader.id();
    info.name = loader.name().empty() ? info.id : loader.name();
    info.is_dark = loader.is_dark();
    list_.push_back(info);
    resource_ids_[info.id] = rt.resId;
  }
  if (list_.empty()) return false;
  return SetActive(active_id);
}

bool ThemeManager::Initialize(const std::wstring& theme_dir, const std::string& active_id) {
  dir_ = theme_dir;
  active_id_ = active_id;
  styles_.clear();
  colors_ = std::make_shared<Color[]>(kColorTableSize);
  auto global = std::make_unique<Style>();
  global->colors = colors_;
  styles_.emplace(kGlobalStyle, std::move(global));
  Scan();
  return LoadActive();
}

bool ThemeManager::SetActive(const std::string& id) {
  if (!resource_ids_.empty()) {
    auto it = resource_ids_.find(id);
    if (it == resource_ids_.end()) {
      // Unknown id: fall back to the first built-in theme.
      if (list_.empty()) return false;
      it = resource_ids_.find(list_.front().id);
      if (it == resource_ids_.end()) return false;
    }
    std::string text;
    if (!ReadResourceJson(it->second, text)) return false;
    ThemeLoader loader;
    if (!loader.LoadFromString(text)) return false;
    return ApplyLoaded(loader, id);
  }

  const std::filesystem::path path = dir_ / (id + ".json");
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return false;
  return ApplyTheme(path, id);
}

bool ThemeManager::Reload() {
  if (!resource_ids_.empty()) {
    const std::string id = active_id_;
    return InitializeFromResources(id);
  }
  Scan();
  return LoadActive();
}

}  // namespace pretty_theme
