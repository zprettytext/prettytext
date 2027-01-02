#pragma once
// ---------------------------------------------------------------------------
// TreeCaption - shared caption drawing for the tree views.
//
// Tree captions used to be drawn with DWriteFontMgr::DrawSimpleText, whose
// primary face is the embedded *monospace* font; its space glyph is a full
// character cell, so tree captions showed much wider word gaps than the list
// rows (canvas text, Segoe UI). Tree captions now go through the canvas text
// renderer, which matches the rest of the UI.
// ---------------------------------------------------------------------------
#include <string>

namespace element_ui {

class TreeBaseItem;

// Draws `text` as a tree caption:
//   * left aligned at `captionLeft`, vertically centered in `row`;
//   * ellipsized at the row's right edge (no wrapping);
//   * caches the measured caption width on `item` (when non-null) so the doc
//     width and the clipped-caption tooltip stay accurate.
ELEMENTUI_CLASS void DrawTreeCaption(context const& ctx, const rect& row, float captionLeft,
                                     TreeBaseItem* item, const std::wstring& text,
                                     color textColor);

// Draw region of a caption (used for the doc width and the clipped-caption
// tooltip). Prefers the width measured at draw time (canvas font); falls back to
// the font-profile estimate for items that were never drawn.
ELEMENTUI_CLASS rect TreeCaptionRegion(const TreeViewNotify& notifyItem, float captionLeft,
                                       const std::wstring& text);

// Width of `text` measured with the caption font, for callers that need offsets
// inside the caption (e.g. search-hit highlight rectangles).
ELEMENTUI_CLASS float TreeCaptionTextWidth(const std::wstring& text);

} // namespace element_ui
