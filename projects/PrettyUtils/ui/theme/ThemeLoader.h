#pragma once

#include "ThemeTypes.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace pretty_theme {

// Parses a theme JSON file and resolves a Style for each app by merging
//   global  ->  apps.<key>
// Colour declarations use string keys that map onto ColorId. Colours are parsed
// straight into a flat table (indexed by ColorId) so resolution never touches a
// string container.
class ThemeLoader {
public:
  // Parses `path`. Returns false when the file cannot be read or parsed.
  bool LoadFromFile(const std::filesystem::path& path);
  // Parses theme JSON held in memory (e.g. an embedded resource).
  bool LoadFromString(const std::string& jsonText);

  // Resolved style for an app key (e.g. "editor", "markdown", "cmd"). Unknown
  // apps resolve from global only.
  Style Resolve(const std::string& app_key) const;

  // Global values only (no app overrides). Used by consumers that are not tied
  // to a single app, e.g. the native chrome.
  Style ResolveGlobal() const;

  // App keys declared by the theme, used to pre-resolve every app style.
  std::vector<std::string> AppKeys() const;

  // Whether the app redefines any colour. When false the resolved style can
  // share the theme's canonical colour table.
  bool HasColorOverrides(const std::string& app_key) const;

  // Reads only the metadata (id/name/isDark) without building colours or app
  // specs. Used when listing the theme directory.
  static bool ReadMeta(const std::filesystem::path& path, ThemeInfo& out);

  const std::string& id() const { return id_; }
  const std::string& name() const { return name_; }
  const std::string& version() const { return version_; }
  int schema() const { return schema_; }
  bool is_dark() const { return is_dark_; }

private:
  struct FontSpec {
    std::optional<std::string> family;
    std::optional<float> size;
    std::optional<int> weight;
    std::optional<bool> italic;
  };

  struct MetricsOverride {
    std::optional<float> corner_radius, border_width, control_height, spacing, padding;
    std::optional<float> scrollbar_width, frame_corner_radius;
    std::optional<float> disabled_opacity, element_background_opacity;
  };

  struct AppSpec {
    std::optional<float> font_scale;
    FontSpec font;  // base text font override
    // Only the colours the app redefines; applied in order so later entries win.
    std::vector<std::pair<ColorId, Color>> color_overrides;
    MetricsOverride metric_overrides;
  };

  void FillBase(Style& style, const AppSpec* app) const;
  Font ResolveFont(const AppSpec* app) const;

  std::string id_;
  std::string name_;
  std::string version_;
  int schema_ = 1;
  bool is_dark_ = false;

  Color global_colors_[kColorTableSize] = {};
  FontSpec global_font_;  // base text font
  Metrics global_metrics_;
  std::map<std::string, AppSpec> apps_;
};

}  // namespace pretty_theme
