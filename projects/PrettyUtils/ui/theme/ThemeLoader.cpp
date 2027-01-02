#include "ThemeLoader.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <iterator>

namespace pretty_theme {
namespace {

using json = nlohmann::ordered_json;

struct ColorKey {
  const char* name;
  ColorId id;
};

// String key -> ColorId. Several aliases map to the same token so themes can use
// either the editor-oriented or the syntax-oriented spelling.
constexpr ColorKey kColorKeys[] = {
    {"WindowBack", ColorId::WindowBack},
    {"PanelBack", ColorId::PanelBack},
    {"PanelHover", ColorId::PanelHover},
    {"PanelActive", ColorId::PanelActive},
    {"Border", ColorId::Border},
    {"BorderHover", ColorId::BorderHover},
    {"Text", ColorId::Text},
    {"TextSecondary", ColorId::TextSecondary},
    {"TextDisabled", ColorId::TextDisabled},
    {"Accent", ColorId::Accent},
    {"AccentHover", ColorId::AccentHover},
    {"TextOnAccent", ColorId::TextOnAccent},
    {"EditorSelectionBack", ColorId::EditorSelectionBack},
    {"EditorSelectionFront", ColorId::EditorSelectionFront},
    {"EditorHighlightBack", ColorId::EditorHighlightBack},
    {"EditorHighlightFront", ColorId::EditorHighlightFront},
    {"FocusBorder", ColorId::FocusBorder},
    {"Error", ColorId::Error},
    {"Warning", ColorId::Warning},
    {"Success", ColorId::Success},

    {"ChromePanel", ColorId::ChromePanel},
    {"ChromeFrame", ColorId::ChromeFrame},
    {"ChromeFrameHilite", ColorId::ChromeFrameHilite},
    {"ChromeIndicator", ColorId::ChromeIndicator},
    {"ChromeIndicatorBright", ColorId::ChromeIndicatorBright},
    {"ChromeIndicatorHilite", ColorId::ChromeIndicatorHilite},
    {"ChromeIcon", ColorId::ChromeIcon},
    {"ChromeLabel", ColorId::ChromeLabel},
    {"ChromeScrollbar", ColorId::ChromeScrollbar},
    {"ChromeTextBoxBack", ColorId::ChromeTextBoxBack},

    {"EditorBack", ColorId::EditorBack},
    {"EditorFront", ColorId::EditorFront},
    {"EditorLineNumber", ColorId::EditorLineNumber},
    {"EditorLineNumberActive", ColorId::EditorLineNumberActive},
    {"EditorCurrentLine", ColorId::EditorCurrentLine},
    {"EditorIndentGuide", ColorId::EditorIndentGuide},
    {"EditorWhitespace", ColorId::EditorWhitespace},
    {"EditorCursor", ColorId::EditorCursor},
    {"EditorSearchPath", ColorId::EditorSearchPath},
    {"EditorSearchLabel", ColorId::EditorSearchLabel},
    {"EditorBracketMatch", ColorId::EditorBracketMatch},
    {"EditorKeyword", ColorId::EditorKeyword},
    {"SyntaxKeyword", ColorId::EditorKeyword},
    {"EditorString", ColorId::EditorString},
    {"SyntaxString", ColorId::EditorString},
    {"EditorNumber", ColorId::EditorNumber},
    {"SyntaxNumber", ColorId::EditorNumber},
    {"EditorComment", ColorId::EditorComment},
    {"SyntaxComment", ColorId::EditorComment},
    {"EditorVariable", ColorId::EditorVariable},
    {"SyntaxVariable", ColorId::EditorVariable},
    {"EditorVariableKnown", ColorId::EditorVariableKnown},
    {"EditorFunction", ColorId::EditorFunction},
    {"SyntaxFunction", ColorId::EditorFunction},
    {"EditorFunctionDef", ColorId::EditorFunctionDef},
    {"EditorFunctionDec", ColorId::EditorFunctionDec},
    {"EditorFunctionCall", ColorId::EditorFunctionCall},
    {"EditorType", ColorId::EditorType},
    {"SyntaxType", ColorId::EditorType},
    {"EditorPreprocessor", ColorId::EditorPreprocessor},
    {"SyntaxPreprocessor", ColorId::EditorPreprocessor},
    {"EditorOperator", ColorId::EditorOperator},
    {"SyntaxOperator", ColorId::EditorOperator},
    {"EditorPunctuation", ColorId::EditorPunctuation},
    {"EditorConstant", ColorId::EditorConstant},
    {"EditorAttribute", ColorId::EditorAttribute},

    {"MarkdownBack", ColorId::MarkdownBack},
    {"MarkdownFront", ColorId::MarkdownFront},
    {"MarkdownHeading", ColorId::MarkdownHeading},
    {"MarkdownLink", ColorId::MarkdownLink},
    {"MarkdownCode", ColorId::MarkdownCode},
    {"MarkdownCodeText", ColorId::MarkdownCode},
    {"MarkdownCodeBack", ColorId::MarkdownCodeBack},
    {"MarkdownQuote", ColorId::MarkdownQuote},
    {"MarkdownBorder", ColorId::MarkdownBorder},
    {"MarkdownListMarker", ColorId::MarkdownListMarker},
    {"MarkdownHorizontalRule", ColorId::MarkdownHorizontalRule},
};

bool LookupColorId(const std::string& key, ColorId& out) {
  for (const ColorKey& entry : kColorKeys) {
    if (key == entry.name) {
      out = entry.id;
      return true;
    }
  }
  return false;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Accepts #rgb, #rrggbb and #rrggbbaa; alpha defaults to opaque.
bool ParseColor(const std::string& text, Color& out) {
  if (text.empty() || text[0] != '#') return false;
  const std::string hex = text.substr(1);
  auto nibble = [&](size_t i, int& v) {
    const int d = HexDigit(hex[i]);
    if (d < 0) return false;
    v = d;
    return true;
  };

  int r = 0, g = 0, b = 0, a = 255;
  if (hex.size() == 3) {
    int rn, gn, bn;
    if (!nibble(0, rn) || !nibble(1, gn) || !nibble(2, bn)) return false;
    r = rn * 17; g = gn * 17; b = bn * 17;
  } else if (hex.size() == 6 || hex.size() == 8) {
    int hi, lo;
    if (!nibble(0, hi) || !nibble(1, lo)) return false; r = hi * 16 + lo;
    if (!nibble(2, hi) || !nibble(3, lo)) return false; g = hi * 16 + lo;
    if (!nibble(4, hi) || !nibble(5, lo)) return false; b = hi * 16 + lo;
    if (hex.size() == 8) {
      if (!nibble(6, hi) || !nibble(7, lo)) return false; a = hi * 16 + lo;
    }
  } else {
    return false;
  }

  out = MakeColor(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                  static_cast<uint8_t>(b), static_cast<uint8_t>(a));
  return true;
}

float GetFloat(const json& obj, const char* key, float fallback) {
  if (!obj.contains(key)) return fallback;
  const json& v = obj.at(key);
  if (v.is_number()) return v.get<float>();
  return fallback;
}

int GetInt(const json& obj, const char* key, int fallback) {
  if (!obj.contains(key)) return fallback;
  const json& v = obj.at(key);
  if (v.is_number()) return v.get<int>();
  return fallback;
}

bool GetString(const json& obj, const char* key, std::string& out) {
  if (!obj.contains(key)) return false;
  const json& v = obj.at(key);
  if (!v.is_string()) return false;
  out = v.get<std::string>();
  return true;
}

template <typename Fn>
void ForEachColor(const json& obj, Fn&& fn) {
  if (!obj.is_object()) return;
  for (auto it = obj.begin(); it != obj.end(); ++it) {
    if (!it.value().is_string()) continue;
    ColorId id;
    if (!LookupColorId(it.key(), id)) continue;
    Color color = 0;
    if (!ParseColor(it.value().get<std::string>(), color)) continue;
    fn(id, color);
  }
}

// Parses a style word ("Normal", "Bold", "Italic", "Bold Italic", ...) into a
// CSS weight plus an italic flag. Case and spaces are ignored.
void ParseFontStyle(const std::string& style, int& weight, bool& italic) {
  std::string s;
  s.reserve(style.size());
  for (char c : style) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (c != ' ' && c != '\t') s.push_back(c);
  }
  italic = false;
  for (const std::string word : {"italic", "oblique"}) {
    const size_t pos = s.find(word);
    if (pos != std::string::npos) {
      italic = true;
      s.erase(pos, word.size());
    }
  }
  if (s == "thin" || s == "hairline") weight = 100;
  else if (s == "extralight" || s == "ultralight") weight = 200;
  else if (s == "light") weight = 300;
  else if (s == "medium") weight = 500;
  else if (s == "semibold" || s == "demibold") weight = 600;
  else if (s == "bold") weight = 700;
  else if (s == "extrabold" || s == "ultrabold") weight = 800;
  else if (s == "black" || s == "heavy") weight = 900;
  else weight = 400;
}

// Parses the single-line font form "family,size,style" (e.g.
// "Droid Sans Mono,8,Normal"). Fields may be omitted.
void ParseFont(const std::string& spec, std::optional<std::string>& family,
               std::optional<float>& size, std::optional<int>& weight,
               std::optional<bool>& italic) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (true) {
    const size_t comma = spec.find(',', start);
    if (comma == std::string::npos) {
      parts.push_back(spec.substr(start));
      break;
    }
    parts.push_back(spec.substr(start, comma - start));
    start = comma + 1;
  }
  if (!parts.empty() && !parts[0].empty()) family = parts[0];
  if (parts.size() > 1 && !parts[1].empty()) {
    char* end = nullptr;
    const float value = std::strtof(parts[1].c_str(), &end);
    if (end != parts[1].c_str()) size = value;
  }
  if (parts.size() > 2 && !parts[2].empty()) {
    int styleWeight = 400;
    bool styleItalic = false;
    ParseFontStyle(parts[2], styleWeight, styleItalic);
    weight = styleWeight;
    italic = styleItalic;
  }
}

}  // namespace

bool ThemeLoader::ReadMeta(const std::filesystem::path& path, ThemeInfo& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;

  json root;
  try {
    file >> root;
  } catch (const std::exception&) {
    return false;
  }
  if (!root.is_object()) return false;

  GetString(root, "id", out.id);
  GetString(root, "name", out.name);
  if (root.contains("isDark") && root.at("isDark").is_boolean()) {
    out.is_dark = root.at("isDark").get<bool>();
  }
  return true;
}

bool ThemeLoader::LoadFromFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  return LoadFromString(text);
}

bool ThemeLoader::LoadFromString(const std::string& jsonText) {
  json root;
  try {
    root = json::parse(jsonText);
  } catch (const std::exception&) {
    return false;
  }
  if (!root.is_object()) return false;

  GetString(root, "id", id_);
  GetString(root, "name", name_);
  GetString(root, "version", version_);
  schema_ = GetInt(root, "schema", 1);
  if (root.contains("isDark") && root.at("isDark").is_boolean()) {
    is_dark_ = root.at("isDark").get<bool>();
  }

  for (int i = 0; i < kColorTableSize; ++i) global_colors_[i] = 0;
  global_font_ = FontSpec{};
  global_metrics_ = Metrics{};
  apps_.clear();

  if (root.contains("global") && root.at("global").is_object()) {
    const json& g = root.at("global");
    if (g.contains("colors")) {
      ForEachColor(g.at("colors"), [this](ColorId id, Color color) {
        global_colors_[static_cast<int>(id)] = color;
      });
    }
    std::string fontSpec;
    if (GetString(g, "font", fontSpec)) {
      ParseFont(fontSpec, global_font_.family, global_font_.size, global_font_.weight,
                global_font_.italic);
    }
    if (g.contains("settings") && g.at("settings").is_object()) {
      const json& s = g.at("settings");
      global_metrics_.cornerRadius = GetFloat(s, "cornerRadius", global_metrics_.cornerRadius);
      global_metrics_.borderWidth = GetFloat(s, "borderWidth", global_metrics_.borderWidth);
      global_metrics_.controlHeight = GetFloat(s, "controlHeight", global_metrics_.controlHeight);
      global_metrics_.spacing = GetFloat(s, "spacing", global_metrics_.spacing);
      global_metrics_.padding = GetFloat(s, "padding", global_metrics_.padding);
      global_metrics_.scrollbarWidth = GetFloat(s, "scrollbarWidth", global_metrics_.scrollbarWidth);
      global_metrics_.frameCornerRadius =
          GetFloat(s, "frameCornerRadius", global_metrics_.frameCornerRadius);
      global_metrics_.disabledOpacity =
          GetFloat(s, "disabledOpacity", global_metrics_.disabledOpacity);
      global_metrics_.elementBackgroundOpacity =
          GetFloat(s, "elementBackgroundOpacity", global_metrics_.elementBackgroundOpacity);
    }
  }

  if (root.contains("apps") && root.at("apps").is_object()) {
    for (auto it = root.at("apps").begin(); it != root.at("apps").end(); ++it) {
      if (!it.value().is_object()) continue;
      const json& a = it.value();
      AppSpec spec;
      if (a.contains("fontScale") && a.at("fontScale").is_number()) {
        spec.font_scale = a.at("fontScale").get<float>();
      }
      if (a.contains("overrides") && a.at("overrides").is_object()) {
        const json& ov = a.at("overrides");
        if (ov.contains("colors")) {
          ForEachColor(ov.at("colors"), [&spec](ColorId id, Color color) {
            spec.color_overrides.emplace_back(id, color);
          });
        }
        std::string fontSpec;
        if (GetString(ov, "font", fontSpec)) {
          ParseFont(fontSpec, spec.font.family, spec.font.size, spec.font.weight, spec.font.italic);
        }
        if (ov.contains("settings") && ov.at("settings").is_object()) {
          const json& s = ov.at("settings");
          spec.metric_overrides.corner_radius = GetFloat(s, "cornerRadius", 0.0f);
          if (!s.contains("cornerRadius")) spec.metric_overrides.corner_radius.reset();
          spec.metric_overrides.border_width = GetFloat(s, "borderWidth", 0.0f);
          if (!s.contains("borderWidth")) spec.metric_overrides.border_width.reset();
          spec.metric_overrides.control_height = GetFloat(s, "controlHeight", 0.0f);
          if (!s.contains("controlHeight")) spec.metric_overrides.control_height.reset();
          spec.metric_overrides.spacing = GetFloat(s, "spacing", 0.0f);
          if (!s.contains("spacing")) spec.metric_overrides.spacing.reset();
          spec.metric_overrides.padding = GetFloat(s, "padding", 0.0f);
          if (!s.contains("padding")) spec.metric_overrides.padding.reset();
        }
      }

      apps_[it.key()] = std::move(spec);
    }
  }

  return true;
}

Style ThemeLoader::Resolve(const std::string& app_key) const {
  const AppSpec* app = nullptr;
  const auto it = apps_.find(app_key);
  if (it != apps_.end()) app = &it->second;
  Style style;
  FillBase(style, app);
  return style;
}

Style ThemeLoader::ResolveGlobal() const {
  Style style;
  FillBase(style, nullptr);
  return style;
}

std::vector<std::string> ThemeLoader::AppKeys() const {
  std::vector<std::string> keys;
  keys.reserve(apps_.size());
  for (const auto& entry : apps_) keys.push_back(entry.first);
  return keys;
}

bool ThemeLoader::HasColorOverrides(const std::string& app_key) const {
  const auto it = apps_.find(app_key);
  return it != apps_.end() && !it->second.color_overrides.empty();
}

void ThemeLoader::FillBase(Style& style, const AppSpec* app) const {
  style.isDark = is_dark_;

  // Colours: global, then the entries the app declared.
  if (!style.colors) style.colors = std::make_shared<Color[]>(kColorTableSize);
  for (int i = 0; i < kColorTableSize; ++i) style.colors[i] = global_colors_[i];
  if (app) {
    for (const auto& entry : app->color_overrides) {
      style.colors[static_cast<int>(entry.first)] = entry.second;
    }
  }

  // Metrics: global, then the app overrides.
  Metrics metrics = global_metrics_;
  if (app) {
    const MetricsOverride& ov = app->metric_overrides;
    if (ov.corner_radius) metrics.cornerRadius = *ov.corner_radius;
    if (ov.border_width) metrics.borderWidth = *ov.border_width;
    if (ov.control_height) metrics.controlHeight = *ov.control_height;
    if (ov.spacing) metrics.spacing = *ov.spacing;
    if (ov.padding) metrics.padding = *ov.padding;
    if (ov.scrollbar_width) metrics.scrollbarWidth = *ov.scrollbar_width;
    if (ov.frame_corner_radius) metrics.frameCornerRadius = *ov.frame_corner_radius;
    if (ov.disabled_opacity) metrics.disabledOpacity = *ov.disabled_opacity;
    if (ov.element_background_opacity) {
      metrics.elementBackgroundOpacity = *ov.element_background_opacity;
    }
  }
  style.metrics = metrics;

  // Base text font. Apps that need extra font roles own and set them themselves.
  style.text = ResolveFont(app);
}

Font ThemeLoader::ResolveFont(const AppSpec* app) const {
  const float scale = (app && app->font_scale) ? *app->font_scale : 1.0f;
  const float global_text_size = global_font_.size ? *global_font_.size : 14.0f;

  Font text;
  text.family = (app && app->font.family)
                    ? *app->font.family
                    : (global_font_.family ? *global_font_.family : "Segoe UI");
  text.size = (app && app->font.size) ? *app->font.size : global_text_size * scale;
  text.weight = (app && app->font.weight)
                    ? *app->font.weight
                    : (global_font_.weight ? *global_font_.weight : 400);
  text.italic = (app && app->font.italic)
                    ? *app->font.italic
                    : (global_font_.italic ? *global_font_.italic : false);
  return text;
}

}  // namespace pretty_theme
