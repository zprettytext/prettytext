#ifndef PRETTYTEXT_MARKDOWN_CONTEXT_H
#define PRETTYTEXT_MARKDOWN_CONTEXT_H

// Markdown renderer state.
//
// This is the renderer's own state only (factories, theme, text formats,
// layout output, image cache, the block model, and the host hooks). It no
// longer carries the Tinta app's UI state. Layout output lives in
// LayoutTypes.h; the block geometry/index in BlockLayout.h.

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <windows.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "PrettyUtils/PrettyUtilsDefine.h"
#include "markdown.h"        // qmd element tree / parser
#include "LayoutTypes.h"
#include "BlockLayout.h"

// The ported renderer files use qmd element types unqualified. Expose this
// using-declaration only while building PrettyUtils itself, so including
// MarkdownContext.h from client code does not pollute the global namespace.
#ifdef PRETTYTEXTUTILS_EXPORTS
using namespace qmd;
#endif

// Timing helper
using Clock = std::chrono::high_resolution_clock;
inline int64_t usElapsed(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               Clock::now() - start).count();
}

// Syntax highlighting token types (syntax.h)
enum class SyntaxTokenType {
    Plain, Keyword, String, Comment, Number, Function, TypeName, Operator, ControlFlow
};

// Timer IDs (for the host's SetTimer calls) and posted messages the host may
// use to drive chunked layout / async images.
#define TIMER_CURSOR_BLINK 3
#define TIMER_NOTIFICATION 4
#define TIMER_ZOOM_APPLY 5
#define TIMER_IMAGE_REFLOW 6
#define TIMER_SELECT_SCROLL 8
#define WM_APP_LAYOUT_CHUNK (WM_APP + 1)
#define WM_APP_IMAGE_READY (WM_APP + 2)

// ---------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------
struct D2DTheme {
    const wchar_t* name;
    const wchar_t* fontFamily;
    const wchar_t* headingFontFamily; // null/empty inherits fontFamily
    const wchar_t* codeFontFamily;
    bool isDark;
    D2D1_COLOR_F background;
    D2D1_COLOR_F text;
    D2D1_COLOR_F heading;
    D2D1_COLOR_F link;
    D2D1_COLOR_F code;
    D2D1_COLOR_F codeBackground;
    D2D1_COLOR_F blockquoteBorder;
    D2D1_COLOR_F accent;
    // Syntax highlighting
    D2D1_COLOR_F syntaxKeyword;
    D2D1_COLOR_F syntaxString;
    D2D1_COLOR_F syntaxComment;
    D2D1_COLOR_F syntaxNumber;
    D2D1_COLOR_F syntaxFunction;
    D2D1_COLOR_F syntaxType;
    D2D1_COLOR_F syntaxControlFlow;
    // Optional themes.ini overrides
    std::optional<D2D1_COLOR_F> inlineCode = std::nullopt;
    std::optional<D2D1_COLOR_F> inlineCodeBackground = std::nullopt;
    std::optional<D2D1_COLOR_F> headingColors[6]{};
    std::optional<D2D1_COLOR_F> highlightBackground = std::nullopt;
    std::optional<D2D1_COLOR_F> highlightText = std::nullopt;
    // Table grid and horizontal rules. Unset inherits blockquoteBorder, which is
    // what the themes not overriding it have always used.
    std::optional<D2D1_COLOR_F> separator = std::nullopt;
};

inline D2D1_COLOR_F themeInlineCodeColor(const D2DTheme& theme) {
    return theme.inlineCode.value_or(theme.code);
}
inline D2D1_COLOR_F themeInlineCodeBackground(const D2DTheme& theme) {
    return theme.inlineCodeBackground.value_or(theme.codeBackground);
}
inline D2D1_COLOR_F themeHeadingColor(const D2DTheme& theme, int level) {
    return level >= 1 && level <= 6
               ? theme.headingColors[level - 1].value_or(theme.heading)
               : theme.heading;
}
inline D2D1_COLOR_F themeSeparatorColor(const D2DTheme& theme) {
    return theme.separator.value_or(theme.blockquoteBorder);
}
inline D2D1_COLOR_F themeHighlightBackground(const D2DTheme& theme) {
    return theme.highlightBackground.value_or(
        theme.isDark ? D2D1::ColorF(0.98f, 0.80f, 0.25f, 0.28f)
                     : D2D1::ColorF(1.00f, 0.88f, 0.20f, 0.45f));
}
inline D2D1_COLOR_F hexColor(uint32_t hex, float alpha = 1.0f) {
    return D2D1::ColorF(((hex >> 16) & 0xFF) / 255.0f,
                        ((hex >> 8) & 0xFF) / 255.0f,
                        (hex & 0xFF) / 255.0f, alpha);
}
inline const wchar_t* themeHeadingFont(const D2DTheme& t) {
    return (t.headingFontFamily && t.headingFontFamily[0]) ? t.headingFontFamily
                                                           : t.fontFamily;
}

// A user theme loaded from themes.ini. Owns its strings so D2DTheme's
// const wchar_t* members stay valid.
struct CustomTheme {
    std::wstring name, fontFamily, headingFontFamily, codeFontFamily;
    D2DTheme theme;
};

extern const D2DTheme THEMES[];
int themeCount();
const D2DTheme& themeAt(int index);   // out-of-range clamps to theme 0

// Theme a fresh context starts with: the built-in "VS Code Dark" entry
// (appended after the original ten themes). Must match themes.cpp.
inline constexpr int kDefaultThemeIndex = 10;
void loadCustomThemes();
int saveCustomTheme(const D2DTheme& t, const std::wstring& name,
                    const std::wstring& fontFamily,
                    const std::wstring& codeFontFamily,
                    const std::wstring& headingFontFamily = L"");

// ---------------------------------------------------------------------------
// Renderer state
// ---------------------------------------------------------------------------
struct PRETTYTEXT_CLASS MarkdownContext {
    // --- Host window / viewport -------------------------------------------
    HWND hwnd = nullptr;            // host window (async image posts)
    int width = 1024;               // viewport width  (layout column basis)
    int height = 768;               // viewport height

    // --- Async lifetime + notification hooks (remote images) ---------------
    // The flag is captured weakly by download callbacks so they cannot touch a
    // destroyed context; onContentChanged is called on the UI thread when
    // async content is ready and a reflow is wanted.
    std::shared_ptr<bool> aliveFlag = std::make_shared<bool>(true);
    std::function<void()> onContentChanged;
    // Host-provided remote-image downloader: onDone(ok, localPath) on the UI
    // thread; the host deletes the temp file once onDone returns. Null
    // disables http/https images.
    std::function<void(const std::string& url,
                       std::function<void(bool ok, const std::wstring& localPath)> onDone)>
        downloadImage;

    // --- Direct2D (borrowed from the host) ---------------------------------
    ID2D1Factory* d2dFactory = nullptr;
    ID2D1RenderTarget* renderTarget = nullptr;  // set by the host before layout
    ID2D1DeviceContext* deviceContext = nullptr; // color-emoji draws
    ID2D1SolidColorBrush* brush = nullptr;       // draw loop brush
    ID2D1DeviceContext* brushTarget = nullptr;   // target `brush` was created from
    ID2D1StrokeStyle* dashedStrokeStyle = nullptr;
    bool dashedStrokeProbed = false;     // the block list was scanned for dashed connectors

    // --- Imaging (borrowed) ------------------------------------------------
    IWICImagingFactory* wicFactory = nullptr;
    std::unordered_map<std::string, ImageEntry> imageCache;
    size_t imageCacheBytes = 0;
    unsigned long long imageCacheUseClock = 0;
    static constexpr size_t IMAGE_CACHE_BUDGET = 64ull * 1024ull * 1024ull;
    static constexpr size_t IMAGE_CACHE_MAX_ENTRIES = 256;
    std::vector<LayoutBitmap> layoutBitmaps;

    void touchImageCacheEntry(ImageEntry& entry) {
        entry.lastUsed = ++imageCacheUseClock;
    }
    void storeImageCacheEntry(const std::string& key, ImageEntry entry);

    // --- DirectWrite (borrowed) --------------------------------------------
    IDWriteFactory* dwriteFactory = nullptr;
    IDWriteFontFallback* fontFallback = nullptr;   // emoji/CJK
    IDWriteTextAnalyzer* textAnalyzer = nullptr;   // UAX#14 line breaks
    IDWriteTextFormat* textFormat = nullptr;
    IDWriteTextFormat* supSubFormat = nullptr;     // ^sup^/~sub~
    IDWriteTextFormat* headingFormat = nullptr;
    IDWriteTextFormat* codeFormat = nullptr;
    IDWriteTextFormat* boldFormat = nullptr;
    IDWriteTextFormat* italicFormat = nullptr;
    IDWriteTextFormat* boldItalicFormat = nullptr;
    IDWriteTextFormat* codeBoldFormat = nullptr;
    IDWriteTextFormat* codeItalicFormat = nullptr;
    IDWriteTextFormat* codeBoldItalicFormat = nullptr;
    IDWriteTextFormat* headingFormats[6] = {};
    IDWriteTypography* bodyTypography = nullptr;
    IDWriteTypography* codeTypography = nullptr;

    // --- Document ----------------------------------------------------------
    qmd::MarkdownParser parser;
    qmd::ElementPtr root;
    std::string currentFile;
    bool focusMermaidOnNextLayout = false;
    size_t parseTimeUs = 0;
    float contentHeight = 0;
    float contentWidth = 0;

    // --- View state --------------------------------------------------------
    float scrollY = 0;
    float scrollX = 0;
    float targetScrollY = 0;
    float targetScrollX = 0;
    float contentScale = 1.0f;   // DPI scale
    float zoomFactor = 1.0f;     // user zoom
    float appliedZoomFactor = 1.0f;
    bool darkMode = true;
    bool zenMode = false;
    bool editMode = false;        // in-place editing / table edit cells
    bool peekFrameless = false;   // plain-text link-peek drops code chrome
    int currentThemeIndex = kDefaultThemeIndex;
    D2DTheme theme = THEMES[kDefaultThemeIndex];

    // Reading column as a percentage of the window width (100 = full)
    int readingWidthPct = 100;
    int zenWidthPct = 60;
    bool headingRules = true;    // rule under h1/h2

    // --- Selection (offsets into docText) ----------------------------------
    bool selecting = false;
    size_t selAnchor = 0;
    size_t selFocus = 0;
    bool hasSelection = false;
    // Selection highlight color, set by the host to match the source editor.
    D2D1_COLOR_F selectionColor = {0.2f, 0.4f, 0.9f, 0.35f};
    D2D1_COLOR_F selectionTextColor = {1.0f, 1.0f, 1.0f, 1.0f};
    // Host-driven caret indicator (e.g. the source editor's caret mirrored
    // into the preview). SIZE_MAX hides it.
    size_t caretDocOffset = SIZE_MAX;
    bool   caretVisible = true;   // host toggles this to blink
    D2D1_COLOR_F caretColor = {1.0f, 1.0f, 1.0f, 0.85f};

    // Keyword-occurrence highlight: the current keyword text. Other matches
    // are found while drawing (no occurrence limit). The color is kept
    // distinct from the selection color.
    std::string keywordText;
    D2D1_COLOR_F keywordColor = {1.0f, 0.8f, 0.2f, 0.5f};
    float selAutoScrollVel = 0.0f;
    bool selShiftExtend = false;
    std::chrono::steady_clock::time_point lastClickTime;
    int clickCount = 0;
    int lastClickX = 0, lastClickY = 0;
    enum class SelectionMode { Normal, Word, Line } selectionMode = SelectionMode::Normal;
    size_t selAnchorRangeStart = 0, selAnchorRangeEnd = 0;

    // --- Document text + cached space widths -------------------------------
    std::string docText;          // global concatenation of the blocks' text (UTF-8)
    std::string source;           // the current UTF-8 markdown source (editing)
    float spaceWidthText = 0.0f;
    float spaceWidthBold = 0.0f;
    float spaceWidthItalic = 0.0f;
    float spaceWidthCode = 0.0f;

    // --- Layout output -----------------------------------------------------
    // The layout output (LayoutTypes.h) is written into these scratch lists
    // for the block being laid out, then moved into the Block (see render.cpp
    // moveScratchToBlock). They are empty between blocks.
    std::vector<LayoutTextRun> layoutTextRuns;
    std::vector<LayoutRect> layoutRects;
    std::vector<LayoutLine> layoutLines;
    std::vector<LayoutShape> layoutShapes;
    std::vector<LayoutConnector> layoutConnectors;
    std::vector<TextRect> textRects;
    std::vector<LineBucket> lineBuckets;
    std::vector<TaskRect> taskRects;
    std::vector<DetailsRect> detailsRects;
    std::vector<LinkRect> linkRects;
    std::vector<CodeBlockInfo> codeBlocks;
    std::vector<TableInfo> tableRects;
    std::vector<TableCellRect> tableCellRects;
    std::vector<unsigned> fitBlocks;
    unsigned layoutTableSeq = 0;
    unsigned layoutDiagramSeq = 0;

    // --- Block model -------------------------------------------------------
    std::vector<Block> blocks;       // document order
    BlockIndex blockIndex;           // height aggregate
    Block* currentBlock = nullptr;

    // --- Layout state ------------------------------------------------------
    float lastViewportWidth = -1.0f;
    bool layoutDirty = true;
    bool layoutComplete = true;
    size_t layoutNextBlock = 0;
    float layoutCursorY = 0.0f;
    float layoutIndent = 0.0f;
    float layoutMaxWidth = 0.0f;
    size_t layoutTimeUs = 0;
    std::unordered_map<std::string, bool> fileRefCache;

    // Scroll sync anchors: source byte offset -> rendered Y
    struct ScrollAnchor {
        size_t sourceOffset;
        float renderedY;
    };
    std::vector<ScrollAnchor> scrollAnchors;

    // Headings (TOC / anchor links)
    struct HeadingInfo {
        std::wstring text;
        int level;
        float y;                    // block-local; resolve with BlockIndex::prefixY
        std::string id;
        size_t blockSource = SIZE_MAX;   // source offset of the owning block
    };
    std::vector<HeadingInfo> headings;
    std::unordered_map<std::string, int> headingSlugCounts;

    // Contents ([TOC]): headings gathered from the tree before layout, so a TOC
    // block can render even though the headings below it are not laid out yet.
    struct TocEntry {
        std::wstring text;
        int level = 1;
        std::string id;
    };
    std::vector<TocEntry> tocEntries;
    std::unordered_map<std::string, float> footnoteAnchors;

    // --- Lifecycle (defined in MarkdownContext.cpp) ------------------------
    ~MarkdownContext();
    void clearLayoutCache();
    void releaseImageCache();
    void shutdown();
};

// DPI helper: scale a UI value by the content scale (not user zoom).
inline float dpi(const MarkdownContext& ctx, float value) {
    return value * ctx.contentScale;
}

// Effective document viewport width for layout. The embedded renderer has no
// side panels, so this is just the host viewport width.
inline float documentViewportWidth(const MarkdownContext& ctx) {
    return static_cast<float>(ctx.width);
}

#endif // PRETTYTEXT_MARKDOWN_CONTEXT_H
