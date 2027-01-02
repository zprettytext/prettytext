#ifndef PRETTYTEXT_MARKDOWN_API_H
#define PRETTYTEXT_MARKDOWN_API_H

#include "MarkdownContext.h"
#include "PrettyUtils/PrettyUtilsDefine.h"

// ---------------------------------------------------------------------------
// Public facade for the native markdown renderer (PrettyUtils module).
//
// The context borrows its D2D/DWrite/WIC factories from the host (e.g.
// PrettyUtils' DirectDeviceFactory), so MarkdownShutdown does NOT release
// the factory pointers — only the resources this module creates (text
// formats, typography, font fallback, layout cache, image cache).
// ---------------------------------------------------------------------------

// Bind borrowed factories and build text formats for the current theme.
// Image bitmaps are created lazily at draw time, so no D2D device is
// needed here (layout only decodes dimensions + pixels).
PRETTYTEXT_CLASS bool MarkdownInitContext(MarkdownContext& ctx,
                                           ID2D1Factory* d2dFactory,
                                           IDWriteFactory* dwriteFactory,
                                           IWICImagingFactory* wicFactory);

// Recreate every document text format after a theme/font/zoom change.
PRETTYTEXT_CLASS void MarkdownUpdateTextFormats(MarkdownContext& ctx);

// Parse `source` (UTF-8 markdown) and lay out the first screen synchronously
// (viewport-first). If MarkdownContext::layoutComplete is still false, the
// caller must pump MarkdownLayoutContinue until it returns true.
PRETTYTEXT_CLASS bool MarkdownSetSource(MarkdownContext& ctx,
                                        const std::string& source,
                                        const std::string& path,
                                        int viewportWidth,
                                        int viewportHeight);

// Document-space point -> caret offset (mouse hit-testing).
PRETTYTEXT_CLASS size_t MarkdownOffsetAtPoint(MarkdownContext& ctx,
                                              float docX, float docY);

// Word range around an offset (double-click selection).
PRETTYTEXT_CLASS void MarkdownWordRange(MarkdownContext& ctx, size_t offset,
                                        size_t& start, size_t& end);

// Visual line range containing an offset (triple-click selection).
PRETTYTEXT_CLASS bool MarkdownLineRange(MarkdownContext& ctx, size_t offset,
                                        size_t& start, size_t& end);

// Selected plain text for [start, end) (UTF-8).
PRETTYTEXT_CLASS std::string MarkdownSelectionText(MarkdownContext& ctx,
                                                    size_t start, size_t end);

// Reset the selection state.
PRETTYTEXT_CLASS void MarkdownClearSelection(MarkdownContext& ctx);

// Selection highlight color (RGBA, 0..1). The host sets it so the preview's
// selection matches the source editor's instead of the markdown theme.
PRETTYTEXT_CLASS void MarkdownSetSelectionColor(MarkdownContext& ctx,
    float r, float g, float b, float a);

// Foreground color used for the selected glyphs (RGBA, 0..1).
PRETTYTEXT_CLASS void MarkdownSetSelectionTextColor(MarkdownContext& ctx,
    float r, float g, float b, float a);

// Host-driven caret indicator: a thin bar drawn at the rendered position of
// `docOffset`. Pass SIZE_MAX to hide it. Used to mirror the source editor's
// caret into the preview when the preview itself takes keyboard input.
PRETTYTEXT_CLASS void MarkdownSetCaret(MarkdownContext& ctx, size_t docOffset);

// Caret indicator color (RGBA, 0..1).
PRETTYTEXT_CLASS void MarkdownSetCaretColor(MarkdownContext& ctx,
    float r, float g, float b, float a);

// Highlight all other occurrences of the selected text. [selStart, selEnd) is
// the current selection in docText bytes; only a non-empty, single-line,
// reasonably short selection is used as the keyword. Pass an empty range to
// clear. The highlight bars are precomputed here.
PRETTYTEXT_CLASS void MarkdownUpdateKeywordHighlight(MarkdownContext& ctx,
    size_t selStart, size_t selEnd);

// Keyword highlight background color (RGBA, 0..1).
PRETTYTEXT_CLASS void MarkdownSetKeywordColor(MarkdownContext& ctx,
    float r, float g, float b, float a);

// If (docX, docY) hits a <details> summary row, toggle its expanded state.
// Returns an opaque handle to the Details element (nullptr if no hit) and
// writes the summary's document-space top before the toggle to *oldTop. The
// caller re-lays out, then may call MarkdownDetailsTop to anchor the scroll.
PRETTYTEXT_CLASS void* MarkdownToggleDetailsAtPoint(MarkdownContext& ctx,
                                                     float docX, float docY,
                                                     float* oldTop);

// Document-space top of the summary identified by `handle`, or -1 when it is
// not present (e.g. outside the currently laid-out region).
PRETTYTEXT_CLASS float MarkdownDetailsTop(MarkdownContext& ctx, void* handle);

// True when (docX, docY) is over a clickable element: a <details> disclosure
// button or a link. Hosts use it to choose the hand cursor.
PRETTYTEXT_CLASS bool MarkdownInteractiveAtPoint(MarkdownContext& ctx,
                                                 float docX, float docY);

// Target URL of the link at (docX, docY), or an empty string when there is
// none. The host decides how to open it (browser vs. in-app file).
PRETTYTEXT_CLASS std::string MarkdownLinkAtPoint(MarkdownContext& ctx,
                                                 float docX, float docY);

// Document Y of the heading whose anchor id is `id` (a link target like
// "#section"), or -1 when unknown. Hosts scroll to it for in-document links.
PRETTYTEXT_CLASS float MarkdownAnchorY(MarkdownContext& ctx,
                                       const std::string& id);

// Source byte offset in ctx.source for the character at a document point, or
// SIZE_MAX when the point maps to nothing. This is the foundation for editing
// (mapping a click/caret back onto the markdown source).
PRETTYTEXT_CLASS size_t MarkdownSourceOffsetAtPoint(MarkdownContext& ctx,
                                                    float docX, float docY);

// Map a source byte range to the rendered (docText) byte range. Source offsets
// that fall between mapped runs clamp to the nearest run; generated text
// (bullets, etc., sourceStart == SIZE_MAX) is skipped. Returns false when
// nothing maps.
PRETTYTEXT_CLASS bool MarkdownDocRangeForSource(MarkdownContext& ctx,
    size_t sourceStart, size_t sourceEnd, size_t& docStart, size_t& docEnd);

// Map a rendered (docText) byte range back to the source byte range — the
// inverse of MarkdownDocRangeForSource, consulting source-mapped runs and
// text rects. Returns false when nothing maps.
PRETTYTEXT_CLASS bool MarkdownSourceRangeForDoc(MarkdownContext& ctx,
    size_t docStart, size_t docEnd, size_t& sourceStart, size_t& sourceEnd);

// Source byte offset for a single rendered offset (collapsed caret), clamped
// to the nearest mapped run. SIZE_MAX when nothing maps.
PRETTYTEXT_CLASS size_t MarkdownSourceOffsetForDoc(MarkdownContext& ctx,
    size_t docOffset);

// Document-space Y of the rendered text block at docText byte offset.
PRETTYTEXT_CLASS float MarkdownDocOffsetY(MarkdownContext& ctx, size_t docOffset);

// Document-space rect of the FIRST rendered line covering the docText byte
// range [docStart, docEnd). Hosts use it to anchor floating UI (e.g. an
// editing toolbar) onto the selection. Returns false when nothing maps.
PRETTYTEXT_CLASS bool MarkdownDocRangeRect(MarkdownContext& ctx,
    size_t docStart, size_t docEnd,
    float& left, float& top, float& right, float& bottom);

// Source byte offset of the topmost mapped run at document Y (scroll sync),
// or SIZE_MAX when unknown.
PRETTYTEXT_CLASS size_t MarkdownSourceOffsetAtY(MarkdownContext& ctx, float docY);

// Re-run the layout for a new viewport size WITHOUT re-parsing the source
// (viewport-first, same as MarkdownSetSource). The caller must pump
// MarkdownLayoutContinue when layoutComplete is false.
PRETTYTEXT_CLASS void MarkdownRelayout(MarkdownContext& ctx,
                                        int viewportWidth,
                                        int viewportHeight);

// Update the document from a new source (edit): re-parse and REUSE the
// geometry of unchanged blocks; only changed/new blocks are laid out.
PRETTYTEXT_CLASS void MarkdownUpdateSource(MarkdownContext& ctx,
                                            const std::string& source);

// Continue an incomplete layout for at most budgetUs microseconds.
// Returns true when the layout is complete.
PRETTYTEXT_CLASS bool MarkdownLayoutContinue(MarkdownContext& ctx,
                                             int64_t budgetUs);

// Re-layout for a new viewport size and COMPLETE it synchronously (no
// chunked continuation). Use when the final content height is needed at once
// so the scrollbar does not jump while chunks fill in (e.g. a <details>
// toggle).
PRETTYTEXT_CLASS void MarkdownRelayoutFull(MarkdownContext& ctx,
                                            int viewportWidth,
                                            int viewportHeight);

// Number of themes (built-in + any loaded from themes.ini).
PRETTYTEXT_CLASS int MarkdownThemeCount();

// Display name of theme `index` as UTF-8 (for menus/labels).
// Out-of-range indices clamp to theme 0.
PRETTYTEXT_CLASS std::string MarkdownThemeName(int index);

// Index of the theme currently applied to `ctx`.
PRETTYTEXT_CLASS int MarkdownThemeIndex(const MarkdownContext& ctx);

// Apply theme `index` (clamped): sets ctx.theme, rebuilds the text formats for
// its fonts, drops the retained layout cache and marks the document dirty so
// the host can re-lay-out (e.g. MarkdownRelayoutFull).
PRETTYTEXT_CLASS void MarkdownSetThemeIndex(MarkdownContext& ctx, int index);

// Release everything this module owns, leaving the borrowed factories intact.
PRETTYTEXT_CLASS void MarkdownShutdown(MarkdownContext& ctx);

#endif // PRETTYTEXT_MARKDOWN_API_H
