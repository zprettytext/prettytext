#ifndef PRETTYTEXT_MARKDOWN_DRAW_H
#define PRETTYTEXT_MARKDOWN_DRAW_H

#include "MarkdownContext.h"
#include "PrettyUtils/PrettyUtilsDefine.h"

// Draw the laid-out document into `target`. The caller must have already
// called BeginDraw on the target (the elements framework owns the
// BeginDraw/EndDraw pair). Content is drawn at document coordinates plus
// (originX, originY), minus the context scroll offsets, so the caller passes
// the element's top-left as the origin. No BeginDraw/EndDraw/Clear/unit-mode
// changes are performed here.
PRETTYTEXT_CLASS void MarkdownDraw(MarkdownContext& ctx,
                                   ID2D1DeviceContext* target,
                                   float originX, float originY,
                                   float viewportWidth, float viewportHeight);

#endif // PRETTYTEXT_MARKDOWN_DRAW_H
