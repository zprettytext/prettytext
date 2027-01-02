#include "MarkdownDraw.h"
#include "selection.h"
#include "MarkdownLayoutInternal.h"

#include <algorithm>
#include <cmath>

// Draw the layout produced by render.cpp. Layout is block-based: each
// Block owns its output with Y RELATIVE to the block top, so
// this walks the blocks and adds each block's base Y. The caller owns
// BeginDraw/EndDraw and the render target's transform/unit mode.
void MarkdownDraw(MarkdownContext& ctx, ID2D1DeviceContext* target,
                  float originX, float originY,
                  float viewportWidth, float viewportHeight) {
    if (!target) return;

    // Layout only recorded image dimensions; create the deferred D2D bitmaps
    // now that a render target exists, then restore the borrowed pointer.
    ID2D1RenderTarget* savedTarget = ctx.renderTarget;
    ctx.renderTarget = target;
    ensureImageBitmaps(ctx);
    ctx.renderTarget = savedTarget;

    // Cache the brush across paints: this runs on every repaint (scroll,
    // selection drag, caret blink), so creating a render-target resource each
    // time is pure churn. It is recreated when the render target changes.
    if (ctx.brush && ctx.brushTarget != target) {
        ctx.brush->Release();
        ctx.brush = nullptr;
        ctx.brushTarget = nullptr;
    }
    if (!ctx.brush) {
        if (FAILED(target->CreateSolidColorBrush(
                D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &ctx.brush)) ||
            !ctx.brush) {
            return;
        }
        ctx.brushTarget = target;
    }
    ID2D1SolidColorBrush* brush = ctx.brush;

    float maxScrollX = std::max(0.0f, ctx.contentWidth - viewportWidth);
    float maxScrollY = std::max(0.0f, ctx.contentHeight - viewportHeight);
    ctx.scrollX = std::max(0.0f, std::min(ctx.scrollX, maxScrollX));
    ctx.scrollY = std::max(0.0f, std::min(ctx.scrollY, maxScrollY));

    const float viewportTop = ctx.scrollY;
    const float viewportBottom = ctx.scrollY + viewportHeight;
    const float viewportLeft = ctx.scrollX;
    const float viewportRight = ctx.scrollX + viewportWidth;
    const float cullMargin = 100.0f;

    // `x`/`y` are document-space (absolute); per-block items add their base Y.
    auto sx = [&](float x) { return x - ctx.scrollX + originX; };
    auto sy = [&](float y) { return y - ctx.scrollY + originY; };
    auto culledAbs = [&](const D2D1_RECT_F& r) {
        return r.bottom < viewportTop - cullMargin ||
               r.top > viewportBottom + cullMargin ||
               r.right < viewportLeft - cullMargin ||
               r.left > viewportRight + cullMargin;
    };
    auto culledAt = [&](const D2D1_RECT_F& r, float baseY) {
        return culledAbs(D2D1::RectF(r.left, r.top + baseY, r.right, r.bottom + baseY));
    };

    // First block that can reach the viewport, plus its document top. The
    // height index already knows both, so the passes below run from here
    // instead of accumulating every preceding block's height on each paint.
    size_t firstBlock = 0;
    float firstBaseY = 0.0f;
    if (!ctx.blocks.empty()) {
        const Block* first =
            ctx.blockIndex.blockAtY(std::max(0.0f, viewportTop - cullMargin));
        if (nullptr == first) {
            firstBlock = ctx.blocks.size();   // scrolled past the last block
        } else {
            const size_t idx = static_cast<size_t>(first - ctx.blocks.data());
            if (idx < ctx.blocks.size()) {
                firstBlock = idx;
                firstBaseY = ctx.blockIndex.prefixY(first);
            }
        }
    }

    // Selection bars, computed once and reused for the background fill and for
    // recoloring the selected glyphs in the foreground pass.
    std::vector<D2D1_RECT_F> selectionBars;
    size_t selA = 0, selB = 0;
    const bool hasSel =
        (ctx.selecting || ctx.hasSelection) && ctx.selAnchor != ctx.selFocus;
    if (hasSel) {
        selA = std::min(ctx.selAnchor, ctx.selFocus);
        selB = std::max(ctx.selAnchor, ctx.selFocus);
        selectionHighlightRects(ctx, selA, selB, selectionBars);
    }

    // --- Dashed stroke style (created once, reused every frame) ---
    // The probe walks every block, so remember that it ran: without a dashed
    // connector in the document it would otherwise repeat on every paint.
    if (!ctx.dashedStrokeStyle && !ctx.dashedStrokeProbed) {
        bool needDash = false;
        for (const auto& b : ctx.blocks) {
            for (const auto& c : b.connectors) {
                if (c.dashed) { needDash = true; break; }
            }
            if (needDash) break;
        }
        if (needDash) {
            D2D1_STROKE_STYLE_PROPERTIES props = {
                D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER,
                10.0f, D2D1_DASH_STYLE_DASH, 0.0f,
            };
            ctx.d2dFactory->CreateStrokeStyle(props, nullptr, 0,
                                              &ctx.dashedStrokeStyle);
        }
        ctx.dashedStrokeProbed = true;
    }
    ID2D1StrokeStyle* dashed = ctx.dashedStrokeStyle;

    // ================= Pass 1: backdrops =================
    // Background rects, connectors, shapes, images (everything behind text).
    float baseY = firstBaseY;
    for (size_t blockIdx = firstBlock; blockIdx < ctx.blocks.size(); ++blockIdx) {
        auto& b = ctx.blocks[blockIdx];
        if (baseY > viewportBottom + cullMargin) break;

        // Background rects (code blocks, blockquote bars, table headers).
        for (const auto& rect : b.rects) {
            if (culledAt(rect.rect, baseY)) continue;
            brush->SetColor(rect.color);
            target->FillRectangle(
                D2D1::RectF(sx(rect.rect.left), sy(baseY + rect.rect.top),
                            sx(rect.rect.right), sy(baseY + rect.rect.bottom)),
                brush);
        }

        // Connectors (diagram edges).
        for (const auto& connector : b.connectors) {
            if (culledAt(connector.bounds, baseY) || connector.points.size() < 2) continue;
            brush->SetColor(connector.color);
            for (size_t i = 1; i < connector.points.size(); i++) {
                const auto& from = connector.points[i - 1];
                const auto& to = connector.points[i];
                target->DrawLine(
                    D2D1::Point2F(sx(from.x), sy(baseY + from.y)),
                    D2D1::Point2F(sx(to.x), sy(baseY + to.y)),
                    brush, connector.stroke,
                    connector.dashed ? dashed : nullptr);
            }
            if (connector.directed) {
                const auto& tip = connector.points.back();
                const auto& prev = connector.points[connector.points.size() - 2];
                float dx = tip.x - prev.x;
                float dy = tip.y - prev.y;
                float len = std::sqrt(dx * dx + dy * dy);
                if (len > 0.001f) {
                    dx /= len; dy /= len;
                    float wing = connector.arrowSize * 0.5f;
                    D2D1_POINT_2F left = D2D1::Point2F(
                        tip.x - dx * connector.arrowSize + dy * wing,
                        tip.y - dy * connector.arrowSize - dx * wing);
                    D2D1_POINT_2F right = D2D1::Point2F(
                        tip.x - dx * connector.arrowSize - dy * wing,
                        tip.y - dy * connector.arrowSize + dx * wing);
                    D2D1_POINT_2F screenTip = D2D1::Point2F(sx(tip.x), sy(baseY + tip.y));
                    target->DrawLine(screenTip,
                        D2D1::Point2F(sx(left.x), sy(baseY + left.y)),
                        brush, connector.stroke);
                    target->DrawLine(screenTip,
                        D2D1::Point2F(sx(right.x), sy(baseY + right.y)),
                        brush, connector.stroke);
                }
            }
        }

        // Shapes (nodes, callouts, task checkboxes, ...).
        auto drawPolygon = [&](const D2D1_POINT_2F* localPoints, size_t count,
                               LayoutShape& shape) {
            if (count < 3) return;
            if (!shape.geometry) {
                ID2D1PathGeometry* geometry = nullptr;
                if (FAILED(ctx.d2dFactory->CreatePathGeometry(&geometry)) || !geometry) return;
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geometry->Open(&sink)) && sink) {
                    sink->BeginFigure(localPoints[0], D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLines(localPoints + 1, static_cast<UINT32>(count - 1));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    shape.geometry = geometry;
                } else {
                    geometry->Release();
                    return;
                }
            }
            D2D1_MATRIX_3X2_F previous;
            target->GetTransform(&previous);
            target->SetTransform(
                D2D1::Matrix3x2F::Translation(sx(shape.rect.left),
                                              sy(baseY + shape.rect.top)) * previous);
            if (shape.fill.a > 0.0f) {
                brush->SetColor(shape.fill);
                target->FillGeometry(shape.geometry, brush);
            }
            if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                brush->SetColor(shape.stroke);
                target->DrawGeometry(shape.geometry, brush, shape.strokeWidth);
            }
            target->SetTransform(previous);
        };

        for (auto& shape : b.shapes) {
            if (culledAt(shape.rect, baseY)) continue;

            D2D1_RECT_F rect = D2D1::RectF(
                sx(shape.rect.left), sy(baseY + shape.rect.top),
                sx(shape.rect.right), sy(baseY + shape.rect.bottom));

            if (shape.type == LayoutShapeType::Path) {
                if (!shape.geometry) continue;
                D2D1_MATRIX_3X2_F previous;
                target->GetTransform(&previous);
                target->SetTransform(
                    D2D1::Matrix3x2F::Translation(sx(shape.rect.left),
                                                  sy(baseY + shape.rect.top)) * previous);
                if (shape.fill.a > 0.0f) {
                    brush->SetColor(shape.fill);
                    target->FillGeometry(shape.geometry, brush);
                }
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    brush->SetColor(shape.stroke);
                    target->DrawGeometry(shape.geometry, brush, shape.strokeWidth);
                }
                target->SetTransform(previous);
                continue;
            }

            if (shape.type == LayoutShapeType::Diamond) {
                float w = shape.rect.right - shape.rect.left;
                float h = shape.rect.bottom - shape.rect.top;
                D2D1_POINT_2F points[] = {
                    D2D1::Point2F(w * 0.5f, 0), D2D1::Point2F(w, h * 0.5f),
                    D2D1::Point2F(w * 0.5f, h), D2D1::Point2F(0, h * 0.5f),
                };
                drawPolygon(points, 4, shape);
                continue;
            }

            if (shape.type == LayoutShapeType::Hexagon) {
                float w = shape.rect.right - shape.rect.left;
                float h = shape.rect.bottom - shape.rect.top;
                float inset = w * 0.18f;
                D2D1_POINT_2F points[] = {
                    D2D1::Point2F(inset, 0), D2D1::Point2F(w - inset, 0),
                    D2D1::Point2F(w, h * 0.5f), D2D1::Point2F(w - inset, h),
                    D2D1::Point2F(inset, h), D2D1::Point2F(0, h * 0.5f),
                };
                drawPolygon(points, 6, shape);
                continue;
            }

            brush->SetColor(shape.fill);
            if (shape.type == LayoutShapeType::Ellipse) {
                D2D1_ELLIPSE ellipse = D2D1::Ellipse(
                    D2D1::Point2F((rect.left + rect.right) * 0.5f,
                                  (rect.top + rect.bottom) * 0.5f),
                    (rect.right - rect.left) * 0.5f,
                    (rect.bottom - rect.top) * 0.5f);
                if (shape.fill.a > 0.0f) target->FillEllipse(ellipse, brush);
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    brush->SetColor(shape.stroke);
                    target->DrawEllipse(ellipse, brush, shape.strokeWidth);
                }
                continue;
            }

            if (shape.type == LayoutShapeType::RoundedRectangle ||
                shape.type == LayoutShapeType::Stadium) {
                float radius = shape.type == LayoutShapeType::Stadium
                    ? (rect.bottom - rect.top) * 0.5f : shape.radius;
                D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
                if (shape.fill.a > 0.0f) target->FillRoundedRectangle(rounded, brush);
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    brush->SetColor(shape.stroke);
                    target->DrawRoundedRectangle(rounded, brush, shape.strokeWidth);
                }
                continue;
            }

            if (shape.fill.a > 0.0f) target->FillRectangle(rect, brush);
            if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                brush->SetColor(shape.stroke);
                target->DrawRectangle(rect, brush, shape.strokeWidth);
            }
        }

        // Images.
        for (auto& bmp : b.bitmaps) {
            if (!bmp.bitmap && !bmp.src.empty()) {
                auto it = ctx.imageCache.find(bmp.src);
                if (it != ctx.imageCache.end()) {
                    bmp.bitmap = it->second.bitmap;
                }
            }
            if (!bmp.bitmap || culledAt(bmp.destRect, baseY)) continue;
            target->DrawBitmap(bmp.bitmap.Get(),
                D2D1::RectF(sx(bmp.destRect.left), sy(baseY + bmp.destRect.top),
                            sx(bmp.destRect.right), sy(baseY + bmp.destRect.bottom)));
        }

        baseY += b.height;
    }

    // Host-driven caret indicator: a thin bar at the rendered position of the
    // mirrored source caret (preview-only mode has no source pane to show it).
    if (ctx.caretVisible && ctx.caretDocOffset != SIZE_MAX && !ctx.docText.empty()) {
        float caretBaseY = firstBaseY;
        for (size_t blockIdx = firstBlock; blockIdx < ctx.blocks.size(); ++blockIdx) {
            const auto& b = ctx.blocks[blockIdx];
            const size_t bStart = b.docStart;
            const size_t bEnd   = bStart + b.docLength;
            if (ctx.caretDocOffset < bStart) break;   // caret is above this block
            if (ctx.caretDocOffset >= bEnd) {
                caretBaseY += b.height;
                continue;
            }
            std::vector<D2D1_RECT_F> caretBars;
            selectionBlockBars(b, caretBaseY, ctx.caretDocOffset - bStart,
                               ctx.caretDocOffset - bStart + 1, caretBars);
            if (!caretBars.empty() && !culledAbs(caretBars[0])) {
                const D2D1_RECT_F& r0 = caretBars[0];
                brush->SetColor(ctx.caretColor);
                target->FillRectangle(
                    D2D1::RectF(sx(r0.left), sy(r0.top),
                                sx(r0.left + 1.5f), sy(r0.bottom)),
                    brush);
            }
            break;
        }
    }

    // Other occurrences of the selected keyword (behind the text, under the
    // selection so the selected occurrence keeps the selection color).
    // Located per VISIBLE block while drawing, so there is no occurrence limit
    // and the cost only scales with what is on screen.
    if (!ctx.keywordText.empty()) {
        const size_t keyLen = ctx.keywordText.size();
        std::vector<D2D1_RECT_F> kwBars;
        float kwBaseY = firstBaseY;
        for (size_t blockIdx = firstBlock; blockIdx < ctx.blocks.size(); ++blockIdx) {
            const auto& b = ctx.blocks[blockIdx];
            if (kwBaseY > viewportBottom + cullMargin) break;

            const size_t bStart = b.docStart;
            const size_t bLen   = b.text.size();
            if (bLen >= keyLen) {
                // Search the block's own text: the global find would scan
                // forward past the block looking for a match anyway.
                size_t from = 0;
                while (from + keyLen <= bLen) {
                    const size_t hit = b.text.find(ctx.keywordText, from);
                    if (hit == std::string::npos) break;

                    const size_t docHit = bStart + hit;
                    const bool inSel =
                        hasSel && docHit < selB && docHit + keyLen > selA;
                    if (!inSel) {
                        kwBars.clear();
                        selectionBlockBars(b, kwBaseY, hit, hit + keyLen, kwBars);
                        if (!kwBars.empty()) {
                            brush->SetColor(ctx.keywordColor);
                            for (const auto& bar : kwBars) {
                                if (culledAbs(bar)) continue;
                                target->FillRectangle(
                                    D2D1::RectF(sx(bar.left), sy(bar.top),
                                                sx(bar.right), sy(bar.bottom)),
                                    brush);
                            }
                        }
                    }
                    from = hit + keyLen;
                }
            }
            kwBaseY += b.height;
        }
    }

    // ================= Selection highlight =================
    // Exact glyph ranges, drawn behind the text (absolute coordinates).
    if (hasSel) {
        brush->SetColor(ctx.selectionColor);
        for (const auto& bar : selectionBars) {
            if (culledAbs(bar)) continue;
            target->FillRectangle(
                D2D1::RectF(sx(bar.left), sy(bar.top),
                            sx(bar.right), sy(bar.bottom)),
                brush);
        }
    }

    // ================= Pass 2: foreground =================
    // Text runs, rules/strikethrough lines, <details> chevrons.
    baseY = firstBaseY;
    for (size_t blockIdx = firstBlock; blockIdx < ctx.blocks.size(); ++blockIdx) {
        auto& b = ctx.blocks[blockIdx];
        if (baseY > viewportBottom + cullMargin) break;

        for (const auto& run : b.textRuns) {
            if (culledAt(run.bounds, baseY)) continue;
            brush->SetColor(run.color);
            D2D1_POINT_2F drawPos = D2D1::Point2F(sx(run.pos.x), sy(baseY + run.pos.y));
            target->DrawTextLayout(drawPos, run.layout, brush,
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);

            // Selected glyphs use the source editor's selection foreground:
            // redraw the run clipped to each selection bar.
            if (hasSel && run.layout &&
                run.docStart < selB && run.docStart + run.docLength > selA) {
                const D2D1_RECT_F runScreen = D2D1::RectF(
                    sx(run.bounds.left), sy(baseY + run.bounds.top),
                    sx(run.bounds.right), sy(baseY + run.bounds.bottom));
                brush->SetColor(ctx.selectionTextColor);
                for (const auto& bar : selectionBars) {
                    const D2D1_RECT_F clip = D2D1::RectF(
                        sx(bar.left), sy(bar.top), sx(bar.right), sy(bar.bottom));
                    if (clip.right <= runScreen.left || clip.left >= runScreen.right ||
                        clip.bottom <= runScreen.top || clip.top >= runScreen.bottom) {
                        continue;
                    }
                    target->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
                    target->DrawTextLayout(drawPos, run.layout, brush,
                                           D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                    target->PopAxisAlignedClip();
                }
            }
        }

        for (const auto& line : b.lines) {
            float minY = baseY + std::min(line.p1.y, line.p2.y);
            float maxY = baseY + std::max(line.p1.y, line.p2.y);
            if (maxY < viewportTop - cullMargin || minY > viewportBottom + cullMargin) continue;
            brush->SetColor(line.color);
            target->DrawLine(
                D2D1::Point2F(sx(line.p1.x), sy(baseY + line.p1.y)),
                D2D1::Point2F(sx(line.p2.x), sy(baseY + line.p2.y)),
                brush, line.stroke);
        }

        if (!b.detailsRects.empty()) {
            const float scale = ctx.contentScale * ctx.zoomFactor;
            const float size = 4.5f * scale;
            const float stroke = 1.4f * scale;
            brush->SetColor(ctx.theme.text);
            for (const auto& d : b.detailsRects) {
                float cx = sx((d.button.left + d.button.right) * 0.5f);
                float cy = sy(baseY + (d.button.top + d.button.bottom) * 0.5f);
                if (d.expanded) {
                    target->DrawLine(D2D1::Point2F(cx - size, cy - size * 0.5f),
                                     D2D1::Point2F(cx, cy + size * 0.5f), brush, stroke);
                    target->DrawLine(D2D1::Point2F(cx, cy + size * 0.5f),
                                     D2D1::Point2F(cx + size, cy - size * 0.5f), brush, stroke);
                } else {
                    target->DrawLine(D2D1::Point2F(cx - size * 0.5f, cy - size),
                                     D2D1::Point2F(cx + size * 0.5f, cy), brush, stroke);
                    target->DrawLine(D2D1::Point2F(cx + size * 0.5f, cy),
                                     D2D1::Point2F(cx - size * 0.5f, cy + size), brush, stroke);
                }
            }
        }

        baseY += b.height;
    }
}
