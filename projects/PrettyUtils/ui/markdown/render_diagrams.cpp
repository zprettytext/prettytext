// Mermaid / mermaid-ext diagram layout (split out of render.cpp).
#include "MarkdownLayoutInternal.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

static D2D1_COLOR_F mermaidColor(const mermaid::Color& color) {
    return D2D1::ColorF(
        ((color.rgb >> 16) & 0xFF) / 255.0f,
        ((color.rgb >> 8) & 0xFF) / 255.0f,
        (color.rgb & 0xFF) / 255.0f,
        color.alpha);
}

struct ResolvedMermaidStyle {
    D2D1_COLOR_F fill{};
    D2D1_COLOR_F stroke{};
    D2D1_COLOR_F text{};
    float strokeWidth = 1.0f;
};

static ResolvedMermaidStyle resolveMermaidStyle(
        const MarkdownContext& ctx, const mermaid::Diagram& diagram,
        const mermaid::Node& node, float scale) {
    ResolvedMermaidStyle resolved;
    resolved.fill = ctx.theme.codeBackground;
    resolved.stroke = ctx.theme.accent;
    resolved.text = ctx.theme.text;
    resolved.strokeWidth = 1.5f * scale;

    auto apply = [&](const mermaid::Style& style) {
        if (style.hasFill) resolved.fill = mermaidColor(style.fill);
        if (style.hasStroke) resolved.stroke = mermaidColor(style.stroke);
        if (style.hasText) resolved.text = mermaidColor(style.text);
        if (style.hasStrokeWidth) {
            resolved.strokeWidth = style.strokeWidth * scale;
        }
    };

    auto defaultStyle = diagram.classStyles.find("default");
    if (defaultStyle != diagram.classStyles.end()) apply(defaultStyle->second);
    if (!node.className.empty()) {
        auto classStyle = diagram.classStyles.find(node.className);
        if (classStyle != diagram.classStyles.end()) apply(classStyle->second);
    }
    apply(node.style);
    return resolved;
}

static LayoutShapeType mermaidShapeType(mermaid::NodeShape shape) {
    switch (shape) {
        case mermaid::NodeShape::RoundedRectangle:
            return LayoutShapeType::RoundedRectangle;
        case mermaid::NodeShape::Diamond:
            return LayoutShapeType::Diamond;
        case mermaid::NodeShape::Stadium:
            return LayoutShapeType::Stadium;
        case mermaid::NodeShape::Circle:
            return LayoutShapeType::Ellipse;
        case mermaid::NodeShape::Hexagon:
            return LayoutShapeType::Hexagon;
        case mermaid::NodeShape::Rectangle:
        default:
            return LayoutShapeType::Rectangle;
    }
}

bool layoutMermaidDiagram(MarkdownContext& ctx, const std::string& source,
                                 size_t sourceOffset, float& y,
                                 float indent, float maxWidth,
                                 D2D1_RECT_F* renderedBounds,
                                 float scaleMul) {
    auto parsed = mermaid::parse(source);
    if (!parsed.success || parsed.diagram.nodes.empty()) return false;

    const auto& diagram = parsed.diagram;
    float scale = ctx.contentScale * ctx.zoomFactor * scaleMul;
    float maxLabelWidth = 280.0f * scale;
    float measureHeight = 10000.0f * scale;
    float paddingX = 18.0f * scale;
    float paddingY = 12.0f * scale;
    float minimumWidth = 120.0f * scale;
    float minimumHeight = 52.0f * scale;

    std::vector<std::wstring> labels;
    std::vector<mermaid::Size> nodeSizes;
    std::vector<ResolvedMermaidStyle> styles;
    labels.reserve(diagram.nodes.size());
    nodeSizes.reserve(diagram.nodes.size());
    styles.reserve(diagram.nodes.size());

    for (const auto& node : diagram.nodes) {
        std::wstring label = toWide(node.label.empty() ? node.id : node.label);
        LayoutInfo measured = createWrappedLayout(
            ctx, label, ctx.textFormat, maxLabelWidth, measureHeight);
        float width = std::max(minimumWidth, measured.width + paddingX * 2.0f);
        float height = std::max(minimumHeight, measured.height + paddingY * 2.0f);
        if (measured.layout) measured.layout->Release();

        if (node.shape == mermaid::NodeShape::Diamond) {
            width = std::max(width * 1.28f, 150.0f * scale);
            height = std::max(height * 1.45f, 82.0f * scale);
        } else if (node.shape == mermaid::NodeShape::Hexagon) {
            width += 40.0f * scale;
        } else if (node.shape == mermaid::NodeShape::Circle) {
            float diameter = std::max(width, height);
            width = diameter;
            height = diameter;
        }

        labels.push_back(std::move(label));
        nodeSizes.push_back({width, height});
        styles.push_back(resolveMermaidStyle(ctx, diagram, node, scale));
    }

    struct MeasuredMermaidEdgeLabel {
        std::wstring text;
        float width = 0.0f;
        float height = 0.0f;
    };
    bool vertical = diagram.direction == mermaid::Direction::TopToBottom ||
                    diagram.direction == mermaid::Direction::BottomToTop;
    float labelPaddingX = 6.0f * scale;
    float labelPaddingY = 4.0f * scale;
    float rankGap = 78.0f * scale;
    std::vector<MeasuredMermaidEdgeLabel> edgeLabels(diagram.edges.size());
    for (size_t i = 0; i < diagram.edges.size(); i++) {
        if (diagram.edges[i].label.empty()) continue;

        auto& edgeLabel = edgeLabels[i];
        edgeLabel.text = toWide(diagram.edges[i].label);
        edgeLabel.width = std::min(
            180.0f * scale,
            std::max(60.0f * scale,
                     measureText(ctx, edgeLabel.text, ctx.textFormat) +
                         labelPaddingX * 2.0f));
        LayoutInfo measured = createWrappedLayout(
            ctx, edgeLabel.text, ctx.textFormat,
            edgeLabel.width - labelPaddingX * 2.0f, measureHeight);
        edgeLabel.height = std::max(
            28.0f * scale, measured.height + labelPaddingY * 2.0f);
        if (measured.layout) measured.layout->Release();

        float labelExtent = vertical ? edgeLabel.height : edgeLabel.width;
        rankGap = std::max(rankGap, labelExtent + 20.0f * scale);
    }

    mermaid::Layout graphLayout = mermaid::layout(
        diagram, nodeSizes, 32.0f * scale, rankGap);
    if (graphLayout.nodes.size() != diagram.nodes.size()) return false;

    float baseX = indent;
    if (graphLayout.width < maxWidth) {
        baseX += (maxWidth - graphLayout.width) * 0.5f;
    }
    float baseY = y + 10.0f * scale;
    if (!diagram.subgraphs.empty()) {
        // Group boxes extend above their topmost node by pad + title
        // height; reserve that room so they stay inside the block
        baseY += 30.0f * scale;
    }
    float diagramLeft = baseX;
    float diagramTop = baseY;
    float diagramRight = baseX + graphLayout.width;
    float diagramBottom = baseY + graphLayout.height;

    std::vector<D2D1_RECT_F> nodeRects;
    nodeRects.reserve(graphLayout.nodes.size());
    for (const auto& rect : graphLayout.nodes) {
        nodeRects.push_back(D2D1::RectF(
            baseX + rect.left,
            baseY + rect.top,
            baseX + rect.right,
            baseY + rect.bottom));
    }

    struct MermaidTextItem {
        std::wstring text;
        D2D1_RECT_F rect{};
        D2D1_COLOR_F color{};
    };
    std::vector<MermaidTextItem> textItems;
    textItems.reserve(diagram.nodes.size() + diagram.edges.size());

    D2D1_COLOR_F connectorColor = ctx.theme.text;
    connectorColor.a = ctx.theme.isDark ? 0.7f : 0.6f;

    // Subgraph group boxes: fill goes through layoutRects (drawn before the
    // connectors), the border rides with the node shapes, the title with the
    // node labels. Children were declared after their parents, so a reverse
    // pass finalizes leaves first and parents grow around them.
    if (!diagram.subgraphs.empty()) {
        float boxPad = 10.0f * scale;
        float titleHeight = 20.0f * scale;
        constexpr float kEmpty = std::numeric_limits<float>::max();
        std::vector<D2D1_RECT_F> boxes(
            diagram.subgraphs.size(),
            D2D1::RectF(kEmpty, kEmpty, -kEmpty, -kEmpty));
        auto grow = [](D2D1_RECT_F& box, const D2D1_RECT_F& rect) {
            box.left = std::min(box.left, rect.left);
            box.top = std::min(box.top, rect.top);
            box.right = std::max(box.right, rect.right);
            box.bottom = std::max(box.bottom, rect.bottom);
        };
        for (size_t s = diagram.subgraphs.size(); s-- > 0;) {
            for (size_t node : diagram.subgraphs[s].nodes) {
                if (node < nodeRects.size()) grow(boxes[s], nodeRects[node]);
            }
            for (size_t c = s + 1; c < diagram.subgraphs.size(); c++) {
                if (diagram.subgraphs[c].parent == s &&
                    boxes[c].left != kEmpty) {
                    grow(boxes[s], boxes[c]);
                }
            }
            if (boxes[s].left == kEmpty) continue;
            boxes[s].left -= boxPad;
            boxes[s].top -= boxPad + titleHeight;
            boxes[s].right += boxPad;
            boxes[s].bottom += boxPad;
        }
        D2D1_COLOR_F groupFill = ctx.theme.codeBackground;
        groupFill.a *= 0.55f;
        D2D1_COLOR_F groupBorder = ctx.theme.text;
        groupBorder.a = 0.28f;
        D2D1_COLOR_F groupTitle = ctx.theme.text;
        groupTitle.a = 0.78f;
        for (size_t s = 0; s < diagram.subgraphs.size(); s++) {
            if (boxes[s].left == kEmpty) continue;
            ctx.layoutRects.push_back({boxes[s], groupFill});
            ctx.layoutShapes.push_back({
                LayoutShapeType::Rectangle,
                boxes[s],
                D2D1::ColorF(0, 0, 0, 0),
                groupBorder,
                1.2f * scale,
                0.0f,
            });
            D2D1_RECT_F titleRect = D2D1::RectF(
                boxes[s].left + 8.0f * scale, boxes[s].top + 2.0f * scale,
                boxes[s].right - 8.0f * scale,
                boxes[s].top + titleHeight + 2.0f * scale);
            textItems.push_back({toWide(diagram.subgraphs[s].label),
                                 titleRect, groupTitle});
            diagramLeft = std::min(diagramLeft, boxes[s].left);
            diagramTop = std::min(diagramTop, boxes[s].top);
            diagramRight = std::max(diagramRight, boxes[s].right);
            diagramBottom = std::max(diagramBottom, boxes[s].bottom);
        }
    }

    ctx.layoutConnectors.reserve(
        ctx.layoutConnectors.size() + diagram.edges.size());
    size_t exteriorLane = 0;
    std::vector<D2D1_RECT_F> placedLabelRects;
    placedLabelRects.reserve(diagram.edges.size());
    for (size_t edgeIndex = 0; edgeIndex < diagram.edges.size(); edgeIndex++) {
        const auto& edge = diagram.edges[edgeIndex];
        if (edge.from >= nodeRects.size() || edge.to >= nodeRects.size()) continue;

        const auto& from = nodeRects[edge.from];
        const auto& to = nodeRects[edge.to];
        LayoutConnector connector;
        connector.color = connectorColor;
        connector.stroke = 1.4f * scale * edge.strokeScale;
        connector.arrowSize = 8.0f * scale;
        connector.directed = edge.directed;
        connector.dashed = edge.dashed;

        float fromCenterX = (from.left + from.right) * 0.5f;
        float fromCenterY = (from.top + from.bottom) * 0.5f;
        float toCenterX = (to.left + to.right) * 0.5f;
        float toCenterY = (to.top + to.bottom) * 0.5f;
        bool selfLoop = edge.from == edge.to;

        // Edges that skip over intermediate ranks would cut straight through
        // the nodes between them (and drop their label onto whatever edge
        // happens to sit at the midpoint) — route those through an exterior
        // lane like back-edges instead
        bool skipsRanks = false;
        if (edge.from < graphLayout.ranks.size() &&
            edge.to < graphLayout.ranks.size()) {
            size_t fromRank = graphLayout.ranks[edge.from];
            size_t toRank = graphLayout.ranks[edge.to];
            skipsRanks = (fromRank < toRank ? toRank - fromRank
                                            : fromRank - toRank) > 1;
        }

        if (vertical) {
            bool topToBottom =
                diagram.direction == mermaid::Direction::TopToBottom;
            bool forward = !selfLoop && !skipsRanks &&
                (topToBottom ? toCenterY > fromCenterY : toCenterY < fromCenterY);
            if (selfLoop) {
                float lane = (36.0f + exteriorLane++ * 14.0f) * scale;
                D2D1_POINT_2F start = D2D1::Point2F(from.right, fromCenterY);
                D2D1_POINT_2F end = D2D1::Point2F(fromCenterX, from.bottom);
                float laneX = from.right + lane;
                float laneY = from.bottom + lane;
                connector.points = {
                    start,
                    D2D1::Point2F(laneX, start.y),
                    D2D1::Point2F(laneX, laneY),
                    D2D1::Point2F(end.x, laneY),
                    end,
                };
            } else if (forward) {
                D2D1_POINT_2F start = D2D1::Point2F(
                    fromCenterX, topToBottom ? from.bottom : from.top);
                D2D1_POINT_2F end = D2D1::Point2F(
                    toCenterX, topToBottom ? to.top : to.bottom);
                float middleY = (start.y + end.y) * 0.5f;
                connector.points = {
                    start,
                    D2D1::Point2F(start.x, middleY),
                    D2D1::Point2F(end.x, middleY),
                    end,
                };
            } else {
                float lane = (36.0f + exteriorLane++ * 14.0f) * scale;
                D2D1_POINT_2F start = D2D1::Point2F(from.right, fromCenterY);
                D2D1_POINT_2F end = D2D1::Point2F(to.right, toCenterY);
                float laneX = std::max(from.right, to.right) + lane;
                connector.points = {
                    start,
                    D2D1::Point2F(laneX, start.y),
                    D2D1::Point2F(laneX, end.y),
                    end,
                };
            }
        } else {
            bool leftToRight =
                diagram.direction == mermaid::Direction::LeftToRight;
            bool forward = !selfLoop && !skipsRanks &&
                (leftToRight ? toCenterX > fromCenterX : toCenterX < fromCenterX);
            if (selfLoop) {
                float lane = (36.0f + exteriorLane++ * 14.0f) * scale;
                D2D1_POINT_2F start = D2D1::Point2F(fromCenterX, from.bottom);
                D2D1_POINT_2F end = D2D1::Point2F(from.right, fromCenterY);
                float laneX = from.right + lane;
                float laneY = from.bottom + lane;
                connector.points = {
                    start,
                    D2D1::Point2F(start.x, laneY),
                    D2D1::Point2F(laneX, laneY),
                    D2D1::Point2F(laneX, end.y),
                    end,
                };
            } else if (forward) {
                D2D1_POINT_2F start = D2D1::Point2F(
                    leftToRight ? from.right : from.left, fromCenterY);
                D2D1_POINT_2F end = D2D1::Point2F(
                    leftToRight ? to.left : to.right, toCenterY);
                float middleX = (start.x + end.x) * 0.5f;
                connector.points = {
                    start,
                    D2D1::Point2F(middleX, start.y),
                    D2D1::Point2F(middleX, end.y),
                    end,
                };
            } else {
                float lane = (36.0f + exteriorLane++ * 14.0f) * scale;
                D2D1_POINT_2F start = D2D1::Point2F(fromCenterX, from.bottom);
                D2D1_POINT_2F end = D2D1::Point2F(toCenterX, to.bottom);
                float laneY = std::max(from.bottom, to.bottom) + lane;
                connector.points = {
                    start,
                    D2D1::Point2F(start.x, laneY),
                    D2D1::Point2F(end.x, laneY),
                    end,
                };
            }
        }

        connector.bounds = D2D1::RectF(
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest());
        for (const auto& point : connector.points) {
            connector.bounds.left = std::min(connector.bounds.left, point.x);
            connector.bounds.top = std::min(connector.bounds.top, point.y);
            connector.bounds.right = std::max(connector.bounds.right, point.x);
            connector.bounds.bottom = std::max(connector.bounds.bottom, point.y);
        }
        connector.bounds.left -= connector.arrowSize;
        connector.bounds.top -= connector.arrowSize;
        connector.bounds.right += connector.arrowSize;
        connector.bounds.bottom += connector.arrowSize;
        diagramLeft = std::min(diagramLeft, connector.bounds.left);
        diagramTop = std::min(diagramTop, connector.bounds.top);
        diagramRight = std::max(diagramRight, connector.bounds.right);
        diagramBottom = std::max(diagramBottom, connector.bounds.bottom);
        ctx.layoutConnectors.push_back(std::move(connector));

        if (!edge.label.empty()) {
            const auto& edgeLabel = edgeLabels[edgeIndex];
            const auto& points = ctx.layoutConnectors.back().points;
            size_t middle = points.size() / 2;
            const auto& middleStart = points[middle - 1];
            const auto& middleEnd = points[middle];
            float centerX = (middleStart.x + middleEnd.x) * 0.5f;
            float centerY = (middleStart.y + middleEnd.y) * 0.5f;
            auto chipAt = [&](float cx, float cy) {
                return D2D1::RectF(
                    cx - edgeLabel.width * 0.5f,
                    cy - edgeLabel.height * 0.5f,
                    cx + edgeLabel.width * 0.5f,
                    cy + edgeLabel.height * 0.5f);
            };
            D2D1_RECT_F labelRect = chipAt(centerX, centerY);

            // Parallel exterior lanes sit only a few pixels apart, so their
            // midpoint chips stack on top of each other — slide an
            // overlapping chip along its own segment until it finds space
            bool segVertical = std::abs(middleEnd.x - middleStart.x) <
                               std::abs(middleEnd.y - middleStart.y);
            float stepX = segVertical ? 0.0f : edgeLabel.width + 8.0f * scale;
            float stepY = segVertical ? edgeLabel.height + 8.0f * scale : 0.0f;
            auto overlapsPlaced = [&](const D2D1_RECT_F& rect) {
                for (const auto& placed : placedLabelRects) {
                    if (rect.left < placed.right && rect.right > placed.left &&
                        rect.top < placed.bottom && rect.bottom > placed.top) {
                        return true;
                    }
                }
                return false;
            };
            for (int attempt = 1; attempt <= 8 && overlapsPlaced(labelRect); attempt++) {
                float direction = (attempt % 2 == 1) ? 1.0f : -1.0f;
                float magnitude = (float)((attempt + 1) / 2);
                labelRect = chipAt(centerX + stepX * direction * magnitude,
                                   centerY + stepY * direction * magnitude);
            }
            placedLabelRects.push_back(labelRect);
            // Draw the label as a visible chip on the edge — an invisible
            // background-colored pill erases the line under it, which makes
            // edges look disconnected and labels look like floating text
            D2D1_COLOR_F chipStroke = connectorColor;
            chipStroke.a *= 0.6f;
            ctx.layoutShapes.push_back({
                LayoutShapeType::RoundedRectangle,
                labelRect,
                ctx.theme.codeBackground,
                chipStroke,
                1.2f * scale,
                4.0f * scale,
            });
            diagramLeft = std::min(diagramLeft, labelRect.left);
            diagramTop = std::min(diagramTop, labelRect.top);
            diagramRight = std::max(diagramRight, labelRect.right);
            diagramBottom = std::max(diagramBottom, labelRect.bottom);
            D2D1_RECT_F textRect = D2D1::RectF(
                labelRect.left + labelPaddingX,
                labelRect.top + labelPaddingY,
                labelRect.right - labelPaddingX,
                labelRect.bottom - labelPaddingY);
            textItems.push_back({edgeLabel.text, textRect, ctx.theme.text});
        }
    }

    ctx.layoutShapes.reserve(ctx.layoutShapes.size() + diagram.nodes.size());
    for (size_t i = 0; i < diagram.nodes.size(); i++) {
        const auto& node = diagram.nodes[i];
        const auto& rect = nodeRects[i];
        const auto& style = styles[i];

        ctx.layoutShapes.push_back({
            mermaidShapeType(node.shape),
            rect,
            style.fill,
            style.stroke,
            style.strokeWidth,
            8.0f * scale,
        });

        float insetX = paddingX;
        float insetY = paddingY;
        if (node.shape == mermaid::NodeShape::Diamond) {
            insetX = (rect.right - rect.left) * 0.18f;
            insetY = (rect.bottom - rect.top) * 0.18f;
        } else if (node.shape == mermaid::NodeShape::Hexagon) {
            insetX = (rect.right - rect.left) * 0.18f;
        }

        D2D1_RECT_F textRect = D2D1::RectF(
            rect.left + insetX,
            rect.top + insetY,
            rect.right - insetX,
            rect.bottom - insetY);
        textItems.push_back({labels[i], textRect, style.text});

        if (sourceOffset != SIZE_MAX) {
            size_t anchorOffset = sourceOffset + node.sourceOffset;
            if (ctx.scrollAnchors.empty() ||
                ctx.scrollAnchors.back().sourceOffset < anchorOffset) {
                ctx.scrollAnchors.push_back({anchorOffset, rect.top});
            }
        }
    }

    std::stable_sort(
        textItems.begin(), textItems.end(),
        [](const MermaidTextItem& left, const MermaidTextItem& right) {
            if (std::abs(left.rect.top - right.rect.top) > kLineBucketTolerance) {
                return left.rect.top < right.rect.top;
            }
            return left.rect.left < right.rect.left;
        });
    for (const auto& item : textItems) {
        LayoutInfo textLayout = createWrappedLayout(
            ctx, item.text, ctx.textFormat,
            item.rect.right - item.rect.left,
            item.rect.bottom - item.rect.top);
        std::string itemUtf8 = toUtf8(item.text);
        textLayout.utf16ToUtf8 = buildUtf8OffsetTable(itemUtf8, item.text);
        size_t docStart = ctx.docText.size();
        ctx.docText += itemUtf8;
        addTextRun(
            ctx, std::move(textLayout),
            D2D1::Point2F(item.rect.left, item.rect.top),
            item.rect, item.color, docStart, itemUtf8.size(), true);
        ctx.docText += "\n";
    }
    ctx.docText += "\n";

    ctx.contentWidth = std::max(
        ctx.contentWidth,
        diagramRight + 40.0f * scale);
    if (ctx.focusMermaidOnNextLayout && !nodeRects.empty()) {
        std::vector<bool> hasIncoming(diagram.nodes.size(), false);
        for (const auto& edge : diagram.edges) {
            if (edge.to < hasIncoming.size()) hasIncoming[edge.to] = true;
        }
        size_t rootIndex = 0;
        for (size_t i = 0; i < hasIncoming.size(); i++) {
            if (!hasIncoming[i]) {
                rootIndex = i;
                break;
            }
        }

        float rootCenter = (nodeRects[rootIndex].left + nodeRects[rootIndex].right) * 0.5f;
        float viewportWidth = documentViewportWidth(ctx);
        float maxScroll = std::max(0.0f, ctx.contentWidth - viewportWidth);
        float focusedScroll = rootCenter - viewportWidth * 0.5f;
        ctx.scrollX = std::max(0.0f, std::min(focusedScroll, maxScroll));
        ctx.targetScrollX = ctx.scrollX;
        ctx.focusMermaidOnNextLayout = false;
    }
    if (renderedBounds) {
        *renderedBounds =
            D2D1::RectF(diagramLeft, diagramTop, diagramRight, diagramBottom);
    }
    y = diagramBottom + 24.0f * scale;
    return true;
}

// --- extended Mermaid diagram families (sequence, pie, state, ...) ---

static void rgbToHsl(float r, float g, float b, float& h, float& s, float& l) {
    float maxC = std::max(r, std::max(g, b));
    float minC = std::min(r, std::min(g, b));
    l = (maxC + minC) * 0.5f;
    if (maxC == minC) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    float d = maxC - minC;
    s = l > 0.5f ? d / (2.0f - maxC - minC) : d / (maxC + minC);
    if (maxC == r) {
        h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    } else if (maxC == g) {
        h = (b - r) / d + 2.0f;
    } else {
        h = (r - g) / d + 4.0f;
    }
    h /= 6.0f;
}

static float hueChannel(float p, float q, float t) {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

static void hslToRgb(float h, float s, float l, float& r, float& g, float& b) {
    if (s == 0.0f) {
        r = g = b = l;
        return;
    }
    float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
    float p = 2.0f * l - q;
    r = hueChannel(p, q, h + 1.0f / 3.0f);
    g = hueChannel(p, q, h);
    b = hueChannel(p, q, h - 1.0f / 3.0f);
}

// Categorical palette derived from the theme accent: golden-angle hue steps
// keep neighboring series distinct in any theme
static D2D1_COLOR_F diagramSeriesColor(const MarkdownContext& ctx, int index) {
    float h, s, l;
    rgbToHsl(ctx.theme.accent.r, ctx.theme.accent.g, ctx.theme.accent.b,
             h, s, l);
    h = std::fmod(h + index * 0.38197f, 1.0f);
    s = ctx.theme.isDark ? 0.42f : 0.48f;
    l = ctx.theme.isDark ? 0.60f : 0.52f;
    float r, g, b;
    hslToRgb(h, s, l, r, g, b);
    return D2D1::ColorF(r, g, b, 1.0f);
}

D2D1_COLOR_F resolveDiagramRoleImpl(const MarkdownContext& ctx,
                                const mermaidext::Prim& prim,
                                mermaidext::Role role) {
    int seriesIndex = prim.seriesIndex;
    D2D1_COLOR_F color = ctx.theme.text;
    switch (role) {
        case mermaidext::Role::Text:
            color = ctx.theme.text;
            break;
        case mermaidext::Role::Muted:
            color = ctx.theme.text;
            color.a = ctx.theme.isDark ? 0.72f : 0.62f;
            break;
        case mermaidext::Role::Stroke:
            color = ctx.theme.accent;
            break;
        case mermaidext::Role::Fill:
            color = ctx.theme.codeBackground;
            break;
        case mermaidext::Role::Accent:
            color = ctx.theme.accent;
            break;
        case mermaidext::Role::AccentSoft:
            color = ctx.theme.accent;
            color.a = ctx.theme.isDark ? 0.20f : 0.13f;
            break;
        case mermaidext::Role::Background:
            color = ctx.theme.background;
            break;
        case mermaidext::Role::Series:
            color = diagramSeriesColor(ctx, seriesIndex);
            break;
        case mermaidext::Role::SeriesSoft:
            color = diagramSeriesColor(ctx, seriesIndex);
            color.a = 0.30f;
            break;
        case mermaidext::Role::Custom:
            color = D2D1::ColorF(prim.customR, prim.customG, prim.customB,
                                 prim.customA);
            break;
        case mermaidext::Role::None:
            color.a = 0.0f;
            break;
    }
    return color;
}

// Per-layout-pass cache of text formats for the diagram text styles
struct DiagramFormats {
    MarkdownContext& ctx;
    std::map<int, IDWriteTextFormat*> formats;

    explicit DiagramFormats(MarkdownContext& context) : ctx(context) {}
    DiagramFormats(const DiagramFormats&) = delete;
    DiagramFormats& operator=(const DiagramFormats&) = delete;
    ~DiagramFormats() {
        for (auto& entry : formats) {
            if (entry.second) entry.second->Release();
        }
    }

    IDWriteTextFormat* get(const mermaidext::TextStyle& style, float scale) {
        int key = (style.bold ? 1 : 0) | (style.italic ? 2 : 0) |
                  (style.mono ? 4 : 0) |
                  (static_cast<int>(style.scale * 100.0f + 0.5f) << 3);
        auto found = formats.find(key);
        if (found != formats.end()) return found->second;

        const wchar_t* family =
            style.mono ? ctx.theme.codeFontFamily : ctx.theme.fontFamily;
        float size = (style.mono ? 13.0f : 14.0f) * scale * style.scale;
        IDWriteTextFormat* format = nullptr;
        ctx.dwriteFactory->CreateTextFormat(
            family, nullptr,
            style.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                       : DWRITE_FONT_WEIGHT_NORMAL,
            style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format);
        formats[key] = format;
        return format;
    }
};

static IDWriteTextLayout* createDiagramTextLayout(
        MarkdownContext& ctx, DiagramFormats& formats, const std::wstring& text,
        const mermaidext::TextStyle& style, float scale, float width,
        float height, int alignH, int alignV) {
    IDWriteTextFormat* format = formats.get(style, scale);
    if (!format || text.empty()) return nullptr;
    IDWriteTextLayout* layout = nullptr;
    ctx.dwriteFactory->CreateTextLayout(
        text.data(), static_cast<UINT32>(text.size()), format,
        std::max(width, 1.0f), std::max(height, 1.0f), &layout);
    if (!layout) return nullptr;
    layout->SetTextAlignment(alignH < 0 ? DWRITE_TEXT_ALIGNMENT_LEADING
                             : alignH > 0 ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                          : DWRITE_TEXT_ALIGNMENT_CENTER);
    layout->SetParagraphAlignment(alignV < 0
                                      ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                                  : alignV > 0 ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                               : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (ctx.fontFallback) {
        IDWriteTextLayout2* layout2 = nullptr;
        if (SUCCEEDED(layout->QueryInterface(
                __uuidof(IDWriteTextLayout2),
                reinterpret_cast<void**>(&layout2)))) {
            layout2->SetFontFallback(ctx.fontFallback);
            layout2->Release();
        }
    }
    return layout;
}

static ID2D1PathGeometry* buildPolygonGeometry(
        MarkdownContext& ctx, const std::vector<mermaidext::Point>& points,
        float originX, float originY) {
    if (points.size() < 3) return nullptr;
    ID2D1PathGeometry* geometry = nullptr;
    if (FAILED(ctx.d2dFactory->CreatePathGeometry(&geometry)) || !geometry) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return nullptr;
    }
    sink->BeginFigure(
        D2D1::Point2F(points[0].x - originX, points[0].y - originY),
        D2D1_FIGURE_BEGIN_FILLED);
    for (size_t i = 1; i < points.size(); i++) {
        sink->AddLine(
            D2D1::Point2F(points[i].x - originX, points[i].y - originY));
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    sink->Release();
    return geometry;
}

static ID2D1PathGeometry* buildSliceGeometry(MarkdownContext& ctx, float radius,
                                             float a0, float a1) {
    // Local space: circle center at (radius, radius)
    ID2D1PathGeometry* geometry = nullptr;
    if (FAILED(ctx.d2dFactory->CreatePathGeometry(&geometry)) || !geometry) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return nullptr;
    }
    float cx = radius, cy = radius;
    D2D1_POINT_2F start =
        D2D1::Point2F(cx + radius * std::cos(a0), cy + radius * std::sin(a0));
    D2D1_POINT_2F end =
        D2D1::Point2F(cx + radius * std::cos(a1), cy + radius * std::sin(a1));
    float sweep = a1 - a0;
    if (sweep >= 6.28318f - 0.0001f) {
        // Full circle: two half arcs
        sink->BeginFigure(start, D2D1_FIGURE_BEGIN_FILLED);
        D2D1_POINT_2F opposite = D2D1::Point2F(
            cx + radius * std::cos(a0 + 3.14159f),
            cy + radius * std::sin(a0 + 3.14159f));
        D2D1_ARC_SEGMENT half1 = {
            opposite, {radius, radius}, 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL};
        D2D1_ARC_SEGMENT half2 = {
            start, {radius, radius}, 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL};
        sink->AddArc(half1);
        sink->AddArc(half2);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    } else {
        sink->BeginFigure(D2D1::Point2F(cx, cy), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(start);
        D2D1_ARC_SEGMENT arc = {
            end, {radius, radius}, 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
            sweep > 3.14159f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL};
        sink->AddArc(arc);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    sink->Close();
    sink->Release();
    return geometry;
}

bool layoutMermaidExtDiagram(MarkdownContext& ctx, mermaidext::Kind kind,
                                    const std::string& source,
                                    size_t sourceOffset, float& y,
                                    float indent, float maxWidth,
                                    D2D1_RECT_F* renderedBounds,
                                    float scaleMul) {
    float scale = ctx.contentScale * ctx.zoomFactor * scaleMul;
    DiagramFormats formats(ctx);

    auto measureFn = [&](const std::string& text,
                         const mermaidext::TextStyle& style,
                         float wrapWidth) -> mermaidext::Size {
        if (text.empty()) return {};
        std::wstring wide = toWide(text);
        IDWriteTextLayout* layout = createDiagramTextLayout(
            ctx, formats, wide, style, scale,
            wrapWidth > 0.0f ? wrapWidth : kHugeWidth, kHugeWidth, -1, -1);
        if (!layout) return {};
        if (wrapWidth <= 0.0f) {
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        layout->Release();
        return {metrics.widthIncludingTrailingWhitespace, metrics.height};
    };

    mermaidext::Built built =
        mermaidext::build(kind, source, measureFn, scale);
    if (!built.ok || built.prims.empty()) return false;

    float baseX = indent;
    if (built.width < maxWidth) {
        baseX += (maxWidth - built.width) * 0.5f;
    }
    float baseY = y + 10.0f * scale;

    if (sourceOffset != SIZE_MAX) {
        if (ctx.scrollAnchors.empty() ||
            ctx.scrollAnchors.back().sourceOffset < sourceOffset) {
            ctx.scrollAnchors.push_back({sourceOffset, baseY});
        }
    }

    // Text prims are appended to docText in reading order so selection
    // sweeps the diagram top-to-bottom
    std::vector<const mermaidext::Prim*> textPrims;

    for (const auto& prim : built.prims) {
        float x1 = baseX + prim.x1, y1 = baseY + prim.y1;
        float x2 = baseX + prim.x2, y2 = baseY + prim.y2;
        D2D1_COLOR_F fill = resolveDiagramRoleImpl(ctx, prim, prim.fill);
        D2D1_COLOR_F stroke = resolveDiagramRoleImpl(ctx, prim, prim.stroke);
        switch (prim.type) {
            case mermaidext::PrimType::Rect:
            case mermaidext::PrimType::RoundRect:
            case mermaidext::PrimType::Ellipse: {
                LayoutShape shape;
                shape.type =
                    prim.type == mermaidext::PrimType::Rect
                        ? LayoutShapeType::Rectangle
                    : prim.type == mermaidext::PrimType::RoundRect
                        ? LayoutShapeType::RoundedRectangle
                        : LayoutShapeType::Ellipse;
                shape.rect = D2D1::RectF(x1, y1, x2, y2);
                shape.fill = fill;
                shape.stroke = stroke;
                shape.strokeWidth = prim.strokeWidth;
                shape.radius = prim.radius;
                ctx.layoutShapes.push_back(shape);
                break;
            }
            case mermaidext::PrimType::Line: {
                LayoutConnector connector;
                connector.color = stroke;
                connector.stroke = prim.strokeWidth;
                connector.dashed = prim.dashed;
                connector.arrowSize = 8.0f * scale;
                connector.directed = prim.openArrow;
                float endX = x2, endY = y2;
                if (prim.arrow) {
                    // Filled triangle head: shorten the line, add a polygon
                    float dx = x2 - x1, dy = y2 - y1;
                    float length = std::sqrt(dx * dx + dy * dy);
                    if (length > 0.01f) {
                        dx /= length;
                        dy /= length;
                        float head = 9.0f * scale;
                        float wing = 4.5f * scale;
                        endX = x2 - dx * head * 0.7f;
                        endY = y2 - dy * head * 0.7f;
                        std::vector<mermaidext::Point> tri = {
                            {x2, y2},
                            {x2 - dx * head + dy * wing,
                             y2 - dy * head - dx * wing},
                            {x2 - dx * head - dy * wing,
                             y2 - dy * head + dx * wing},
                        };
                        float minX = std::min({tri[0].x, tri[1].x, tri[2].x});
                        float minY = std::min({tri[0].y, tri[1].y, tri[2].y});
                        float maxX = std::max({tri[0].x, tri[1].x, tri[2].x});
                        float maxY = std::max({tri[0].y, tri[1].y, tri[2].y});
                        LayoutShape triangle;
                        triangle.type = LayoutShapeType::Path;
                        triangle.rect = D2D1::RectF(minX, minY, maxX, maxY);
                        triangle.fill = stroke;
                        triangle.stroke.a = 0.0f;
                        triangle.geometry =
                            buildPolygonGeometry(ctx, tri, minX, minY);
                        ctx.layoutShapes.push_back(triangle);
                    }
                }
                connector.points = {D2D1::Point2F(x1, y1),
                                    D2D1::Point2F(endX, endY)};
                connector.bounds = D2D1::RectF(
                    std::min(x1, x2) - 10.0f * scale,
                    std::min(y1, y2) - 10.0f * scale,
                    std::max(x1, x2) + 10.0f * scale,
                    std::max(y1, y2) + 10.0f * scale);
                ctx.layoutConnectors.push_back(std::move(connector));
                break;
            }
            case mermaidext::PrimType::Polygon: {
                if (prim.pts.size() < 3) break;
                std::vector<mermaidext::Point> shifted = prim.pts;
                float minX = shifted[0].x, minY = shifted[0].y;
                float maxX = minX, maxY = minY;
                for (auto& point : shifted) {
                    point.x += baseX;
                    point.y += baseY;
                }
                minX = maxX = shifted[0].x;
                minY = maxY = shifted[0].y;
                for (const auto& point : shifted) {
                    minX = std::min(minX, point.x);
                    minY = std::min(minY, point.y);
                    maxX = std::max(maxX, point.x);
                    maxY = std::max(maxY, point.y);
                }
                LayoutShape shape;
                shape.type = LayoutShapeType::Path;
                shape.rect = D2D1::RectF(minX, minY, maxX, maxY);
                shape.fill = fill;
                shape.stroke = stroke;
                shape.strokeWidth = prim.strokeWidth;
                shape.geometry = buildPolygonGeometry(ctx, shifted, minX, minY);
                ctx.layoutShapes.push_back(shape);
                break;
            }
            case mermaidext::PrimType::Slice: {
                LayoutShape shape;
                shape.type = LayoutShapeType::Path;
                shape.rect = D2D1::RectF(
                    x1 - prim.radius, y1 - prim.radius,
                    x1 + prim.radius, y1 + prim.radius);
                shape.fill = fill;
                shape.stroke = stroke;
                shape.strokeWidth = prim.strokeWidth;
                shape.geometry =
                    buildSliceGeometry(ctx, prim.radius, prim.a0, prim.a1);
                ctx.layoutShapes.push_back(shape);
                break;
            }
            case mermaidext::PrimType::Text:
                textPrims.push_back(&prim);
                break;
        }
    }

    std::stable_sort(textPrims.begin(), textPrims.end(),
                     [](const mermaidext::Prim* a, const mermaidext::Prim* b) {
                         if (std::abs(a->y1 - b->y1) > kLineBucketTolerance) {
                             return a->y1 < b->y1;
                         }
                         return a->x1 < b->x1;
                     });
    for (const mermaidext::Prim* prim : textPrims) {
        std::wstring wide = toWide(prim->text);
        if (wide.empty()) continue;
        D2D1_RECT_F rect = D2D1::RectF(baseX + prim->x1, baseY + prim->y1,
                                       baseX + prim->x2, baseY + prim->y2);
        // Slight width slack: boxes are sized from measured text, and
        // re-wrapping at the exact measured width can push the last word
        // (or a CJK character) onto a phantom second line
        IDWriteTextLayout* layout = createDiagramTextLayout(
            ctx, formats, wide, prim->style, scale,
            rect.right - rect.left + 2.5f, rect.bottom - rect.top + 2.0f,
            prim->alignH, prim->alignV);
        if (!layout) continue;
        LayoutInfo info;
        info.layout = layout;
        info.utf16ToUtf8 = buildUtf8OffsetTable(prim->text, wide);
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        info.width = metrics.widthIncludingTrailingWhitespace;
        info.height = metrics.height;
        size_t docStart = ctx.docText.size();
        ctx.docText += prim->text;
        addTextRun(ctx, std::move(info),
                   D2D1::Point2F(rect.left, rect.top), rect,
                   resolveDiagramRoleImpl(ctx, *prim, prim->fill),
                   docStart, prim->text.size(), true);
        ctx.docText += "\n";
    }
    ctx.docText += "\n";

    float diagramRight = baseX + built.width;
    float diagramBottom = baseY + built.height;
    ctx.contentWidth = std::max(ctx.contentWidth,
                                diagramRight + 40.0f * scale);
    if (renderedBounds) {
        *renderedBounds =
            D2D1::RectF(baseX, baseY, diagramRight, diagramBottom);
    }
    y = diagramBottom + 24.0f * scale;
    return true;
}

