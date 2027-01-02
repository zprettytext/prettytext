#pragma once

#include "ThemeTypes.h"
#include "PrettyUtils/PrettyUtilsDefine.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pretty_theme {

class ThemeLoader; // forward declaration; full type used only in the .cpp

// Key used for the resolved style that is not tied to a concrete app.
inline constexpr const char* kGlobalStyle = "";

// Process-wide theme: scans a theme directory, loads the active theme file and
// keeps one resolved Style per app.
class PRETTYTEXT_CLASS ThemeManager {
public:
  static ThemeManager& Instance();

  // Scans `theme_dir` for "*.json" and loads `active_id` (falling back to the
  // first theme when the id is unknown). Returns false when nothing loaded.
  bool Initialize(const std::wstring& theme_dir, const std::string& active_id);
  // Loads the built-in themes from PrettyRes.dll resources instead of AppData.
  bool InitializeFromResources(const std::string& active_id);

  const std::vector<ThemeInfo>& List() const { return list_; }
  const std::string& ActiveId() const { return active_id_; }
  bool IsDark() const { return is_dark_; }

  // Resolved style for `app_key`; unknown keys fall back to the global style.
  // Before a theme is initialized this returns a default-constructed style.
  template <class T = Style>
  const T& GetStyle(const std::string& app_key={}) const {
    if (const auto it = styles_.find(app_key); it != styles_.end()) {
      return static_cast<const T&>(*it->second);
    }
    auto it = styles_.find(kGlobalStyle);
    return static_cast<const T&>(*it->second);
  }

  // Switch the active theme by id. Returns false when the id is unknown.
  bool SetActive(const std::string& id);
  // Re-scan the directory and reload the active theme.
  bool Reload();

  // Invoked after the active theme is (re)loaded successfully. Consumers that
  // mirror the theme (e.g. the native chrome) register their sync here.
  using ChangeFn = std::function<void()>;
  void SetChangeFn(ChangeFn fn) { change_fn_ = std::move(fn); }

private:
  ThemeManager() = default;
  ThemeManager(const ThemeManager&) = delete;
  ThemeManager& operator=(const ThemeManager&) = delete;

  void Scan();
  bool LoadActive();
  bool ApplyTheme(const std::filesystem::path& path, const std::string& fallback_id);
  bool ApplyLoaded(ThemeLoader& loader, const std::string& fallback_id);

  // Resource mode: theme id -> resource id. Empty when using AppData files.
  std::map<std::string, int> resource_ids_;

  std::filesystem::path dir_;
  std::string active_id_;
  bool is_dark_ = false;
  std::vector<ThemeInfo> list_;
  // Every resolved style, keyed by app. No parser state is kept alive.
  std::map<std::string, std::unique_ptr<Style>> styles_;
  // Canonical colour table; styles that don't override colours share it.
  std::shared_ptr<Color[]> colors_;
  ChangeFn change_fn_;
};

}  // namespace pretty_theme
