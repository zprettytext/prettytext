#include "MarkdownLayoutInternal.h"

void layoutCodeBlock(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    // Collect the source text. Markdown fences give Text children directly;
    // HTML <pre><code> may wrap it (collect recursively so both work).
    std::string code;
    size_t codeSrcStart = SIZE_MAX;
    std::function<void(const ElementPtr&)> collectText = [&](const ElementPtr& e) {
        if (!e) return;
        if (e->type == ElementType::Text) {
            if (codeSrcStart == SIZE_MAX && e->sourceOffset != SIZE_MAX) {
                codeSrcStart = e->sourceOffset;
            }
            code += e->text;
            return;
        }
        for (const auto& child : e->children) collectText(child);
    };
    for (const auto& child : elem->children) collectText(child);
    if (codeSrcStart == SIZE_MAX) {
        codeSrcStart = elem->sourceOffset;
    }

    std::string languageName = elem->language;
    std::transform(
        languageName.begin(), languageName.end(), languageName.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (languageName == "mermaid") {
        D2D1_RECT_F renderedBounds{};
        mermaidext::Kind kind = mermaidext::detectKind(code);
        unsigned fitKey = 0x80000000u | ctx.layoutDiagramSeq++;
        bool fitActive = fitBlockEnabled(ctx, fitKey);
        bool fitCandidate = false;
        bool rendered = false;
        LayoutSnapshot preSnap = takeSnapshot(ctx);
        float preY = y;
        float scaleMul = 1.0f;
        // Label re-wrapping makes width nonlinear in scale, so fitting
        // shrinks iteratively from the measured bounds of each pass
        for (int pass = 0; pass < 4; pass++) {
            if (kind == mermaidext::Kind::Flowchart) {
                rendered = layoutMermaidDiagram(
                    ctx, code, elem->sourceOffset, y, indent, maxWidth,
                    &renderedBounds, scaleMul);
            } else if (kind != mermaidext::Kind::None) {
                rendered = layoutMermaidExtDiagram(
                    ctx, kind, code, elem->sourceOffset, y, indent, maxWidth,
                    &renderedBounds, scaleMul);
            }
            if (!rendered) break;
            float renderedW = renderedBounds.right - indent;
            if (renderedW > maxWidth + 1.0f) {
                if (pass == 0) fitCandidate = true;
                if (fitActive && scaleMul > 0.15f) {
                    scaleMul = std::max(
                        0.15f, scaleMul * (maxWidth / renderedW) * 0.98f);
                    rollbackTo(ctx, preSnap);
                    y = preY;
                    continue;
                }
            }
            break;
        }
        if (rendered) {
            CodeBlockInfo info;
            info.bounds = renderedBounds;
            info.codeText = toWide(code);
            info.isDiagram = true;
            info.fitKey = fitKey;
            info.fitCandidate = fitCandidate || fitActive;
            info.fitActive = fitActive;
            ctx.codeBlocks.push_back(std::move(info));
            return;
        }
        rollbackTo(ctx, preSnap);
        y = preY;
    }

    std::wstring langHint = toWide(elem->language);
    int language = detectLanguage(langHint);

    float scale = ctx.contentScale * ctx.zoomFactor;
    float lineHeight = 20.0f * scale;
    float padding = 12.0f * scale;

    // A terminal newline ends the last row; it does not start another.
    // Count earlier blank rows normally and keep the empty-block minimum.
    int lineCount = (code.empty() || code.back() != '\n') ? 1 : 0;
    for (char c : code) if (c == '\n') lineCount++;

    ctx.docText += "\n";

    float blockHeight = lineCount * lineHeight + padding * 2;
    size_t bgRectIndex = ctx.layoutRects.size();
    // Peeking a plain-text file: the panel already frames the content,
    // so the whole-file wrapper block skips its own card
    bool frameless = ctx.peekFrameless;
    if (!frameless) {
        ctx.layoutRects.push_back({D2D1::RectF(indent, y, indent + maxWidth, y + blockHeight),
                                   ctx.theme.codeBackground});
    }

    std::wstring wcode = toWide(code);
    std::vector<uint32_t> utf8CodeTable = buildUtf8OffsetTable(code, wcode);

    // Track code block for copy button
    ctx.codeBlocks.push_back({
        D2D1::RectF(indent, y, indent + maxWidth, y + blockHeight),
        wcode
    });
    float textY = y + padding;
    SyntaxState syntaxState;
    size_t codeDocStart = ctx.docText.size();
    size_t lineStart = 0;
    float maxLineWidth = 0.0f;

    while (lineStart < wcode.length()) {
        size_t lineEnd = wcode.find(L'\n', lineStart);
        if (lineEnd == std::wstring::npos) lineEnd = wcode.length();

        std::wstring wline = wcode.substr(lineStart, lineEnd - lineStart);
        if (!wline.empty() && wline.back() == L'\r') wline.pop_back();

        size_t utf8LineStart = utf8CodeTable[lineStart];
        size_t utf8LineEnd = utf8CodeTable[lineEnd];
        std::string utf8Line = code.substr(utf8LineStart, utf8LineEnd - utf8LineStart);
        if (!utf8Line.empty() && utf8Line.back() == '\r') utf8Line.pop_back();
        size_t lineDocStart = codeDocStart + utf8LineStart;
        float lineWidth = 0.0f;
        size_t lineRun = (size_t)-1;

        if (language > 0) {
            std::vector<SyntaxToken> tokens = tokenizeLine(wline, language, syntaxState);
            float tokenX = indent + padding;

            // Merge consecutive same-color tokens into one layout — a line
            // typically collapses to a handful of color runs instead of one
            // IDWriteTextLayout per token.
            size_t ti = 0;
            while (ti < tokens.size()) {
                if (tokens[ti].text.empty()) { ti++; continue; }

                D2D1_COLOR_F runColor = getTokenColor(ctx.theme, tokens[ti].tokenType);
                std::wstring_view runText = tokens[ti].text;
                size_t tj = ti + 1;
                while (tj < tokens.size()) {
                    const auto& next = tokens[tj];
                    if (next.text.empty()) { tj++; continue; }
                    D2D1_COLOR_F c = getTokenColor(ctx.theme, next.tokenType);
                    bool sameColor = c.r == runColor.r && c.g == runColor.g &&
                                     c.b == runColor.b && c.a == runColor.a;
                    // Tokens are views into wline; only merge physically
                    // adjacent ones so the combined view stays valid
                    bool adjacent = next.text.data() == runText.data() + runText.size();
                    if (!sameColor || !adjacent) break;
                    runText = std::wstring_view(runText.data(), runText.size() + next.text.size());
                    tj++;
                }

                LayoutInfo info = createLayout(ctx, runText, toUtf8(std::wstring(runText)), ctx.codeFormat, lineHeight, ctx.codeTypography);
                float runWidth = info.width;

                D2D1_POINT_2F pos = D2D1::Point2F(tokenX, textY);
                D2D1_RECT_F bounds = D2D1::RectF(tokenX, textY, tokenX + runWidth, textY + lineHeight);
                addTextRun(ctx, std::move(info), pos, bounds, runColor,
                           lineDocStart, 0, false);

                tokenX += runWidth;
                lineWidth += runWidth;
                ti = tj;
            }
        } else {
            LayoutInfo info = createLayout(ctx, wline, utf8Line, ctx.codeFormat, lineHeight, ctx.codeTypography);
            lineWidth = info.width;
            D2D1_POINT_2F pos = D2D1::Point2F(indent + padding, textY);
            D2D1_RECT_F bounds = D2D1::RectF(indent + padding, textY,
                                             indent + padding + lineWidth, textY + lineHeight);
            size_t runsBefore = ctx.layoutTextRuns.size();
            addTextRun(ctx, std::move(info), pos, bounds, ctx.theme.code,
                       lineDocStart, utf8Line.size(), false);
            if (ctx.layoutTextRuns.size() > runsBefore) {
                lineRun = ctx.layoutTextRuns.size() - 1;
            }
        }

        if (!wline.empty()) {
            D2D1_RECT_F lineBounds = D2D1::RectF(indent + padding, textY,
                indent + padding + lineWidth, textY + lineHeight);
            // Syntax-highlighted lines have no single covering layout;
            // monospace interpolation stays accurate there
            addTextRect(ctx, lineBounds, lineDocStart, utf8Line.size(), lineRun);
            // Source mapping so a source selection maps into the code block.
            if (codeSrcStart != SIZE_MAX && !ctx.textRects.empty()) {
                auto& tr        = ctx.textRects.back();
                tr.sourceStart  = codeSrcStart + utf8LineStart;
                tr.sourceLength = utf8Line.size();
            }
        }

        maxLineWidth = std::max(maxLineWidth, lineWidth);
        textY += lineHeight;
        if (lineEnd == wcode.length()) break;
        lineStart = lineEnd + 1;
    }

    // Long code lines used to be clipped at the block edge with no way to
    // reach them — extend the block background and the document width so
    // wide code participates in horizontal scrolling like diagrams do
    float widestExtent = maxLineWidth + padding * 2;
    if (widestExtent > maxWidth) {
        if (!frameless) {
            ctx.layoutRects[bgRectIndex].rect.right = indent + widestExtent;
        }
        ctx.contentWidth = std::max(ctx.contentWidth, indent + widestExtent);
    }

    ctx.docText += code;
    ctx.docText += "\n\n";
    y += blockHeight + 14 * scale;
}

void layoutBlockquote(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    float scale = ctx.contentScale * ctx.zoomFactor;
    float quoteIndent = 20.0f * scale;
    float startY = y;
    const LayoutSnapshot contentStart = takeSnapshot(ctx);

    // GitHub alert callouts: accent-colored bar plus a bold title line.
    // Colors are github.com's light/dark alert accents, picked by theme.
    static const struct {
        const wchar_t* title;
        uint32_t light;
        uint32_t dark;
    } ALERT_STYLES[] = {
        {L"\u24D8  Note",            0x0969DA, 0x4493F8},  // circled info
        {L"\U0001F4A1\uFE0E  Tip",   0x1A7F37, 0x3FB950},  // bulb, text presentation
        {L"\u2757\uFE0E  Important", 0x8250DF, 0xAB7DF8},  // exclamation
        {L"\u26A0\uFE0E  Warning",   0x9A6700, 0xD29922},  // warning triangle
        {L"\u26D4\uFE0E  Caution",   0xCF222E, 0xF85149},  // no-entry
    };

    D2D1_COLOR_F barColor = ctx.theme.blockquoteBorder;
    if (elem->alertKind >= 1 && elem->alertKind <= 5) {
        const auto& style = ALERT_STYLES[elem->alertKind - 1];
        barColor = hexColor(ctx.theme.isDark ? style.dark : style.light);

        std::wstring title = style.title;
        LayoutInfo info = createLayout(ctx, title, toUtf8(title), ctx.textFormat, 24.0f, ctx.bodyTypography);
        if (info.layout) {
            DWRITE_TEXT_RANGE range = {0, (UINT32)title.length()};
            info.layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, range);
        }
        D2D1_POINT_2F pos = D2D1::Point2F(indent + quoteIndent, y);
        D2D1_RECT_F bounds = D2D1::RectF(indent + quoteIndent, y,
                                         indent + maxWidth, y + 24 * scale);
        addTextRun(ctx, std::move(info), pos, bounds, barColor, 0, 0, false);
        y += 30 * scale;
    }

    for (const auto& child : elem->children) {
        layoutElement(ctx, child, y, indent + quoteIndent, maxWidth - quoteIndent);
    }

    // Child layout advances y past its trailing margin. Keep that spacing
    // outside the bar, without moving the next block. Use retained content
    // bounds so nested quotes, code padding, tables and math stay covered.
    float contentBottom = startY;
    for (size_t i = contentStart.textRuns; i < ctx.layoutTextRuns.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.layoutTextRuns[i].bounds.bottom);
    for (size_t i = contentStart.textRects; i < ctx.textRects.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.textRects[i].rect.bottom);
    for (size_t i = contentStart.rects; i < ctx.layoutRects.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.layoutRects[i].rect.bottom);
    for (size_t i = contentStart.lines; i < ctx.layoutLines.size(); ++i) {
        const auto& line = ctx.layoutLines[i];
        contentBottom = std::max(contentBottom, std::max(line.p1.y, line.p2.y) + line.stroke / 2);
    }
    for (size_t i = contentStart.shapes; i < ctx.layoutShapes.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.layoutShapes[i].rect.bottom);
    for (size_t i = contentStart.connectors; i < ctx.layoutConnectors.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.layoutConnectors[i].bounds.bottom);
    for (size_t i = contentStart.bitmaps; i < ctx.layoutBitmaps.size(); ++i)
        contentBottom = std::max(contentBottom, ctx.layoutBitmaps[i].destRect.bottom);

    ctx.layoutRects.push_back({D2D1::RectF(indent, startY, indent + 4, std::min(y, contentBottom)), barColor});
}

void layoutList(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    float scale = ctx.contentScale * ctx.zoomFactor;
    float listIndent = 24.0f * scale;
    int itemNum = elem->start;

    for (const auto& child : elem->children) {
        if (child->type != ElementType::ListItem) continue;

        if (child->isTask) {
            // Task item: a clickable checkbox replaces the bullet
            float box = 15.0f * scale;
            float boxX = indent + 1.0f * scale;
            float boxY = y + 4.0f * scale;
            D2D1_RECT_F boxRect = D2D1::RectF(boxX, boxY, boxX + box, boxY + box);
            if (child->taskChecked) {
                ctx.layoutRects.push_back({boxRect, ctx.theme.accent});
                D2D1_COLOR_F mark = ctx.theme.isDark
                    ? D2D1::ColorF(0.08f, 0.08f, 0.10f) : D2D1::ColorF(1, 1, 1);
                ctx.layoutLines.push_back({
                    D2D1::Point2F(boxX + box * 0.24f, boxY + box * 0.52f),
                    D2D1::Point2F(boxX + box * 0.44f, boxY + box * 0.74f),
                    mark, 2.0f * scale});
                ctx.layoutLines.push_back({
                    D2D1::Point2F(boxX + box * 0.44f, boxY + box * 0.74f),
                    D2D1::Point2F(boxX + box * 0.78f, boxY + box * 0.28f),
                    mark, 2.0f * scale});
            } else {
                D2D1_COLOR_F edge = ctx.theme.blockquoteBorder;
                float w = 1.2f * scale;
                ctx.layoutLines.push_back({{boxX, boxY}, {boxX + box, boxY}, edge, w});
                ctx.layoutLines.push_back({{boxX, boxY + box}, {boxX + box, boxY + box}, edge, w});
                ctx.layoutLines.push_back({{boxX, boxY}, {boxX, boxY + box}, edge, w});
                ctx.layoutLines.push_back({{boxX + box, boxY}, {boxX + box, boxY + box}, edge, w});
            }
            if (child->taskMarkOffset != SIZE_MAX) {
                ctx.taskRects.push_back({
                    D2D1::RectF(boxX - 4 * scale, boxY - 4 * scale,
                                boxX + box + 4 * scale, boxY + box + 4 * scale),
                    child->taskMarkOffset, child->taskChecked});
            }
        } else {
            std::wstring marker = elem->ordered ?
                std::to_wstring(itemNum++) + L"." : L"\x2022";

            LayoutInfo info = createLayout(ctx, marker, toUtf8(marker), ctx.textFormat, 24.0f, ctx.bodyTypography);
            D2D1_POINT_2F pos = D2D1::Point2F(indent, y);
            D2D1_RECT_F bounds = D2D1::RectF(indent, y, indent + listIndent, y + 24);
            addTextRun(ctx, std::move(info), pos, bounds, ctx.theme.text, 0, 0, false);
        }

        bool hasBlockChildren = false;
        for (const auto& itemChild : child->children) {
            if (itemChild->type == ElementType::Paragraph ||
                itemChild->type == ElementType::List ||
                itemChild->type == ElementType::CodeBlock ||
                itemChild->type == ElementType::BlockQuote) {
                hasBlockChildren = true;
                break;
            }
        }

        float itemStartY = y;
        if (hasBlockChildren) {
            std::vector<ElementPtr> inlineElements, blockElements;
            for (const auto& itemChild : child->children) {
                if (itemChild->type == ElementType::Paragraph ||
                    itemChild->type == ElementType::List ||
                    itemChild->type == ElementType::CodeBlock ||
                    itemChild->type == ElementType::BlockQuote) {
                    blockElements.push_back(itemChild);
                } else {
                    inlineElements.push_back(itemChild);
                }
            }

            if (!inlineElements.empty()) {
                layoutInlineContent(ctx, inlineElements, indent + listIndent, y,
                    maxWidth - listIndent, ctx.textFormat, ctx.theme.text);
            }

            for (const auto& blockChild : blockElements) {
                layoutElement(ctx, blockChild, y, indent + listIndent, maxWidth - listIndent);
            }
        } else {
            layoutInlineContent(ctx, child->children, indent + listIndent, y,
                maxWidth - listIndent, ctx.textFormat, ctx.theme.text);
        }

        ctx.docText += "\n\n";

        if (y < itemStartY + 28 * scale) {
            y = itemStartY + 28 * scale;
        }
    }
    y += 8 * scale;
}

// (AsyncImageResult is declared in MarkdownLayoutInternal.h.)

