#ifndef PRETTYTEXT_MARKDOWN_LAYOUT_INTERNAL_H
#define PRETTYTEXT_MARKDOWN_LAYOUT_INTERNAL_H

// Internal layout ABI + shared includes for the markdown layout translation
// units. Private to the module; NOT exported.
//
// TUs:
//   render_helpers.cpp  - layout primitives + UAX#14 line breaking
//   render_inline.cpp   - inline content, math, paragraph, heading
//   render_blocks.cpp   - fenced code, blockquote, list
//   render_blocks2.cpp  - tables, rules, front-matter, element dispatcher
//   render_core.cpp     - block-index machinery + document orchestration
//   render_diagrams.cpp - mermaid / mermaid-ext diagrams
//   render_images.cpp   - image loading / bitmap placement

#include "MarkdownContext.h"
#include "BlockLayout.h"
#include "LayoutTypes.h"
#include "document.h"
#include "frontmatter_ui.h"
#include "image_loader.h"
#include "inline_style.h"
#include "math_render.h"
#include "mermaid.h"
#include "mermaid_ext.h"
#include "syntax.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <d2d1.h>
#include <dwrite.h>

#pragma comment(lib, "urlmon.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "windowscodecs.lib")

// ---- Layout output types ---------------------------------------------------

struct LayoutInfo {
    IDWriteTextLayout* layout = nullptr;
    float width = 0.0f;
    float height = 0.0f;
    // UTF-16 layout index -> UTF-8 byte offset (relative to the run's text).
    std::vector<uint32_t> utf16ToUtf8;
};

struct LayoutSnapshot {
    size_t textRuns, rects, lines, shapes, connectors, bitmaps;
    size_t links, textRects, lineBuckets, docTextLen, tasks;
};

constexpr float kHugeWidth = 100000.0f;
constexpr float kLineBucketTolerance = 5.0f;
// Horizontal padding drawn around an inline `code` pill
constexpr float kCodeSpanPadding = 4.0f;

// ---- Shared primitives (render_helpers.cpp) --------------------------------

LayoutInfo createLayout(MarkdownContext& ctx, std::wstring_view wide, std::string_view utf8,
                        IDWriteTextFormat* format, float lineHeight, IDWriteTypography* typography);
LayoutInfo createWrappedLayout(MarkdownContext& ctx, std::wstring_view text,
                               IDWriteTextFormat* format, float width, float height);
void addTextRect(MarkdownContext& ctx, const D2D1_RECT_F& rect, size_t docStart, size_t docLength,
                 size_t runIndex = (size_t)-1);
void addTextRun(MarkdownContext& ctx, LayoutInfo&& info, const D2D1_POINT_2F& pos,
                const D2D1_RECT_F& bounds, D2D1_COLOR_F color,
                size_t docStart, size_t docLength, bool selectable,
                size_t sourceStart = SIZE_MAX, size_t sourceLength = 0);
float getSpaceWidth(MarkdownContext& ctx, IDWriteTextFormat* format);
LayoutSnapshot takeSnapshot(MarkdownContext& ctx);
void rollbackTo(MarkdownContext& ctx, const LayoutSnapshot& s);
void shiftLayoutItems(MarkdownContext& ctx, const LayoutSnapshot& from, float dx);
void analyzeBreakOpportunities(MarkdownContext& ctx, const std::wstring& text,
                               std::vector<bool>& canBreak);
bool fitBlockEnabled(const MarkdownContext& ctx, unsigned key);
uint64_t hashElement(const ElementPtr& e);

// ---- Block / inline layout (render_inline.cpp, render_blocks.cpp, blocks2) --

void layoutInlineContent(MarkdownContext& ctx, const std::vector<ElementPtr>& elements,
                         float startX, float& y, float maxWidth,
                         IDWriteTextFormat* baseFormat, D2D1_COLOR_F baseColor,
                         const std::string& baseLinkUrl = {}, float customLineHeight = 0.0f);
void layoutParagraph(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);
void layoutHeading(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);
void layoutCodeBlock(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);
void layoutBlockquote(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);
void layoutList(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);
void layoutElement(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);

// ---- Core orchestration (render_core.cpp) ----------------------------------
// Descriptions of the incremental/full layout entry points. (These used to
// live in a separate render.h, merged here now that render.cpp is gone.)

// Full synchronous layout of the whole document.
void layoutDocument(MarkdownContext& ctx);
// Lays out from the top through ~2 viewports, then returns so the first frame
// can present; the host continues with layoutDocumentContinue when needed.
void layoutDocumentViewportFirst(MarkdownContext& ctx);
// Continues an incomplete layout for at most budgetUs. Returns true when done.
bool layoutDocumentContinue(MarkdownContext& ctx, int64_t budgetUs);
// Synchronously finishes any incomplete/dirty layout.
void ensureLayoutComplete(MarkdownContext& ctx);
// Re-parse `source`, reusing the geometry of unchanged blocks (incremental).
void updateDocumentSource(MarkdownContext& ctx, const std::string& source);
// Re-layout a single top-level block and update the height index in O(log n).
void relayoutBlock(MarkdownContext& ctx, Block* block);

// Deferred image bitmaps (created at draw time with ctx.renderTarget set) and
// the UI-thread completion for WM_APP_IMAGE_READY.
void ensureImageBitmaps(MarkdownContext& ctx);
void completeAsyncImage(MarkdownContext& ctx, void* asyncResult);
void discardAsyncImage(void* asyncResult);

// Theme color for a diagram primitive's role (shared with the exporters).
D2D1_COLOR_F resolveDiagramRole(const MarkdownContext& ctx, const mermaidext::Prim& prim,
                                mermaidext::Role role);

// ---- Images (render_images.cpp) --------------------------------------------

// Result of a background image download+decode, handed to the UI thread via
// WM_APP_IMAGE_READY. Pixels are premultiplied BGRA.
struct AsyncImageResult {
    std::string src;
    DecodedImage image;
    bool ok = false;
};
void layoutImage(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth);

// ---- Diagrams (render_diagrams.cpp) ----------------------------------------

bool layoutMermaidDiagram(MarkdownContext& ctx, const std::string& source,
                          size_t sourceOffset, float& y, float indent, float maxWidth,
                          D2D1_RECT_F* renderedBounds = nullptr, float scaleMul = 1.0f);
bool layoutMermaidExtDiagram(MarkdownContext& ctx, mermaidext::Kind kind,
                             const std::string& source, size_t sourceOffset, float& y,
                             float indent, float maxWidth, D2D1_RECT_F* renderedBounds,
                             float scaleMul = 1.0f);
D2D1_COLOR_F resolveDiagramRoleImpl(const MarkdownContext& ctx,
                                    const mermaidext::Prim& prim, mermaidext::Role role);

#endif // PRETTYTEXT_MARKDOWN_LAYOUT_INTERNAL_H
