#ifndef PRETTYTEXT_MARKDOWN_LAYOUT_TYPES_H
#define PRETTYTEXT_MARKDOWN_LAYOUT_TYPES_H

// Layout output types for the markdown renderer.
//
// These used to be nested inside MarkdownContext; they are lifted here so the
// block model (BlockLayout.h) can own them without depending on the whole
// context. All coordinates are RELATIVE TO THE OWNING BLOCK's top (the global
// position is block.docStart / blockIndex.prefixY + the local value).

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

#include "markdown.h"   // qmd::Element (DetailsRect)

// A laid-out run of text: DirectWrite's layout + where/color/doc-range.
struct LayoutTextRun {
    IDWriteTextLayout* layout = nullptr;
    D2D1_POINT_2F pos{};
    D2D1_RECT_F bounds{};
    D2D1_COLOR_F color{};
    size_t docStart = 0;    // UTF-8 byte offset into the block's text
    size_t docLength = 0;   // UTF-8 byte length
    bool selectable = false;
    // Source mapping (editing): the run's text in the original UTF-8 markdown.
    // SIZE_MAX when unknown (e.g. generated text such as list bullets).
    size_t sourceStart = SIZE_MAX;
    size_t sourceLength = 0;
    // UTF-16 layout index -> UTF-8 byte offset (relative to the run's text).
    // The DirectWrite layout is UTF-16; this maps hit-test positions back to
    // the UTF-8 docText coordinate and byte ranges to layout positions.
    std::vector<uint32_t> utf16ToUtf8;
};

struct LayoutRect {
    D2D1_RECT_F rect{};
    D2D1_COLOR_F color{};
};

struct LayoutLine {
    D2D1_POINT_2F p1{};
    D2D1_POINT_2F p2{};
    D2D1_COLOR_F color{};
    float stroke = 1.0f;
};

enum class LayoutShapeType {
    Rectangle,
    RoundedRectangle,
    Diamond,
    Stadium,
    Ellipse,
    Hexagon,
    // Arbitrary geometry built eagerly at layout time (pie slices, arrowheads,
    // crow's feet); `geometry` is local space with the origin at rect top-left.
    Path,
};

struct LayoutShape {
    LayoutShapeType type = LayoutShapeType::Rectangle;
    D2D1_RECT_F rect{};
    D2D1_COLOR_F fill{};
    D2D1_COLOR_F stroke{};
    float strokeWidth = 1.0f;
    float radius = 0.0f;
    ID2D1PathGeometry* geometry = nullptr;
};

struct LayoutConnector {
    std::vector<D2D1_POINT_2F> points;
    D2D1_RECT_F bounds{};
    D2D1_COLOR_F color{};
    float stroke = 1.0f;
    float arrowSize = 8.0f;
    bool directed = true;
    bool dashed = false;
};

// An image placed on the page. `src` is the cache key; the D2D bitmap is
// created lazily at draw time (see MarkdownContext::imageCache / ImageEntry).
struct LayoutBitmap {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    D2D1_RECT_F destRect{};
    std::string src;
};

// Selectable text bounds (block-local). runIndex points into block.textRuns.
struct TextRect {
    D2D1_RECT_F rect;
    size_t docStart = 0;
    size_t docLength = 0;
    size_t runIndex = (size_t)-1;
    // Source mapping for text with no covering run (e.g. code block lines):
    // the UTF-8 markdown bytes this rect came from. SIZE_MAX when unknown.
    size_t sourceStart = SIZE_MAX;
    size_t sourceLength = 0;
};

// A visual line for fast hit-testing/selection (block-local).
struct LineBucket {
    float top = 0;
    float bottom = 0;
    float minX = 0;
    float maxX = 0;
    std::vector<size_t> textRectIndices;
};

// Clickable task checkbox (block-local).
struct TaskRect {
    D2D1_RECT_F rect{};
    size_t markOffset = SIZE_MAX;
    bool checked = false;
};

// Clickable <details> summary row (block-local). `elem` is the parsed Details
// node; the renderer toggles elem->expanded and re-lays out that block.
struct DetailsRect {
    D2D1_RECT_F rect{};    // full summary row (for scroll anchoring)
    D2D1_RECT_F button{};  // the disclosure triangle's clickable square
    qmd::Element* elem = nullptr;
    bool expanded = false;
};

// A live/ghost file reference link (block-local).
struct LinkRect {
    D2D1_RECT_F bounds;
    std::string url;
};

// A code block (or diagram source) tracked for the copy button.
struct CodeBlockInfo {
    D2D1_RECT_F bounds;       // block-local
    std::wstring codeText;
    bool isDiagram = false;
    unsigned fitKey = 0;
    bool fitCandidate = false;
    bool fitActive = false;
};

// A table tracked for the copy-as-TSV button.
struct TableInfo {
    D2D1_RECT_F bounds{};     // block-local
    std::wstring tsv;         // cells joined by tabs, rows by newlines
    unsigned fitKey = 0;
    bool fitCandidate = false;
    bool fitActive = false;
    size_t sourceOffset = SIZE_MAX;
};

// An in-place editable table cell (edit mode only, block-local).
struct TableCellRect {
    size_t tableSrc = 0;
    int row = 0, col = 0;
    D2D1_RECT_F rect{};
};

// Image cache entry. Layout records dimensions + CPU pixels; the D2D bitmap
// is a device resource created at draw time (deferred loading).
struct ImageEntry {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    int width = 0;   // logical size used for layout
    int height = 0;
    bool failed = false;
    bool pending = false;  // remote download in flight
    size_t bytes = 0;
    unsigned long long lastUsed = 0;
    std::vector<uint8_t> pixels;   // premultiplied BGRA, until the bitmap exists
    UINT pixelWidth = 0;
    UINT pixelHeight = 0;
    float dpiX = 96.0f, dpiY = 96.0f;
};

#endif // PRETTYTEXT_MARKDOWN_LAYOUT_TYPES_H
