#ifndef PRETTYTEXT_MARKDOWN_FRONTMATTER_UI_H
#define PRETTYTEXT_MARKDOWN_FRONTMATTER_UI_H

#include "MarkdownContext.h"

// Front-matter properties strip. The read-only layout (render the standard
// property rules above the document body) is ported here; Tinta's interactive
// editor is host-side UI and is not part of the rendering kernel.
float layoutFrontmatterStrip(MarkdownContext& ctx,
                             const std::vector<fm::Property>& properties,
                             float x, float y, float width, float scale,
                             bool preview = false);

#endif // PRETTYTEXT_MARKDOWN_FRONTMATTER_UI_H
