#include "MarkdownLayoutInternal.h"

void layoutInlineContent(MarkdownContext& ctx, const std::vector<ElementPtr>& elements,
                                float startX, float& y, float maxWidth,
                                IDWriteTextFormat* baseFormat, D2D1_COLOR_F baseColor,
                                const std::string& baseLinkUrl, float customLineHeight) {
    float x = startX;
    float lineHeight = customLineHeight > 0 ? customLineHeight : baseFormat->GetFontSize() * 1.7f;
    const float normalLineHeight = lineHeight;
    float mathTextOffset = 0;
    float maxX = startX + maxWidth;
    float spaceWidth = getSpaceWidth(ctx, baseFormat);

    std::string inlineAnchor;
    auto addLinkSegment = [&](float lineStartX, float lineEndX, float lineY,
                              const std::string& linkUrl, D2D1_COLOR_F color) {
        if (lineEndX <= lineStartX) return;
        if (!inlineAnchor.empty()) ctx.footnoteAnchors.emplace(inlineAnchor, lineY);
        bool refLive = linkUrl.rfind("fileref-ok:", 0) == 0;
        bool refMissing = linkUrl.rfind("fileref-missing:", 0) == 0;
        float underlineY = lineY + mathTextOffset + normalLineHeight - 2;
        if (refLive || refMissing) {
            // .md references underline dashed; a missing target keeps a
            // faint ghost of the same treatment, and its click offers to
            // create the file (#127)
            D2D1_COLOR_F dashColor = color;
            dashColor.a *= 0.55f;
            float dash = normalLineHeight * 0.16f;
            float gap = normalLineHeight * 0.12f;
            for (float sx = lineStartX; sx < lineEndX; sx += dash + gap) {
                float ex = std::min(sx + dash, lineEndX);
                ctx.layoutLines.push_back({D2D1::Point2F(sx, underlineY),
                                           D2D1::Point2F(ex, underlineY),
                                           dashColor, 1.0f});
            }
        } else if (inlineAnchor.empty()) {
            ctx.layoutLines.push_back({D2D1::Point2F(lineStartX, underlineY),
                                       D2D1::Point2F(lineEndX, underlineY),
                                       color, 1.0f});
        }
        LinkRect lr;
        lr.bounds = D2D1::RectF(lineStartX, lineY, lineEndX, lineY + lineHeight);
        lr.url = linkUrl;
        ctx.linkRects.push_back(lr);
    };

    InlineStyle rootStyle;
    rootStyle.format = baseFormat;
    rootStyle.color = baseColor;
    rootStyle.linkUrl = baseLinkUrl;
    rootStyle.isLink = !baseLinkUrl.empty();
    std::vector<StyledRun> runs;
    flattenInline(ctx, elements, rootStyle, lineHeight, runs);

    // Reserve a common baseline and enough vertical room before retaining
    // any runs. Uniform spacing within this paragraph keeps wrapping and
    // selection consistent even when a tall inline matrix occurs mid-line.
    std::vector<MathBoxPtr> mathBoxes;
    std::vector<float> mathBaselines;
    float mathBelow = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        const auto& run = runs[i];
        if (run.elem->type != ElementType::MathInline && run.elem->type != ElementType::MathDisplay) continue;
        if (mathBoxes.empty()) {
            mathBoxes.resize(runs.size());
            mathBaselines.resize(runs.size(), 0);
        }
        IDWriteTextFormat* format = run.style.format ? run.style.format : baseFormat;
        float size = format->GetFontSize();
        mathBoxes[i] = mathParse(ctx, toWide(run.elem->text), size, false);
        if (!mathBoxes[i]) continue;
        float baseline = size * 0.8f;
        IDWriteTextLayout* probe = nullptr;
        if (SUCCEEDED(ctx.dwriteFactory->CreateTextLayout(L"Ag", 2, format, 1000, 1000, &probe))) {
            DWRITE_LINE_METRICS metrics{};
            UINT32 count = 1;
            if (SUCCEEDED(probe->GetLineMetrics(&metrics, 1, &count))) baseline = metrics.baseline;
            probe->Release();
        }
        mathBaselines[i] = baseline;
        mathExpandLine(mathBoxes[i], baseline + run.style.drawYOffset, normalLineHeight, mathTextOffset, mathBelow);
    }
    lineHeight += mathTextOffset + mathBelow;

    for (size_t runIndex = 0; runIndex < runs.size(); runIndex++) {
        const auto& run = runs[runIndex];
        const ElementPtr& elem = run.elem;
        IDWriteTextFormat* format = run.style.format;
        D2D1_COLOR_F color = run.style.color;
        const std::string& linkUrl = run.style.linkUrl;
        inlineAnchor = run.style.anchorId;
        bool isLink = run.style.isLink;
        bool hasBg = run.style.hasBg;
        bool hasStrike = run.style.hasStrike;
        D2D1_COLOR_F bgColor = run.style.bgColor;
        float drawYOffset = run.style.drawYOffset + mathTextOffset;
        bool wrappedCode = false;

        std::wstring text;
        std::string utf8Text;

        switch (elem->type) {
            case ElementType::Text:
                text = toWide(elem->text);
                utf8Text = elem->text;
                break;

            case ElementType::Code: {
                format = inlineCodeFormat(ctx, run.style.bold, run.style.italic);
                if (!isLink) color = themeInlineCodeColor(ctx.theme);
                size_t codeSrcStart = SIZE_MAX, codeSrcLen = 0;
                for (const auto& child : elem->children) {
                    if (child->type == ElementType::Text) {
                        if (codeSrcStart == SIZE_MAX && child->sourceOffset != SIZE_MAX) {
                            codeSrcStart = child->sourceOffset;
                        }
                        text += toWide(child->text);
                        utf8Text += child->text;
                        codeSrcLen += child->text.size();
                    }
                }

                size_t codeDocStart = ctx.docText.size();
                LayoutInfo info = createLayout(ctx, text, utf8Text, format, lineHeight, ctx.codeTypography);
                float textWidth = info.width;

                // Keep fitting code spans atomic. Oversized ones share the
                // Unicode/cluster-aware wrapping path below, including during
                // table row measurement, so their chips cannot cover the next
                // column (#239).
                if (textWidth + kCodeSpanPadding > maxWidth) {
                    if (info.layout) info.layout->Release();
                    wrappedCode = true;
                    drawYOffset = mathTextOffset + (normalLineHeight - format->GetFontSize() * 1.2f) / 2.0f;
                    break;
                }

                if (x + textWidth + kCodeSpanPadding > maxX && x > startX) {
                    x = startX;
                    y += lineHeight;
                }

                ctx.layoutRects.push_back({D2D1::RectF(x - 2, y + mathTextOffset,
                                                      x + textWidth + kCodeSpanPadding,
                                                      y + mathTextOffset + normalLineHeight),
                                           themeInlineCodeBackground(ctx.theme)});

                float codeFontHeight = format->GetFontSize() * 1.2f;
                float verticalOffset = mathTextOffset + (normalLineHeight - codeFontHeight) / 2.0f;
                D2D1_POINT_2F pos = D2D1::Point2F(x, y + verticalOffset);
                D2D1_RECT_F bounds = D2D1::RectF(x, y, x + textWidth, y + lineHeight);
                addTextRun(ctx, std::move(info), pos, bounds, color,
                           codeDocStart, utf8Text.size(), true,
                           codeSrcStart, codeSrcLen);

                ctx.docText += utf8Text;
                if (isLink) addLinkSegment(x, x + textWidth, y, linkUrl, color);
                // Advance by the pill's own padding only: the surrounding text
                // already carries the source's spacing, so a full space width
                // here would double it and shove a following comma off the span
                x += textWidth + kCodeSpanPadding;
                continue;
            }

            case ElementType::MathInline:
            case ElementType::MathDisplay: {
                // Native inline math (#80): an atomic measured box in the
                // text flow, baseline-aligned with the surrounding line
                std::wstring latex = toWide(elem->text);
                MathBoxPtr box = mathBoxes[runIndex];
                if (!box) {
                    // Unsupported TeX: show the raw source in code style
                    format = inlineCodeFormat(ctx, run.style.bold, run.style.italic);
                    if (!isLink) color = themeInlineCodeColor(ctx.theme);
                    text = L"$" + latex + L"$";
                    utf8Text = "$" + elem->text + "$";
                    break;
                }
                float w = mathBoxWidth(box);
                if (x + w > maxX && x > startX) {
                    x = startX;
                    y += lineHeight;
                }
                // Align the box baseline with the surrounding text baseline
                float textBaseline = mathBaselines[runIndex];
                float boxTop = y + drawYOffset + textBaseline - mathBoxBaseline(box);
                if (hasBg) {
                    ctx.layoutRects.push_back({D2D1::RectF(x - 2,
                        std::min(boxTop, y + mathTextOffset + 1), x + w + 2,
                        std::max(boxTop + mathBoxHeight(box), y + mathTextOffset + normalLineHeight - 1)),
                        bgColor});
                }
                if (hasStrike) {
                    // Centred on the x-height middle (measured: baseline -
                    // xHeight/2, / lineHeight ~= 0.44 at the default 1.7em).
                    float strikeY = y + mathTextOffset + normalLineHeight * 0.44f;
                    ctx.layoutLines.push_back({D2D1::Point2F(x, strikeY),
                                               D2D1::Point2F(x + w, strikeY), color, 1.0f});
                }
                mathBoxRetain(ctx, box, x, boxTop, color);
                if (isLink) addLinkSegment(x, x + w, y, linkUrl, color);

                size_t docStart = ctx.docText.size();
                std::string source = "$" + elem->text + "$";
                ctx.docText += source;
                addTextRect(ctx,
                            D2D1::RectF(x, y, x + w, y + lineHeight),
                            docStart, source.size());
                x += w;
                continue;
            }

            case ElementType::SoftBreak:
                text = L" ";
                utf8Text = " ";
                break;

            case ElementType::HardBreak:
                ctx.docText += "\n";
                x = startX;
                y += lineHeight;
                continue;

            case ElementType::Image: {
                // Break out of inline flow, render image as block
                if (x > startX) {
                    y += lineHeight;  // end current line
                    x = startX;
                }
                layoutImage(ctx, elem, y, startX, maxWidth);
                continue;
            }

            case ElementType::Ruby: {
                // Collect base text and ruby annotation text
                std::wstring baseText, rubyText;
                std::string baseUtf8, rubyUtf8;
                for (const auto& child : elem->children) {
                    if (child->type == ElementType::RubyText) {
                        for (const auto& rtChild : child->children) {
                            if (rtChild->type == ElementType::Text) {
                                rubyText += toWide(rtChild->text);
                                rubyUtf8 += rtChild->text;
                            }
                        }
                    } else if (child->type == ElementType::Text) {
                        baseText += toWide(child->text);
                        baseUtf8 += child->text;
                    }
                }
                if (baseText.empty()) continue;

                float rubyFontSize = baseFormat->GetFontSize() * 0.5f;
                float rubyLineHeight = rubyFontSize * 1.4f;

                // Measure base text
                size_t rubyDocStart = ctx.docText.size();
                LayoutInfo baseInfo = createLayout(ctx, baseText, baseUtf8, baseFormat, lineHeight, ctx.bodyTypography);
                float baseWidth = baseInfo.width;

                // Measure ruby text
                LayoutInfo rubyInfo = {nullptr, 0.0f};
                float rubyWidth = 0.0f;
                if (!rubyText.empty()) {
                    rubyInfo = createLayout(ctx, rubyText, rubyUtf8, baseFormat, rubyLineHeight, ctx.bodyTypography);
                    if (rubyInfo.layout) {
                        // Set smaller font size on the ruby layout
                        DWRITE_TEXT_RANGE range = {0, (UINT32)rubyText.length()};
                        rubyInfo.layout->SetFontSize(rubyFontSize, range);
                        DWRITE_TEXT_METRICS metrics{};
                        rubyInfo.layout->GetMetrics(&metrics);
                        rubyWidth = metrics.widthIncludingTrailingWhitespace;
                    }
                }

                float totalWidth = std::max(baseWidth, rubyWidth);

                // Word-wrap: treat ruby as atomic
                if (x + totalWidth > maxX && x > startX) {
                    x = startX;
                    y += lineHeight;
                }

                // We need extra space above for the ruby text
                float rubyAboveOffset = rubyLineHeight;
                // If we're at the start of a line, push y down to make room for annotation
                // For simplicity, always reserve space above
                float baseY = y + mathTextOffset + rubyAboveOffset;

                // Center the narrower one under the wider one
                float basePosX = x + (totalWidth - baseWidth) / 2.0f;
                float rubyPosX = x + (totalWidth - rubyWidth) / 2.0f;

                // Draw ruby annotation (above base text, not selectable)
                if (rubyInfo.layout) {
                    D2D1_COLOR_F rubyColor = baseColor;
                    rubyColor.a *= 0.7f;
                    D2D1_POINT_2F rubyPos = D2D1::Point2F(rubyPosX, y + mathTextOffset);
                    D2D1_RECT_F rubyBounds = D2D1::RectF(rubyPosX, y + mathTextOffset, rubyPosX + rubyWidth, y + mathTextOffset + rubyLineHeight);
                    addTextRun(ctx, std::move(rubyInfo), rubyPos, rubyBounds, rubyColor, 0, 0, false);
                }

                // Draw base text (selectable)
                D2D1_POINT_2F basePos = D2D1::Point2F(basePosX, baseY);
                D2D1_RECT_F baseBounds = D2D1::RectF(basePosX, baseY, basePosX + baseWidth, baseY + lineHeight);
                addTextRun(ctx, std::move(baseInfo), basePos, baseBounds, baseColor,
                           rubyDocStart, baseUtf8.size(), true);

                ctx.docText += baseUtf8;
                x += totalWidth + spaceWidth;

                // Adjust y to account for the extra ruby height on the next line wrap
                // The total height is rubyAboveOffset + lineHeight but we only advance by lineHeight
                // at the end of the line, so we need to make sure the ruby doesn't overlap
                continue;
            }

            default:
                continue;  // flattenInline only ever hands us leaves
        }

        if (text.empty()) continue;

        const float runWidth = std::max(0.0f, maxWidth - (wrappedCode ? kCodeSpanPadding : 0.0f));
        const float runMaxX = startX + runWidth;
        IDWriteTypography* typography = wrappedCode ? ctx.codeTypography : ctx.bodyTypography;
        size_t textDocStart = ctx.docText.size();

        // utf8Table maps the UTF-16 layout text back to its UTF-8 docText
        // bytes; for source-mapped text the same offsets index the source.
        const bool hasSource = elem && elem->sourceOffset != SIZE_MAX &&
                               !elem->text.empty();
        std::vector<uint32_t> utf8Table = buildUtf8OffsetTable(utf8Text, text);
        float linkLineStartX = x;
        float linkLineY = y;

        // Measure the whole element once: cluster metrics give every break
        // unit's width without creating one IDWriteTextLayout per unit.
        // The measurement layout is kept alive: when the element ends up as
        // a single segment (no wrap — the common case), it IS the segment's
        // layout and no second CreateTextLayout happens.
        std::vector<float> cumW(text.length() + 1, -1.0f);
        std::vector<bool> isBoundary(text.length() + 1, false);
        cumW[0] = 0.0f;
        isBoundary[0] = true;
        isBoundary[text.length()] = true;
        LayoutInfo measureInfo = createLayout(ctx, text, utf8Text, format, lineHeight, typography);
        {
            if (measureInfo.layout) {
                UINT32 clusterCount = 0;
                measureInfo.layout->GetClusterMetrics(nullptr, 0, &clusterCount);
                if (clusterCount > 0) {
                    std::vector<DWRITE_CLUSTER_METRICS> clusters(clusterCount);
                    if (SUCCEEDED(measureInfo.layout->GetClusterMetrics(
                            clusters.data(), clusterCount, &clusterCount))) {
                        size_t cpos = 0;
                        float w = 0.0f;
                        for (UINT32 ci = 0; ci < clusterCount && cpos < text.length(); ci++) {
                            w += clusters[ci].width;
                            cpos += clusters[ci].length;
                            if (cpos <= text.length()) {
                                cumW[cpos] = w;
                                isBoundary[cpos] = true;
                            }
                        }
                    }
                }
            }
            // Fill positions that fall inside clusters (break opportunities
            // never land there)
            float last = 0.0f;
            for (auto& v : cumW) { if (v < 0.0f) v = last; else last = v; }
        }
        auto widthOf = [&cumW](size_t a, size_t b) { return cumW[b] - cumW[a]; };

        // Words on the same line merge into one drawn layout; per-word rects
        // are still recorded so hit-testing/selection/search stay word-level.
        struct WordRef { size_t start, len; };
        std::vector<WordRef> segWords;
        size_t segStart = 0;
        float segX = 0.0f;
        bool segOpen = false;
        float lastWordEndX = linkLineStartX;

        auto flushSegment = [&](size_t segEnd) {
            if (!segOpen) return;
            segOpen = false;
            if (segEnd <= segStart) { segWords.clear(); return; }
            std::wstring_view segText(text.data() + segStart, segEnd - segStart);

            // Single-segment element: the measurement layout already shaped
            // exactly this text (a space-only tail draws nothing) — hand it
            // over instead of shaping a second time
            bool coversAll = segStart == 0 && measureInfo.layout != nullptr;
            for (size_t i = segEnd; coversAll && i < text.length(); i++) {
                if (text[i] != L' ') coversAll = false;
            }
            LayoutInfo info;
            if (coversAll) {
                info = measureInfo;
                measureInfo.layout = nullptr;
            } else {
                std::string_view segUtf8(utf8Text.data() + utf8Table[segStart],
                                         utf8Table[segEnd] - utf8Table[segStart]);
                info = createLayout(ctx, segText, segUtf8, format, lineHeight, typography);
            }
            float segWidth = widthOf(segStart, segEnd);
            if (wrappedCode) {
                ctx.layoutRects.push_back({
                    D2D1::RectF(segX - 2, y + mathTextOffset, segX + segWidth + kCodeSpanPadding,
                                y + mathTextOffset + normalLineHeight),
                    themeInlineCodeBackground(ctx.theme)});
            } else if (hasBg) {
                ctx.layoutRects.push_back({
                    D2D1::RectF(segX - 2, y + mathTextOffset + 1, segX + segWidth + 2,
                                y + mathTextOffset + normalLineHeight - 1),
                    bgColor});
            }
            if (hasStrike) {
                // Centred on the x-height middle (measured: baseline - xHeight/2,
                // / lineHeight ~= 0.44 at the default 1.7em).
                float strikeY = y + mathTextOffset + normalLineHeight * 0.44f;
                ctx.layoutLines.push_back({D2D1::Point2F(segX, strikeY),
                                           D2D1::Point2F(segX + segWidth, strikeY),
                                           color, 1.0f});
            }
            D2D1_POINT_2F segPos = D2D1::Point2F(segX, y + drawYOffset);
            D2D1_RECT_F segBounds = D2D1::RectF(segX, y, segX + segWidth, y + lineHeight);
            size_t srcStart = SIZE_MAX, srcLen = 0;
            if (hasSource && segEnd < utf8Table.size()) {
                srcStart = elem->sourceOffset + utf8Table[segStart];
                srcLen = utf8Table[segEnd] - utf8Table[segStart];
            }
            size_t runsBefore = ctx.layoutTextRuns.size();
            addTextRun(ctx, std::move(info), segPos, segBounds, color,
                       textDocStart + utf8Table[segStart],
                       utf8Table[segEnd] - utf8Table[segStart], false,
                       srcStart, srcLen);
            // Word rects hit-test against the covering segment layout
            size_t segRun = ctx.layoutTextRuns.size() > runsBefore
                ? ctx.layoutTextRuns.size() - 1 : (size_t)-1;
            for (const auto& w : segWords) {
                float wx = segX + widthOf(segStart, w.start);
                D2D1_RECT_F wb = D2D1::RectF(wx, y, wx + widthOf(w.start, w.start + w.len),
                                             y + lineHeight);
                addTextRect(ctx, wb,
                            textDocStart + utf8Table[w.start],
                            utf8Table[w.start + w.len] - utf8Table[w.start],
                            segRun);
            }
            segWords.clear();
        };

        // Break opportunities from the Unicode line breaking algorithm:
        // spaces for Latin text, between-ideograph positions (with proper
        // punctuation rules) for CJK, after / and - inside URLs, etc.
        std::vector<bool> canBreak;
        analyzeBreakOpportunities(ctx, text, canBreak);

        size_t pos = 0;
        size_t lastWordEnd = 0;

        auto emitWord = [&](size_t wordStart, size_t wordEnd) {
            float wordWidth = widthOf(wordStart, wordEnd);
            float wordX = segOpen ? segX + widthOf(segStart, wordStart) : x;

            if (wordX + wordWidth > runMaxX && wordX > startX) {
                // Unit wraps: flush the current line's segment first
                flushSegment(lastWordEnd);
                if (isLink && lastWordEndX > linkLineStartX) {
                    addLinkSegment(linkLineStartX, lastWordEndX, linkLineY, linkUrl, color);
                }
                x = startX;
                y += lineHeight;
                linkLineStartX = x;
                linkLineY = y;
                wordX = x;
            }

            if (!segOpen) {
                segOpen = true;
                segStart = wordStart;
                segX = wordX;
            }
            segWords.push_back({wordStart, wordEnd - wordStart});
            lastWordEnd = wordEnd;
            lastWordEndX = segX + widthOf(segStart, wordEnd);
            x = lastWordEndX;
        };

        while (pos < text.length()) {
            // The next unit runs to the following break opportunity
            size_t bp = pos + 1;
            while (bp < text.length() && (!canBreak[bp] || !isBoundary[bp])) bp++;

            // Trailing spaces belong to the unit but don't participate in
            // the wrap decision and never render at a line start
            size_t vis = bp;
            while (vis > pos && text[vis - 1] == L' ') vis--;

            if (vis > pos) {
                if (widthOf(pos, vis) > runWidth) {
                    // Emergency break: a single unbreakable unit wider than a
                    // whole line splits at cluster boundaries so nothing is
                    // ever clipped or overlaps a neighbor
                    size_t pieceStart = pos;
                    while (widthOf(pieceStart, vis) > runWidth) {
                        size_t lo = pieceStart + 1, hi = vis - 1;
                        while (lo < hi) {
                            size_t mid = (lo + hi + 1) / 2;
                            if (widthOf(pieceStart, mid) <= runWidth) lo = mid;
                            else hi = mid - 1;
                        }
                        size_t pieceEnd = lo;
                        while (pieceEnd > pieceStart && !isBoundary[pieceEnd]) pieceEnd--;
                        if (pieceEnd == pieceStart) {
                            // Even when one cluster is wider than the line,
                            // never split a surrogate pair or combining mark.
                            pieceEnd = pieceStart + 1;
                            while (pieceEnd < vis && !isBoundary[pieceEnd]) pieceEnd++;
                        }
                        emitWord(pieceStart, pieceEnd);
                        pieceStart = pieceEnd;
                        if (pieceStart >= vis) break;
                    }
                    if (pieceStart < vis) emitWord(pieceStart, vis);
                } else {
                    emitWord(pos, vis);
                }
            }

            if (bp > vis) {
                // Advance x across the trailing spaces (shaped width when a
                // segment is open)
                x = segOpen ? segX + widthOf(segStart, bp) : x + widthOf(vis, bp);
            }
            pos = bp;
        }
        flushSegment(lastWordEnd);
        if (measureInfo.layout) measureInfo.layout->Release();

        ctx.docText += utf8Text;

        if (isLink && lastWordEndX > linkLineStartX) {
            addLinkSegment(linkLineStartX, lastWordEndX, linkLineY, linkUrl, color);
        }
        if (wrappedCode) x += kCodeSpanPadding;
    }

    y += lineHeight;
}

// layoutCodeBlock is declared in MarkdownLayoutInternal.h.

// Display math ($$...$$, #80): a centered block rendered natively; the raw
// TeX joins docText so search and selection see the source
static void layoutMathBlock(MarkdownContext& ctx, const ElementPtr& elem, float& y,
                            float indent, float maxWidth) {
    std::wstring latex = toWide(elem->text);
    float baseSize = ctx.textFormat ? ctx.textFormat->GetFontSize() : 16.0f;
    MathBoxPtr box = mathParse(ctx, latex, baseSize * 1.06f, true);
    if (!box) {
        // Unsupported TeX: raw source in code style (the mermaid pattern)
        auto fallback = std::make_shared<Element>(ElementType::CodeBlock);
        auto text = std::make_shared<Element>(ElementType::Text);
        text->text = elem->text;
        text->parent = fallback.get();
        fallback->children.push_back(std::move(text));
        fallback->sourceOffset = elem->sourceOffset;
        layoutCodeBlock(ctx, fallback, y, indent, maxWidth);
        return;
    }
    float scale = ctx.contentScale * ctx.zoomFactor;
    y += 6 * scale;
    float w = mathBoxWidth(box);
    float x = indent + std::max(0.0f, (maxWidth - w) / 2);
    mathBoxRetain(ctx, box, x, y, ctx.theme.text);

    size_t docStart = ctx.docText.size();
    ctx.docText += elem->text;
    addTextRect(ctx, D2D1::RectF(x, y, x + w, y + mathBoxHeight(box)),
                docStart, elem->text.size());
    ctx.docText += "\n\n";

    y += mathBoxHeight(box) + 14 * scale;
}

// A paragraph that is exactly one $$...$$ span renders as a math block
static const ElementPtr* soleMathDisplayChild(const ElementPtr& elem) {
    const ElementPtr* found = nullptr;
    for (const auto& child : elem->children) {
        if (!child) continue;
        if (child->type == ElementType::MathDisplay) {
            if (found) return nullptr;
            found = &child;
        } else if (child->type == ElementType::Text) {
            for (char c : child->text) {
                if (!isspace((unsigned char)c)) return nullptr;
            }
        } else if (child->type != ElementType::SoftBreak) {
            return nullptr;
        }
    }
    return found;
}

// Contents block for a paragraph whose text is `[TOC]`: one indented link per
// heading, using the entries gathered before layout.
static void layoutToc(MarkdownContext& ctx, float& y, float indent, float maxWidth) {
    if (ctx.tocEntries.empty() || !ctx.textFormat) return;
    const float scale = ctx.contentScale * ctx.zoomFactor;
    const float lineHeight = ctx.textFormat->GetFontSize() * 1.55f;
    const float rowGap = 4.0f * scale;
    for (const auto& entry : ctx.tocEntries) {
        const float x = indent + (float)(entry.level - 1) * 18.0f * scale;
        std::string entryUtf8 = toUtf8(entry.text);
        LayoutInfo info = createLayout(ctx, entry.text, entryUtf8, ctx.textFormat, lineHeight,
                                       ctx.bodyTypography);
        if (!info.layout) continue;
        const float w = std::min(info.width, maxWidth - (x - indent));
        const D2D1_POINT_2F pos = D2D1::Point2F(x, y);
        const D2D1_RECT_F bounds =
            D2D1::RectF(x, y, x + w, y + lineHeight);
        addTextRun(ctx, std::move(info), pos, bounds, ctx.theme.link,
                   ctx.docText.size(), 0, false);
        LinkRect lr;
        lr.bounds = bounds;
        lr.url = "#" + entry.id;
        ctx.linkRects.push_back(lr);
        ctx.docText += entryUtf8;
        ctx.docText += "\n";
        y += lineHeight + rowGap;
    }
    y += 10.0f * scale;
    ctx.docText += "\n";
}

void layoutParagraph(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    // `[TOC]` renders the contents instead of the literal marker.
    {
        std::string plain;
        std::function<void(const ElementPtr&)> extract = [&](const ElementPtr& e) {
            if (!e) return;
            if (e->type == ElementType::Text) plain += e->text;
            else for (const auto& c : e->children) extract(c);
        };
        for (const auto& c : elem->children) extract(c);
        size_t b = 0, e2 = plain.size();
        while (b < e2 && (plain[b] == ' ' || plain[b] == '\t' || plain[b] == '\r' || plain[b] == '\n')) b++;
        while (e2 > b && (plain[e2 - 1] == ' ' || plain[e2 - 1] == '\t' || plain[e2 - 1] == '\r' || plain[e2 - 1] == '\n')) e2--;
        const std::string trimmed = plain.substr(b, e2 - b);
        if (trimmed == "[TOC]" || trimmed == "[toc]") {
            layoutToc(ctx, y, indent, maxWidth);
            return;
        }
    }
    if (const ElementPtr* math = soleMathDisplayChild(elem)) {
        layoutMathBlock(ctx, *math, y, indent, maxWidth);
        return;
    }
    auto format = elem->language == "footnote-backlinks" && ctx.supSubFormat ? ctx.supSubFormat : ctx.textFormat;
    layoutInlineContent(ctx, elem->children, indent, y, maxWidth, format, ctx.theme.text);
    ctx.docText += "\n\n";
    float scale = ctx.contentScale * ctx.zoomFactor;
    y += 14 * scale;
}

void layoutHeading(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    float scale = ctx.contentScale * ctx.zoomFactor;
    int levelIndex = std::min(elem->level - 1, 5);
    IDWriteTextFormat* format = ctx.headingFormats[levelIndex] ? ctx.headingFormats[levelIndex] : ctx.textFormat;

    if (elem->level == 1) {
        y += 16 * scale;
    } else {
        y += 20 * scale;
    }

    // All Markdown heading levels participate in Contents and anchor navigation (#210).
    if (elem->level >= 1 && elem->level <= 6) {
        std::wstring headingText;
        std::function<void(const ElementPtr&)> extract = [&](const ElementPtr& e) {
            if (!e) return;
            if (e->type == ElementType::Text) headingText += toWide(e->text);
            else for (const auto& c : e->children) extract(c);
        };
        for (const auto& child : elem->children) extract(child);

        std::string baseId = slugifyHeading(headingText);
        int& n = ctx.headingSlugCounts[baseId];
        std::string id = (n == 0) ? baseId : (baseId + "-" + std::to_string(n));
        n++;
        ctx.headings.push_back({headingText, elem->level, y, id});
    }

    layoutInlineContent(ctx, elem->children, indent, y, maxWidth, format, themeHeadingColor(ctx.theme, elem->level));

    if (elem->level <= 2 && ctx.headingRules) {
        y += 6 * scale;
        D2D1_COLOR_F lineColor = themeHeadingColor(ctx.theme, elem->level);
        lineColor.a = 0.3f;
        float lineWidth = (elem->level == 1) ? 2.0f * scale : 1.0f * scale;
        ctx.layoutLines.push_back({D2D1::Point2F(indent, y),
                                   D2D1::Point2F(indent + maxWidth, y),
                                   lineColor, lineWidth});
        y += lineWidth;
    }

    ctx.docText += "\n\n";
    y += 12 * scale;
}

LayoutInfo createWrappedLayout(MarkdownContext& ctx, std::wstring_view text,
                                      IDWriteTextFormat* format,
                                      float width, float height) {
    LayoutInfo info;
    if (!format || text.empty() || width <= 0.0f || height <= 0.0f) return info;

    ctx.dwriteFactory->CreateTextLayout(
        text.data(), static_cast<UINT32>(text.length()),
        format, width, height, &info.layout);
    if (!info.layout) return info;

    info.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    info.layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    info.layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (ctx.fontFallback) {
        IDWriteTextLayout2* layout2 = nullptr;
        if (SUCCEEDED(info.layout->QueryInterface(
                __uuidof(IDWriteTextLayout2),
                reinterpret_cast<void**>(&layout2)))) {
            layout2->SetFontFallback(ctx.fontFallback);
            layout2->Release();
        }
    }

    DWRITE_TEXT_METRICS metrics{};
    info.layout->GetMetrics(&metrics);
    info.width = metrics.widthIncludingTrailingWhitespace;
    info.height = metrics.height;
    return info;
}

