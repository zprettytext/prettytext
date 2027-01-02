#pragma once

#include <cstdint>
#include <memory>
#include <string>

// Theme data model shared by the editor, the markdown renderer and the native
// chrome. Colours are resolved into a flat table indexed by ColorId so the
// consumers can look them up in O(1) on hot paths.
namespace pretty_theme {

// Metadata of a theme file, filled by ThemeLoader::ReadMeta.
struct ThemeInfo
{
    std::string id;
    std::string name;
    bool is_dark = false;
};

// Size of a resolved colour table. Only the named ColorId entries are used
// today; the tail is reserved so new tokens can be added without changing the
// table size or the binary layout of Style.
constexpr int kColorTableSize = 128;
// A foreground colour's background colour lives this many slots later.
constexpr int kBackgroundOffset = 100;

// Named colour tokens. Values are the index into Style::colors.
//
// Foreground colours that have a matching background colour live at the front
// of the list; their backgrounds live kBackgroundOffset slots later, at the
// back (see HasBackground / BackgroundOf).
enum class ColorId : uint16_t {
    // Editor text, decorations and syntax.
    EditorFront = 0,
    EditorSelectionFront,
    EditorHighlightFront,
    EditorLineNumber,
    EditorLineNumberActive,
    EditorCurrentLine,
    EditorIndentGuide,
    EditorWhitespace,
    EditorCursor,
    EditorSearchPath,
    EditorSearchLabel,
    EditorBracketMatch,
    EditorKeyword,
    EditorString,
    EditorNumber,
    EditorComment,
    EditorVariable,
    EditorVariableKnown,
    EditorFunction,
    EditorFunctionDef,
    EditorFunctionDec,
    EditorFunctionCall,
    EditorType,
    EditorPreprocessor,
    EditorOperator,
    EditorPunctuation,
    EditorConstant,
    EditorAttribute,

    // Shared / base palette.
    WindowBack,
    PanelBack,
    PanelHover,
    PanelActive,
    Border,
    BorderHover,
    Text,
    TextSecondary,
    TextDisabled,
    Accent,
    AccentHover,
    TextOnAccent,
    FocusBorder,
    Error,
    Warning,
    Success,

    // Native chrome (mapped onto cycfi::elements::theme).
    ChromePanel,
    ChromeFrame,
    ChromeFrameHilite,
    ChromeIndicator,
    ChromeIndicatorBright,
    ChromeIndicatorHilite,
    ChromeIcon,
    ChromeLabel,
    ChromeScrollbar,
    ChromeTextBoxBack,

    // Markdown-only tokens. Markdown syntax highlighting reuses the Editor*
    // syntax tokens above, so only the markdown-specific roles are named here.
    MarkdownBack,
    MarkdownFront,
    MarkdownHeading,
    MarkdownLink,
    MarkdownCode,
    MarkdownCodeBack,
    MarkdownQuote,
    MarkdownBorder,
    MarkdownListMarker,
    MarkdownHorizontalRule,

    // Background colours: foreground + kBackgroundOffset.
    EditorBack = kBackgroundOffset,
    EditorSelectionBack,
    EditorHighlightBack,

    Count,
};

// Whether `c` has a background colour (foreground + kBackgroundOffset still
// fits inside the colour table).
inline bool HasBackground(ColorId c)
{
    return static_cast<int>(c) + kBackgroundOffset < kColorTableSize;
}

// The background colour of `c`; only meaningful when HasBackground(c) holds.
inline ColorId BackgroundOf(ColorId c)
{
    return static_cast<ColorId>(static_cast<int>(c) + kBackgroundOffset);
}

// Packed as bytes r, g, b, a (little-endian uint32 => 0xAABBGGRR). This matches
// Windows COLORREF (0x00BBGGRR), so COLORREF + alpha is a straight OR.
// Straight (non-premultiplied) alpha.
using Color = uint32_t;

inline constexpr Color MakeColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8)
           | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(a) << 24);
}
inline constexpr uint8_t ColorR(Color c)
{
    return static_cast<uint8_t>(c);
}
inline constexpr uint8_t ColorG(Color c)
{
    return static_cast<uint8_t>(c >> 8);
}
inline constexpr uint8_t ColorB(Color c)
{
    return static_cast<uint8_t>(c >> 16);
}
inline constexpr uint8_t ColorA(Color c)
{
    return static_cast<uint8_t>(c >> 24);
}

// One font role. `size` is in DIP (device independent pixels).
struct Font
{
    std::string family;
    float size = 0.0f;
    int weight = 400;
    bool italic = false;
};

// UI metrics, all in DIP.
struct Metrics
{
    float cornerRadius             = 4.0f;
    float borderWidth              = 1.0f;
    float controlHeight            = 30.0f;
    float spacing                  = 8.0f;
    float padding                  = 8.0f;
    float scrollbarWidth           = 12.0f;
    float frameCornerRadius        = 4.0f;
    float disabledOpacity          = 0.4f;
    float elementBackgroundOpacity = 1.0f;
};

// Base style: everything every consumer needs (colours, base text font, metrics).
struct Style
{
    // Shared colour table (kColorTableSize entries). ThemeManager owns the
    // canonical table; styles that don't override colours point at the same one.
    std::shared_ptr<Color[]> colors;
    Font text;
    Metrics metrics;
    bool isDark = false;

    // Virtual so the owner can delete through Style*.
    // The special members are defaulted explicitly so declaring the destructor
    // does not suppress move semantics.
    Style()                         = default;
    Style(const Style &)            = default;
    Style(Style &&)                 = default;
    Style &operator=(const Style &) = default;
    Style &operator=(Style &&)      = default;
    virtual ~Style()                = default;

    Color Get(ColorId id) const { return colors ? colors[static_cast<int>(id)] : 0; }
};

} // namespace pretty_theme
