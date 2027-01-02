#include "MarkdownLayoutInternal.h"

static void layoutTable(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    float scale = ctx.contentScale * ctx.zoomFactor;
    float cellPadding = 8.0f * scale;
    float fontSize = ctx.textFormat->GetFontSize();
    float lineHeight = fontSize * 1.7f;
    float minColWidth = 40.0f * scale;

    // Collect rows
    std::vector<Element*> rows;
    for (const auto& child : elem->children) {
        if (child->type == ElementType::TableRow) {
            rows.push_back(child.get());
        }
    }
    if (rows.empty()) return;

    // Determine column count
    int colCount = elem->col_count;
    if (colCount <= 0 && !rows.empty()) {
        colCount = (int)rows[0]->children.size();
    }
    if (colCount <= 0) return;

    // Place cells into a grid honouring colspan/rowspan (HTML tables). grid[r][c]
    // is the owning cell's index in rows[r]->children (-1 = empty); a cell is
    // drawn only at its origin. gridCols/Rows give the spans.
    std::vector<std::vector<int>> grid(rows.size(), std::vector<int>(colCount, -1));
    std::vector<std::vector<int>> gridCol(rows.size(), std::vector<int>(colCount, 0));
    std::vector<std::vector<int>> gridRow(rows.size(), std::vector<int>(colCount, 0));
    std::vector<std::vector<int>> gridCols(rows.size(), std::vector<int>(colCount, 1));
    std::vector<std::vector<int>> gridRows(rows.size(), std::vector<int>(colCount, 1));
    for (size_t r = 0; r < rows.size(); r++) {
        const auto& row = rows[r];
        int c = 0;
        for (size_t ci = 0; ci < row->children.size(); ci++) {
            while (c < colCount && grid[r][c] >= 0) c++;
            if (c >= colCount) break;
            const auto& cell = row->children[ci];
            const int cs = std::max(1, std::min(cell->colSpan, colCount - c));
            const int rs = std::max(1, std::min(cell->rowSpan, (int)rows.size() - (int)r));
            for (int dr = 0; dr < rs && r + dr < rows.size(); dr++) {
                for (int dc = 0; dc < cs && c + dc < colCount; dc++) {
                    grid[r + dr][c + dc] = (int)ci;
                    gridCol[r + dr][c + dc] = c;
                    gridRow[r + dr][c + dc] = (int)r;
                    gridCols[r + dr][c + dc] = cs;
                    gridRows[r + dr][c + dc] = rs;
                }
            }
            c += cs;
        }
    }
    auto isOrigin = [&](size_t r, int c) {
        return grid[r][c] >= 0 && gridRow[r][c] == (int)r && gridCol[r][c] == c;
    };
    auto cellAt = [&](size_t r, int c) -> const ElementPtr& {
        return rows[r]->children[grid[r][c]];
    };

    // Pass 1: Measure natural widths using plain text extraction (cheap, approximate)
    std::vector<float> colWidths(colCount, minColWidth);
    std::vector<float> rowHeights(rows.size(), lineHeight + cellPadding * 2);
    std::vector<std::vector<int>> cellAligns(rows.size(), std::vector<int>(colCount, 0));
    // Per-cell natural width + plain-text flag: a simple cell that fits its
    // final column is exactly one line tall, so the height-measuring trial
    // layout in pass 1b can be skipped for it entirely
    std::vector<std::vector<float>> cellNatural(rows.size(), std::vector<float>(colCount, 0.0f));
    std::vector<std::vector<uint8_t>> cellSimple(rows.size(), std::vector<uint8_t>(colCount, 0));

    // Width of a cell including every column it spans.
    auto spanWidth = [&](size_t r, int c) {
        float w = 0.0f;
        for (int k = 0; k < gridCols[r][c] && c + k < colCount; k++) {
            w += colWidths[c + k];
        }
        return w;
    };

    std::wstring tsv;  // per-cell plain text doubles as the copy payload
    for (size_t r = 0; r < rows.size(); r++) {
        const auto& row = rows[r];
        if (r > 0) tsv += L"\n";
        for (int c = 0; c < colCount; c++) {
            if (!isOrigin(r, c)) continue;
            const ElementPtr& cell = cellAt(r, c);
            cellAligns[r][c] = cell->align;

            // Extract plain text for width estimation
            std::wstring text;
            std::string textUtf8;
            std::function<void(const ElementPtr&)> extract = [&](const ElementPtr& e) {
                if (!e) return;
                if (e->type == ElementType::Text) {
                    text += toWide(e->text);
                    textUtf8 += e->text;
                } else for (const auto& ch : e->children) extract(ch);
            };
            for (const auto& ch : cell->children) extract(ch);

            if (c > 0) tsv += L"\t";
            std::wstring tsvCell = text;
            for (wchar_t& ch : tsvCell) {
                if (ch == L'\t' || ch == L'\n' || ch == L'\r') ch = L' ';
            }
            tsv += tsvCell;

            // Measure natural width THE WAY THE RENDERER SHAPES IT — same
            // typography and the language-aware font fallback. A raw
            // layout here picked a different CJK font than the renderer,
            // whose slightly wider advances then wrapped a "fitting" cell
            // one line past its measured row height (#148)
            bool isHeader = (r == 0);
            IDWriteTextFormat* fmt = isHeader ? ctx.boldFormat : ctx.textFormat;
            bool plainCell = cell->children.size() == 1 &&
                             cell->children[0]->type == ElementType::Text;
            float textWidth = 0;
            if (plainCell && !text.empty() && fmt) {
                LayoutInfo mi = createLayout(ctx, text, textUtf8, fmt, lineHeight,
                                             ctx.bodyTypography);
                textWidth = mi.width;
                if (mi.layout) mi.layout->Release();
            } else if (!cell->children.empty() && fmt) {
                // Styled cell: plain-text extraction lies about width —
                // inline code renders in the mono face plus a padded chip,
                // so an under-measured column
                // pushed chips past the table border. Lay the cell out at
                // unlimited width with the real renderer and take its
                // right edge (chip rects included), then roll back.
                LayoutSnapshot snap = takeSnapshot(ctx);
                float cy = 0.0f;
                layoutInlineContent(ctx, cell->children, 0.0f, cy,
                                    kHugeWidth, fmt, ctx.theme.text, {},
                                    lineHeight);
                float maxRight = 0.0f;
                for (size_t i = snap.textRuns; i < ctx.layoutTextRuns.size();
                     i++) {
                    maxRight = std::max(maxRight,
                                        ctx.layoutTextRuns[i].bounds.right);
                }
                for (size_t i = snap.rects; i < ctx.layoutRects.size(); i++) {
                    maxRight = std::max(maxRight,
                                        ctx.layoutRects[i].rect.right);
                }
                for (size_t i = snap.bitmaps; i < ctx.layoutBitmaps.size(); i++) {
                    maxRight = std::max(maxRight,
                                        ctx.layoutBitmaps[i].destRect.right);
                }
                rollbackTo(ctx, snap);
                textWidth = maxRight;
            }
            float needed = textWidth + cellPadding * 2 + 6.0f * scale;
            const int cs = gridCols[r][c];
            const float perCol = (needed - (cs - 1) * cellPadding) / (float)cs;
            for (int k = 0; k < cs && c + k < colCount; k++) {
                if (perCol > colWidths[c + k]) colWidths[c + k] = perCol;
            }
            cellNatural[r][c] = needed;
            cellSimple[r][c] = cell->children.size() == 1 &&
                               cell->children[0]->type == ElementType::Text;
        }
    }

    // Distribute widths like a browser's auto table layout: columns whose
    // natural width is under their fair share keep it untouched; only the
    // wide columns shrink, splitting the remaining space proportionally.
    // Pure proportional scaling starved narrow columns (a 3-character CJK
    // header ended up one character wide) while a single huge cell hogged
    // the row (#24).
    float totalWidth = 0;
    for (int c = 0; c < colCount; c++) totalWidth += colWidths[c];

    unsigned fitKey = 0x40000000u | ctx.layoutTableSeq++;
    bool fitCandidate = false;
    bool fitActive = fitBlockEnabled(ctx, fitKey);

    if (totalWidth > maxWidth && fitActive) {
        // Reserve room for padding and at least one full character before
        // distributing the remaining width. A dense table may still need
        // scrolling: negative/near-zero cell widths cannot wrap safely.
        const float floorTotal = minColWidth * colCount;
        const float available = std::max(0.0f, maxWidth - floorTotal);
        const float naturalExtra = totalWidth - floorTotal;
        for (int c = 0; c < colCount; c++) {
            colWidths[c] = minColWidth + (naturalExtra > 0.0f
                ? available * ((colWidths[c] - minColWidth) / naturalExtra) : 0.0f);
        }
        totalWidth = std::max(maxWidth, floorTotal);
        ctx.contentWidth = std::max(ctx.contentWidth, indent + totalWidth);
        fitCandidate = true;
    } else if (totalWidth > maxWidth) {
        // Floor: at least ~2.5 CJK glyphs per line so no column degenerates
        // into a vertical strip
        float minCol = std::max(minColWidth, fontSize * 2.5f + cellPadding * 2);
        std::vector<bool> fixed(colCount, false);
        float available = maxWidth;
        int unfixedCount = colCount;
        bool changed = true;
        while (changed && unfixedCount > 0) {
            changed = false;
            float fair = available / unfixedCount;
            for (int c = 0; c < colCount; c++) {
                if (!fixed[c] && colWidths[c] <= fair) {
                    fixed[c] = true;
                    available -= colWidths[c];
                    unfixedCount--;
                    changed = true;
                }
            }
        }
        if (unfixedCount > 0) {
            float naturalSum = 0;
            for (int c = 0; c < colCount; c++) {
                if (!fixed[c]) naturalSum += colWidths[c];
            }
            for (int c = 0; c < colCount; c++) {
                if (!fixed[c]) {
                    float w = (naturalSum > 0.0f)
                        ? available * (colWidths[c] / naturalSum)
                        : available / unfixedCount;
                    colWidths[c] = std::max(minCol, w);
                }
            }
        }
        totalWidth = 0;
        for (int c = 0; c < colCount; c++) totalWidth += colWidths[c];
        // Minimum widths can push past maxWidth; the table then joins
        // horizontal scrolling instead of squeezing columns unreadably
        // (the fit toggle uses a smaller floor)
        if (totalWidth > maxWidth + 1.0f) fitCandidate = true;
        ctx.contentWidth = std::max(ctx.contentWidth, indent + totalWidth);
    }

    // Pass 1b: Measure row heights via layoutInlineContent with snapshot-rollback
    for (size_t r = 0; r < rows.size(); r++) {
        float maxRowH = lineHeight + cellPadding * 2;
        bool isHeader = (r == 0);
        IDWriteTextFormat* fmt = isHeader ? ctx.boldFormat : ctx.textFormat;
        D2D1_COLOR_F textColor = isHeader ? ctx.theme.heading : ctx.theme.text;
        const auto& row = rows[r];

        for (int c = 0; c < colCount; c++) {
            if (!isOrigin(r, c)) continue;
            const ElementPtr& cell = cellAt(r, c);
            if (cell->children.empty()) continue;

            const float spanW = spanWidth(r, c);
            // A plain-text cell whose natural width fits the span is one line
            // tall — no trial layout needed (the common case)
            if (cellSimple[r][c] && cellNatural[r][c] <= spanW) continue;

            float cellW = spanW - cellPadding * 2;
            LayoutSnapshot snap = takeSnapshot(ctx);
            float cellY = 0.0f;
            layoutInlineContent(ctx, cell->children, 0.0f, cellY, cellW,
                                fmt, textColor, {}, lineHeight);
            rollbackTo(ctx, snap);

            float h = cellY + cellPadding * 2;
            const int rs = gridRows[r][c];  // a rowspan cell spans several rows
            h /= (float)rs;
            if (h > maxRowH) maxRowH = h;
        }
        rowHeights[r] = maxRowH;
    }

    // The Table element itself never receives a sourceOffset (the parser
    // stamps the deepest element at text time), so the table's source
    // anchor is its first text-bearing descendant - the same convention
    // the in-place cell editor's source parser assumes (#148)
    size_t tableSrc = SIZE_MAX;
    {
        std::function<void(const ElementPtr&)> firstSrc =
            [&](const ElementPtr& e) {
                if (!e || tableSrc != SIZE_MAX) return;
                if (e->sourceOffset != SIZE_MAX) {
                    tableSrc = e->sourceOffset;
                    return;
                }
                for (const auto& child : e->children) firstSrc(child);
            };
        for (const auto& child : elem->children) {
            firstSrc(child);
            if (tableSrc != SIZE_MAX) break;
        }
    }

    // Pass 2: Render cells via layoutInlineContent (produces real text runs, links, etc.)
    float tableStartY = y;
    D2D1_COLOR_F borderColor = themeSeparatorColor(ctx.theme);
    float borderStroke = 1.0f * scale;

    for (size_t r = 0; r < rows.size(); r++) {
        float cellX = indent;
        bool isHeader = (r == 0);
        const auto& row = rows[r];

        // Header row background
        if (isHeader) {
            D2D1_COLOR_F headerBg = ctx.theme.codeBackground;
            headerBg.a = 0.5f;
            ctx.layoutRects.push_back({D2D1::RectF(indent, y, indent + totalWidth, y + rowHeights[r]), headerBg});
        } else if (r % 2 == 0) {
            // Subtle alternating row background
            D2D1_COLOR_F altBg = ctx.theme.codeBackground;
            altBg.a = 0.15f;
            ctx.layoutRects.push_back({D2D1::RectF(indent, y, indent + totalWidth, y + rowHeights[r]), altBg});
        }

        for (int c = 0; c < colCount; c++) {
            const float colW = colWidths[c];
            if (!isOrigin(r, c)) { cellX += colW; continue; }
            const ElementPtr& cell = cellAt(r, c);
            const float spanW = spanWidth(r, c);
            IDWriteTextFormat* fmt = isHeader ? ctx.boldFormat : ctx.textFormat;
            D2D1_COLOR_F textColor = isHeader ? ctx.theme.heading : ctx.theme.text;

            // In-place editing (#148): the preview records every cell's
            // rect keyed by the table's source anchor plus row/col
            if (ctx.editMode && tableSrc != SIZE_MAX) {
                float spanH = 0.0f;
                for (int k = 0; k < gridRows[r][c] && r + k < rows.size(); k++) {
                    spanH += rowHeights[r + k];
                }
                ctx.tableCellRects.push_back(
                    {tableSrc, (int)r, (int)c,
                     D2D1::RectF(cellX, y, cellX + spanW, y + spanH)});
            }

            if (!cell->children.empty()) {
                float cellW = spanW - cellPadding * 2;
                float textX = cellX + cellPadding;

                // A cell spanning several rows is centred vertically across
                // them: measure its content first, then offset (padding is the
                // floor). Single-row cells keep the top-aligned position.
                float textY = y + cellPadding;
                if (gridRows[r][c] > 1) {
                    float spanH = 0.0f;
                    for (int k = 0; k < gridRows[r][c] && r + k < rows.size(); k++) {
                        spanH += rowHeights[r + k];
                    }
                    LayoutSnapshot probe = takeSnapshot(ctx);
                    float probeY = 0.0f;
                    layoutInlineContent(ctx, cell->children, 0.0f, probeY, cellW,
                                        fmt, textColor, {}, lineHeight);
                    rollbackTo(ctx, probe);
                    textY = y + (spanH - probeY) * 0.5f;
                    if (textY < y + cellPadding) textY = y + cellPadding;
                }

                int align = cellAligns[r][c];
                LayoutSnapshot cellSnap = takeSnapshot(ctx);

                layoutInlineContent(ctx, cell->children, textX, textY, cellW,
                                    fmt, textColor, {}, lineHeight);

                // Apply center/right alignment by shifting all new items
                if (align == 2 || align == 3) {
                    float maxRight = 0.0f;
                    for (size_t i = cellSnap.textRuns; i < ctx.layoutTextRuns.size(); i++) {
                        maxRight = std::max(maxRight, ctx.layoutTextRuns[i].bounds.right);
                    }
                    for (size_t i = cellSnap.bitmaps; i < ctx.layoutBitmaps.size(); i++) {
                        maxRight = std::max(maxRight, ctx.layoutBitmaps[i].destRect.right);
                    }
                    float contentW = maxRight - textX;
                    float dx = 0.0f;
                    if (align == 2) { // center
                        dx = (cellW - contentW) / 2.0f;
                    } else { // right
                        dx = cellW - contentW;
                    }
                    if (dx > 0.0f) {
                        shiftLayoutItems(ctx, cellSnap, dx);
                    }
                }
            }

            cellX += spanW;
        }
        ctx.docText += "\n";
        y += rowHeights[r];
    }

    // Merged cells must not have grid lines running through them.
    std::vector<bool> skipV(colCount + 1, false), skipH(rows.size() + 1, false);
    for (size_t r = 0; r < rows.size(); r++) {
        for (int c = 0; c < colCount; c++) {
            if (!isOrigin(r, c)) continue;
            for (int k = 1; k < gridCols[r][c] && c + k <= colCount; k++) {
                skipV[c + k] = true;
            }
            for (int k = 1; k < gridRows[r][c] && r + k <= rows.size(); k++) {
                skipH[r + k] = true;
            }
        }
    }

    // Grid lines: horizontal
    for (size_t r = 0; r <= rows.size(); r++) {
        if (r < skipH.size() && skipH[r]) continue;
        float lineY = tableStartY;
        for (size_t i = 0; i < r; i++) lineY += rowHeights[i];
        float stroke = (r == 1) ? borderStroke * 2 : borderStroke; // thicker after header
        ctx.layoutLines.push_back({D2D1::Point2F(indent, lineY),
                                   D2D1::Point2F(indent + totalWidth, lineY),
                                   borderColor, stroke});
    }

    // Grid lines: vertical
    {
        float tableEndY = tableStartY;
        for (size_t r = 0; r < rows.size(); r++) tableEndY += rowHeights[r];
        float vx = indent;
        for (int c = 0; c <= colCount; c++) {
            if (!skipV[c]) {
                ctx.layoutLines.push_back({D2D1::Point2F(vx, tableStartY),
                                           D2D1::Point2F(vx, tableEndY),
                                           borderColor, borderStroke});
            }
            if (c < colCount) vx += colWidths[c];
        }

        // Copy-as-TSV hover button hit region
        TableInfo info;
        info.bounds =
            D2D1::RectF(indent, tableStartY, indent + totalWidth, tableEndY);
        info.tsv = std::move(tsv);
        info.fitKey = fitKey;
        info.fitCandidate = fitCandidate || fitActive;
        info.fitActive = fitActive;
        info.sourceOffset = tableSrc;
        ctx.tableRects.push_back(std::move(info));
    }

    ctx.docText += "\n";
    y += 14 * scale;
}

static void layoutHorizontalRule(MarkdownContext& ctx, float& y, float indent, float maxWidth) {
    float scale = ctx.contentScale * ctx.zoomFactor;
    y += 16 * scale;
    ctx.layoutLines.push_back({D2D1::Point2F(indent, y),
                               D2D1::Point2F(indent + maxWidth, y),
                               themeSeparatorColor(ctx.theme), scale});
    y += 16 * scale;
}

static void layoutProperties(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    y = layoutFrontmatterStrip(ctx, elem->properties, indent, y, maxWidth,
                              ctx.contentScale * ctx.zoomFactor);
}

void layoutElement(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    if (!elem) return;

    switch (elem->type) {
        case ElementType::Properties:
            layoutProperties(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::Paragraph:
            layoutParagraph(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::Footnotes:
            layoutHorizontalRule(ctx, y, indent, maxWidth);
            for (const auto& child : elem->children) layoutElement(ctx, child, y, indent, maxWidth);
            break;
        case ElementType::FootnoteDefinition: {
            ctx.footnoteAnchors[elem->url] = y;
            auto label = std::make_shared<Element>(ElementType::Text);
            label->text = std::to_string(elem->level) + ".";
            float labelY = y;
            float inset = 32 * ctx.contentScale * ctx.zoomFactor;
            layoutInlineContent(ctx, {label}, indent, labelY, inset, ctx.textFormat, ctx.theme.text);
            for (const auto& child : elem->children) layoutElement(ctx, child, y, indent + inset, maxWidth - inset);
            break;
        }
        case ElementType::Heading:
            layoutHeading(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::CodeBlock:
            layoutCodeBlock(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::MermaidDiagram:
            if (!layoutMermaidDiagram(
                    ctx, elem->text, elem->sourceOffset, y, indent, maxWidth)) {
                ctx.focusMermaidOnNextLayout = false;
                auto fallback = std::make_shared<Element>(ElementType::CodeBlock);
                auto text = std::make_shared<Element>(ElementType::Text);
                text->text = elem->text;
                text->parent = fallback.get();
                fallback->children.push_back(std::move(text));
                fallback->sourceOffset = elem->sourceOffset;
                layoutCodeBlock(ctx, fallback, y, indent, maxWidth);
            }
            break;
        case ElementType::BlockQuote:
            layoutBlockquote(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::List:
            layoutList(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::HorizontalRule:
            layoutHorizontalRule(ctx, y, indent, maxWidth);
            break;
        case ElementType::Table:
            layoutTable(ctx, elem, y, indent, maxWidth);
            break;
        case ElementType::Details: {
            // First child is the <summary>; the rest is collapsible content.
            if (elem->children.empty()) break;
            float s = ctx.contentScale * ctx.zoomFactor;
            float marker = 18.0f * s;   // room for the disclosure triangle
            float summaryTop = y;
            size_t runsBefore = ctx.layoutTextRuns.size();
            layoutElement(ctx, elem->children.front(), y,
                          indent + marker, maxWidth - marker);
            if (y > summaryTop) {
                // The disclosure triangle is a small square in the marker
                // gutter, centred on the summary's first text line (not on the
                // whole row, which includes the paragraph's bottom spacing).
                float lineTop = summaryTop;
                float lineBottom = y;
                if (ctx.layoutTextRuns.size() > runsBefore) {
                    lineTop = ctx.layoutTextRuns[runsBefore].bounds.top;
                    lineBottom = ctx.layoutTextRuns[runsBefore].bounds.bottom;
                }
                float centerY = (lineTop + lineBottom) * 0.5f;
                float radius = 9.0f * s;
                D2D1_RECT_F button = D2D1::RectF(
                    indent, centerY - radius, indent + radius * 2.0f,
                    centerY + radius);
                ctx.detailsRects.push_back(
                    {D2D1::RectF(indent, summaryTop, indent + maxWidth, y),
                     button, elem.get(), elem->expanded});
            }
            if (elem->expanded) {
                for (size_t i = 1; i < elem->children.size(); i++) {
                    layoutElement(ctx, elem->children[i], y, indent, maxWidth);
                }
            }
            break;
        }
        case ElementType::HtmlBlock: {
            // HtmlBlock can contain both block elements (Paragraph, List, etc.)
            // and inline elements (Text, Ruby, Link, etc.). Collect consecutive
            // inline children and render them through layoutInlineContent.
            std::vector<ElementPtr> inlineBuffer;
            auto flushInline = [&]() {
                if (!inlineBuffer.empty()) {
                    layoutInlineContent(ctx, inlineBuffer, indent, y, maxWidth,
                                        ctx.textFormat, ctx.theme.text);
                    ctx.docText += "\n\n";
                    float s = ctx.contentScale * ctx.zoomFactor;
                    y += 14 * s;
                    inlineBuffer.clear();
                }
            };
            for (const auto& child : elem->children) {
                bool isBlock = (child->type == ElementType::Paragraph ||
                                child->type == ElementType::Heading ||
                                child->type == ElementType::CodeBlock ||
                                child->type == ElementType::BlockQuote ||
                                child->type == ElementType::List ||
                                child->type == ElementType::HorizontalRule ||
                                child->type == ElementType::HtmlBlock ||
                                child->type == ElementType::Table ||
                                child->type == ElementType::Details);
                if (isBlock) {
                    flushInline();
                    layoutElement(ctx, child, y, indent, maxWidth);
                } else {
                    inlineBuffer.push_back(child);
                }
            }
            flushInline();
            break;
        }
        default:
            for (const auto& child : elem->children) {
                layoutElement(ctx, child, y, indent, maxWidth);
            }
            break;
    }
}

// Find first valid sourceOffset in an element subtree
