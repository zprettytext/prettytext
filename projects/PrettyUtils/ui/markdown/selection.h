#ifndef TINTA_SELECTION_H
#define TINTA_SELECTION_H

#include "MarkdownContext.h"

#include <vector>

// Offset-based text selection (#83). The selection is a pair of character
// positions into ctx.docText (selAnchor / selFocus); highlight rectangles
// and the copied text both derive from that range, so what is highlighted,
// what was aimed at, and what lands on the clipboard always agree. Caret
// positions snap to glyph clusters via each run's IDWriteTextLayout
// (LayoutTextRun, reachable from a TextRect through runIndex).

// Document-space point -> caret offset. Points that miss text vertically
// resolve against the nearest line; horizontally they snap to the nearest
// run's edge, so a drag can start on padding or margins.
size_t selectionOffsetAtPoint(const MarkdownContext& ctx, float docX, float docY);

// Word around an offset (double-click). Boundaries follow isWordBoundary
// over docText; a boundary character selects just itself.
void selectionWordRange(const MarkdownContext& ctx, size_t offset, size_t& start, size_t& end);

// Visual line (layout line bucket) containing an offset (triple-click).
bool selectionLineRange(const MarkdownContext& ctx, size_t offset, size_t& start, size_t& end);

// Highlight bars for one block's LOCAL byte range [lo0, hi0), merged per
// visual line, in document coordinates (baseY is the block's top). Used by the
// selection highlight and the keyword highlight.
void selectionBlockBars(const Block& block, float baseY, size_t lo0, size_t hi0,
                        std::vector<D2D1_RECT_F>& out);

// Exact text-run highlight rectangles for [start, end), document coordinates.
// Each rectangle covers only the selected glyph range; table-cell padding and
// gaps between cells are not included.
void selectionHighlightRects(const MarkdownContext& ctx, size_t start, size_t end,
                             std::vector<D2D1_RECT_F>& out);

// Exactly docText[start, end) (UTF-8) — docText carries newlines between
// layout lines and blocks, so this pastes as sensible plain text.
std::string selectionTextForRange(const MarkdownContext& ctx, size_t start, size_t end);

void clearSelection(MarkdownContext& ctx);

#endif // TINTA_SELECTION_H
