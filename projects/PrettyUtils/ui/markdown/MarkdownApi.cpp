#include "MarkdownApi.h"
#include "utils.h"
#include "document.h"
#include "MarkdownLayoutInternal.h"
#include "selection.h"

// --- Typography (from Tinta d2d_init.cpp) ---

static void createTypography(MarkdownContext& ctx) {
    if (ctx.bodyTypography) { ctx.bodyTypography->Release(); ctx.bodyTypography = nullptr; }
    if (ctx.codeTypography) { ctx.codeTypography->Release(); ctx.codeTypography = nullptr; }

    ctx.dwriteFactory->CreateTypography(&ctx.bodyTypography);
    if (ctx.bodyTypography) {
        ctx.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1});
        ctx.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_KERNING, 1});
        ctx.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 1});
    }

    ctx.dwriteFactory->CreateTypography(&ctx.codeTypography);
    if (ctx.codeTypography) {
        ctx.codeTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1});
        ctx.codeTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_DISCRETIONARY_LIGATURES, 1});
    }
}

// --- Font fallback for emoji/CJK (simplified subset of Tinta's chain) ---

static void buildFontFallback(MarkdownContext& ctx) {
    if (ctx.fontFallback) return;

    IDWriteFactory2* factory2 = nullptr;
    if (FAILED(ctx.dwriteFactory->QueryInterface(__uuidof(IDWriteFactory2),
            reinterpret_cast<void**>(&factory2))) || !factory2) {
        return;
    }

    IDWriteFontFallbackBuilder* builder = nullptr;
    if (SUCCEEDED(factory2->CreateFontFallbackBuilder(&builder)) && builder) {
        // CJK ideographs + fullwidth forms.
        const wchar_t* cjkFamilies[] = {
            L"Microsoft YaHei UI", L"Yu Gothic UI", L"Meiryo", L"Malgun Gothic"
        };
        DWRITE_UNICODE_RANGE cjkRanges[] = {
            { 0x2E80, 0x303F },
            { 0x3400, 0x4DBF },
            { 0x4E00, 0x9FFF },
            { 0xF900, 0xFAFF },
            { 0xFF00, 0xFFEF },
            { 0x20000, 0x2FA1F },
        };
        builder->AddMapping(cjkRanges, 6, cjkFamilies, 4);

        // Emoji/symbol fallback for everything else.
        const wchar_t* emojiFamilies[] = {
            L"Segoe UI Emoji", L"Segoe UI Symbol"
        };
        DWRITE_UNICODE_RANGE fullRange = { 0x0000, 0x10FFFF };
        builder->AddMapping(&fullRange, 1, emojiFamilies, 2);

        // Chain the system fallback for scripts not covered above.
        IDWriteFontFallback* systemFallback = nullptr;
        if (SUCCEEDED(factory2->GetSystemFontFallback(&systemFallback))) {
            builder->AddMappings(systemFallback);
            systemFallback->Release();
        }

        builder->CreateFontFallback(&ctx.fontFallback);
        builder->Release();
    }
    factory2->Release();
}

// --- Text formats (from Tinta d2d_init.cpp updateTextFormats, trimmed) ---

static void releaseDocumentFormats(MarkdownContext& ctx) {
    if (ctx.textFormat) { ctx.textFormat->Release(); ctx.textFormat = nullptr; }
    if (ctx.supSubFormat) { ctx.supSubFormat->Release(); ctx.supSubFormat = nullptr; }
    if (ctx.headingFormat) { ctx.headingFormat->Release(); ctx.headingFormat = nullptr; }
    if (ctx.codeFormat) { ctx.codeFormat->Release(); ctx.codeFormat = nullptr; }
    if (ctx.boldFormat) { ctx.boldFormat->Release(); ctx.boldFormat = nullptr; }
    if (ctx.italicFormat) { ctx.italicFormat->Release(); ctx.italicFormat = nullptr; }
    if (ctx.boldItalicFormat) { ctx.boldItalicFormat->Release(); ctx.boldItalicFormat = nullptr; }
    if (ctx.codeBoldFormat) { ctx.codeBoldFormat->Release(); ctx.codeBoldFormat = nullptr; }
    if (ctx.codeItalicFormat) { ctx.codeItalicFormat->Release(); ctx.codeItalicFormat = nullptr; }
    if (ctx.codeBoldItalicFormat) { ctx.codeBoldItalicFormat->Release(); ctx.codeBoldItalicFormat = nullptr; }
    for (auto& fmt : ctx.headingFormats) {
        if (fmt) { fmt->Release(); fmt = nullptr; }
    }
}

void MarkdownUpdateTextFormats(MarkdownContext& ctx) {
    if (!ctx.dwriteFactory) return;

    // Math boxes were laid out against the old theme font / size.
    mathClearCache();

    releaseDocumentFormats(ctx);

    float scale = ctx.contentScale * ctx.zoomFactor;
    float fontSize = 16.0f * scale;
    float codeSize = 14.0f * scale;

    const wchar_t* fontFamily = ctx.theme.fontFamily;
    const wchar_t* codeFont = ctx.theme.codeFontFamily;

    ctx.dwriteFactory->CreateTextFormat(fontFamily, nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &ctx.textFormat);

    ctx.dwriteFactory->CreateTextFormat(themeHeadingFont(ctx.theme), nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        28.0f * scale, L"en-us", &ctx.headingFormat);

    ctx.dwriteFactory->CreateTextFormat(codeFont, nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &ctx.codeFormat);

    ctx.dwriteFactory->CreateTextFormat(fontFamily, nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &ctx.boldFormat);

    ctx.dwriteFactory->CreateTextFormat(fontFamily, nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &ctx.italicFormat);

    ctx.dwriteFactory->CreateTextFormat(fontFamily, nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &ctx.boldItalicFormat);

    ctx.dwriteFactory->CreateTextFormat(codeFont, nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &ctx.codeBoldFormat);

    ctx.dwriteFactory->CreateTextFormat(codeFont, nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &ctx.codeItalicFormat);

    ctx.dwriteFactory->CreateTextFormat(codeFont, nullptr,
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &ctx.codeBoldItalicFormat);

    ctx.dwriteFactory->CreateTextFormat(fontFamily, nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize * 0.68f, L"en-us", &ctx.supSubFormat);

    const wchar_t* headingFont = themeHeadingFont(ctx.theme);
    float headingSizes[] = {32, 26, 22, 18, 16, 14};
    for (int i = 0; i < 6; i++) {
        ctx.dwriteFactory->CreateTextFormat(headingFont, nullptr,
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            headingSizes[i] * scale, L"en-us", &ctx.headingFormats[i]);
    }

    // Consistent baseline alignment.
    auto alignNear = [](IDWriteTextFormat* f) {
        if (f) f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    };
    alignNear(ctx.textFormat); alignNear(ctx.headingFormat); alignNear(ctx.codeFormat);
    alignNear(ctx.boldFormat); alignNear(ctx.italicFormat); alignNear(ctx.boldItalicFormat);
    alignNear(ctx.codeBoldFormat); alignNear(ctx.codeItalicFormat);
    alignNear(ctx.codeBoldItalicFormat); alignNear(ctx.supSubFormat);
    for (auto* fmt : ctx.headingFormats) alignNear(fmt);

    // Cache space widths.
    if (ctx.textFormat) ctx.spaceWidthText = measureText(ctx, L" ", ctx.textFormat);
    if (ctx.boldFormat) ctx.spaceWidthBold = measureText(ctx, L" ", ctx.boldFormat);
    if (ctx.italicFormat) ctx.spaceWidthItalic = measureText(ctx, L" ", ctx.italicFormat);
    if (ctx.codeFormat) ctx.spaceWidthCode = measureText(ctx, L" ", ctx.codeFormat);

    buildFontFallback(ctx);
    createTypography(ctx);

    ctx.appliedZoomFactor = ctx.zoomFactor;
    ctx.layoutDirty = true;
}

bool MarkdownSetSource(MarkdownContext& ctx,
                       const std::string& source,
                       const std::string& path,
                       int viewportWidth,
                       int viewportHeight) {
    ctx.width = viewportWidth;
    ctx.height = viewportHeight;
    ctx.currentFile = path;
    ctx.source = source;

    auto result = parseDocument(ctx.parser, source, path);
    if (result.success) {
        ctx.root = result.root;
        ctx.parseTimeUs = result.parseTimeUs;
    } else {
        ctx.root = nullptr;
    }

    ctx.layoutDirty = true;
    // Viewport-first: lay out the visible region now; the rest is pumped via
    // MarkdownLayoutContinue (chunked).
    layoutDocumentViewportFirst(ctx);
    return result.success;
}

size_t MarkdownOffsetAtPoint(MarkdownContext& ctx, float docX, float docY) {
    return selectionOffsetAtPoint(ctx, docX, docY);
}

void MarkdownWordRange(MarkdownContext& ctx, size_t offset,
                       size_t& start, size_t& end) {
    selectionWordRange(ctx, offset, start, end);
}

bool MarkdownLineRange(MarkdownContext& ctx, size_t offset,
                       size_t& start, size_t& end) {
    return selectionLineRange(ctx, offset, start, end);
}

std::string MarkdownSelectionText(MarkdownContext& ctx,
                                   size_t start, size_t end) {
    return selectionTextForRange(ctx, start, end);
}

void MarkdownClearSelection(MarkdownContext& ctx) {
    clearSelection(ctx);
}

void MarkdownSetSelectionColor(MarkdownContext& ctx,
    float r, float g, float b, float a) {
    ctx.selectionColor = {r, g, b, a};
}

void MarkdownSetSelectionTextColor(MarkdownContext& ctx,
    float r, float g, float b, float a) {
    ctx.selectionTextColor = {r, g, b, a};
}

void MarkdownSetCaret(MarkdownContext& ctx, size_t docOffset) {
    ctx.caretDocOffset = docOffset;
    ctx.caretVisible   = true;   // a moved caret shows immediately (blink phase reset)
}

void MarkdownSetCaretColor(MarkdownContext& ctx,
    float r, float g, float b, float a) {
    ctx.caretColor = D2D1::ColorF(r, g, b, a);
}

void MarkdownUpdateKeywordHighlight(MarkdownContext& ctx,
    size_t selStart, size_t selEnd) {
    ctx.keywordText.clear();
    if (selEnd <= selStart || ctx.docText.empty()) return;

    // Only a non-empty, single-line, reasonably short selection is a keyword.
    // All occurrences are located while drawing, so there is no fixed limit.
    const std::string key = ctx.docText.substr(selStart, selEnd - selStart);
    if (key.empty() || key.size() > 128 || key.find('\n') != std::string::npos) return;
    ctx.keywordText = key;
}

void MarkdownSetKeywordColor(MarkdownContext& ctx,
    float r, float g, float b, float a) {
    ctx.keywordColor = {r, g, b, a};
}

void* MarkdownToggleDetailsAtPoint(MarkdownContext& ctx, float docX, float docY,
                                   float* oldTop) {
    // detailsRects are block-local; locate the block by Y first.
    Block* block = ctx.blockIndex.blockAtY(docY);
    if (!block) return nullptr;
    const float baseY = ctx.blockIndex.prefixY(block);
    const float localY = docY - baseY;
    for (auto& d : block->detailsRects) {
        // Only the disclosure button toggles; the rest of the summary row does
        // not (so text selection / links in the summary keep working).
        if (docX >= d.button.left && docX <= d.button.right &&
            localY >= d.button.top && localY <= d.button.bottom) {
            if (!d.elem) continue;
            qmd::Element* elem = d.elem;
            if (oldTop) *oldTop = baseY + d.rect.top;
            elem->expanded = !elem->expanded;
            // Re-layout only this block + O(log n) index update (the caller
            // refreshes; the following blocks keep their geometry).
            relayoutBlock(ctx, block);
            return elem;
        }
    }
    return nullptr;
}

float MarkdownDetailsTop(MarkdownContext& ctx, void* handle) {
    if (!handle) return -1.0f;
    auto* elem = static_cast<qmd::Element*>(handle);
    float baseY = 0.0f;
    for (const auto& block : ctx.blocks) {
        for (const auto& d : block.detailsRects) {
            if (d.elem == elem) return baseY + d.rect.top;
        }
        baseY += block.height;
    }
    return -1.0f;
}

bool MarkdownInteractiveAtPoint(MarkdownContext& ctx, float docX, float docY) {
    // The clickable rects are block-local; locate the block by Y first.
    Block* block = ctx.blockIndex.blockAtY(docY);
    if (!block) return false;
    const float localY = docY - ctx.blockIndex.prefixY(block);
    for (const auto& d : block->detailsRects) {
        if (docX >= d.button.left && docX <= d.button.right &&
            localY >= d.button.top && localY <= d.button.bottom) {
            return true;
        }
    }
    for (const auto& l : block->linkRects) {
        if (docX >= l.bounds.left && docX <= l.bounds.right &&
            localY >= l.bounds.top && localY <= l.bounds.bottom) {
            return true;
        }
    }
    return false;
}

std::string MarkdownLinkAtPoint(MarkdownContext& ctx, float docX, float docY) {
    Block* block = ctx.blockIndex.blockAtY(docY);
    if (!block) return {};
    const float localY = docY - ctx.blockIndex.prefixY(block);
    for (const auto& l : block->linkRects) {
        if (docX >= l.bounds.left && docX <= l.bounds.right &&
            localY >= l.bounds.top && localY <= l.bounds.bottom) {
            return l.url;
        }
    }
    return {};
}

float MarkdownAnchorY(MarkdownContext& ctx, const std::string& id) {
    for (const auto& h : ctx.headings) {
        if (h.id != id) continue;
        // h.y is block-local. Add the owning block's document top so the value
        // is in the same space the draw and hit-test use (block prefix sums).
        if (h.blockSource != SIZE_MAX) {
            for (const auto& b : ctx.blocks) {
                if (b.sourceOffset == h.blockSource) {
                    return ctx.blockIndex.prefixY(&b) + h.y;
                }
            }
        }
        return h.y;
    }
    return -1.0f;
}

size_t MarkdownSourceOffsetAtPoint(MarkdownContext& ctx, float docX, float docY) {
    Block* block = ctx.blockIndex.blockAtY(docY);
    if (!block) return SIZE_MAX;
    const float localY = docY - ctx.blockIndex.prefixY(block);
    for (const auto& r : block->textRuns) {
        if (r.sourceStart == SIZE_MAX) continue;
        if (localY < r.bounds.top || localY > r.bounds.bottom) continue;
        if (docX < r.bounds.left || docX > r.bounds.right) continue;
        // Refine within the run using the layout's hit test (UTF-16 index),
        // mapped back to UTF-8 bytes via the per-run table (source and doc
        // share byte layout for source-mapped runs).
        if (r.layout && r.docLength > 0 && !r.utf16ToUtf8.empty()) {
            BOOL trailing = FALSE, inside = FALSE;
            DWRITE_HIT_TEST_METRICS metrics{};
            if (SUCCEEDED(r.layout->HitTestPoint(docX - r.pos.x, localY - r.pos.y,
                                                 &trailing, &inside, &metrics))) {
                size_t utf16 = metrics.textPosition + (trailing ? metrics.length : 0);
                if (utf16 < r.utf16ToUtf8.size()) {
                    return r.sourceStart + (size_t)r.utf16ToUtf8[utf16];
                }
            }
        }
        return r.sourceStart;
    }
    // Text rects with their own source mapping (e.g. code block lines).
    for (const auto& tr : block->textRects) {
        if (tr.sourceStart == SIZE_MAX) continue;
        if (localY < tr.rect.top || localY > tr.rect.bottom) continue;
        if (docX < tr.rect.left || docX > tr.rect.right) continue;
        const float w = tr.rect.right - tr.rect.left;
        size_t rel = 0;
        if (w > 0.0f && tr.sourceLength > 0) {
            rel = (size_t)(std::clamp((docX - tr.rect.left) / w, 0.0f, 1.0f) * (float)tr.sourceLength);
        }
        return tr.sourceStart + rel;
    }
    return SIZE_MAX;
}

static size_t docOffsetForSource(const MarkdownContext& ctx, size_t srcOff) {
    size_t best     = SIZE_MAX;
    size_t bestDist = SIZE_MAX;
    for (const auto& b : ctx.blocks) {
        for (const auto& r : b.textRuns) {
            if (r.sourceStart == SIZE_MAX || r.sourceLength == 0) continue;
            const size_t rStart  = r.sourceStart;
            const size_t rEnd    = r.sourceStart + r.sourceLength;
            const size_t docBase = b.docStart + r.docStart;
            if (srcOff <= rStart) {
                const size_t dist = rStart - srcOff;
                if (dist < bestDist) { bestDist = dist; best = docBase; }
            } else if (srcOff >= rEnd) {
                const size_t dist = srcOff - rEnd;
                if (dist < bestDist) { bestDist = dist; best = docBase + r.docLength; }
            } else {
                return docBase + (srcOff - rStart);
            }
        }
        // Text rects that carry their own source mapping (e.g. code block
        // lines, which have no covering run).
        for (const auto& tr : b.textRects) {
            if (tr.sourceStart == SIZE_MAX || tr.sourceLength == 0) continue;
            const size_t rStart  = tr.sourceStart;
            const size_t rEnd    = tr.sourceStart + tr.sourceLength;
            const size_t docBase = b.docStart + tr.docStart;
            if (srcOff <= rStart) {
                const size_t dist = rStart - srcOff;
                if (dist < bestDist) { bestDist = dist; best = docBase; }
            } else if (srcOff >= rEnd) {
                const size_t dist = srcOff - rEnd;
                if (dist < bestDist) { bestDist = dist; best = docBase + tr.docLength; }
            } else {
                return docBase + (srcOff - rStart);
            }
        }
    }
    return best;
}

bool MarkdownDocRangeForSource(MarkdownContext& ctx,
    size_t sourceStart, size_t sourceEnd, size_t& docStart, size_t& docEnd) {
    if (ctx.docText.empty() || ctx.blocks.empty()) return false;
    size_t a = docOffsetForSource(ctx, sourceStart);
    size_t b = docOffsetForSource(ctx, sourceEnd);
    if (a == SIZE_MAX && b == SIZE_MAX) return false;
    if (a == SIZE_MAX) a = b;
    if (b == SIZE_MAX) b = a;
    if (a > b) std::swap(a, b);
    docStart = a;
    docEnd   = b;
    return true;
}

size_t MarkdownSourceOffsetAtY(MarkdownContext& ctx, float docY) {
    float baseY = 0.0f;
    for (const auto& b : ctx.blocks) {
        if (docY >= baseY && docY <= baseY + b.height) {
            const LayoutTextRun* best = nullptr;
            float bestTop = 1e30f;
            for (const auto& r : b.textRuns) {
                if (r.sourceStart == SIZE_MAX) continue;
                const float top = baseY + r.bounds.top;
                if (top >= docY - 0.5f && top < bestTop) {
                    bestTop = top;
                    best    = &r;
                }
            }
            if (best) return best->sourceStart;
            if (b.sourceOffset != SIZE_MAX) return b.sourceOffset;
            return SIZE_MAX;
        }
        baseY += b.height;
    }
    return SIZE_MAX;
}

static size_t sourceOffsetForDoc(const MarkdownContext& ctx, size_t docOff) {
    size_t best     = SIZE_MAX;
    size_t bestDist = SIZE_MAX;
    auto consider = [&](size_t dStart, size_t dEnd, size_t sBase, size_t sLen) {
        // Returns the exact source offset when the point is inside the range.
        if (docOff <= dStart) {
            const size_t dist = dStart - docOff;
            if (dist < bestDist) { bestDist = dist; best = sBase; }
            return SIZE_MAX;
        }
        if (docOff >= dEnd) {
            const size_t dist = docOff - dEnd;
            if (dist < bestDist) { bestDist = dist; best = sBase + sLen; }
            return SIZE_MAX;
        }
        return sBase + (docOff - dStart);
    };

    for (const auto& b : ctx.blocks) {
        for (const auto& r : b.textRuns) {
            if (r.sourceStart == SIZE_MAX || r.sourceLength == 0) continue;
            const size_t dStart = b.docStart + r.docStart;
            const size_t exact  = consider(dStart, dStart + r.docLength, r.sourceStart, r.sourceLength);
            if (exact != SIZE_MAX) return exact;
        }
        for (const auto& tr : b.textRects) {
            if (tr.sourceStart == SIZE_MAX || tr.sourceLength == 0) continue;
            const size_t dStart = b.docStart + tr.docStart;
            const size_t exact  = consider(dStart, dStart + tr.docLength, tr.sourceStart, tr.sourceLength);
            if (exact != SIZE_MAX) return exact;
        }
    }
    return best;
}

bool MarkdownSourceRangeForDoc(MarkdownContext& ctx, size_t docStart, size_t docEnd,
    size_t& sourceStart, size_t& sourceEnd) {
    if (docEnd <= docStart || ctx.blocks.empty()) return false;
    size_t a = sourceOffsetForDoc(ctx, docStart);
    size_t b = sourceOffsetForDoc(ctx, docEnd);
    if (a == SIZE_MAX && b == SIZE_MAX) return false;
    if (a == SIZE_MAX) a = b;
    if (b == SIZE_MAX) b = a;
    if (a > b) std::swap(a, b);
    sourceStart = a;
    sourceEnd   = b;
    return true;
}

size_t MarkdownSourceOffsetForDoc(MarkdownContext& ctx, size_t docOffset) {
    if (ctx.blocks.empty()) return SIZE_MAX;
    return sourceOffsetForDoc(ctx, docOffset);
}

float MarkdownDocOffsetY(MarkdownContext& ctx, size_t docOffset) {
    float baseY = 0.0f;
    for (const auto& b : ctx.blocks) {
        if (docOffset >= b.docStart && docOffset <= b.docStart + b.docLength) {
            const size_t local = docOffset - b.docStart;
            for (const auto& r : b.textRuns) {
                if (local >= r.docStart && local <= r.docStart + r.docLength) {
                    return baseY + r.bounds.top;
                }
            }
            return baseY;
        }
        baseY += b.height;
    }
    return 0.0f;
}

bool MarkdownDocRangeRect(MarkdownContext& ctx, size_t docStart, size_t docEnd,
                          float& left, float& top, float& right, float& bottom) {
    if (docStart >= docEnd) return false;

    float baseY = 0.0f;
    for (const auto& block : ctx.blocks) {
        const size_t bStart = block.docStart;
        const size_t bEnd   = block.docStart + block.docLength;
        if (bEnd <= docStart || bStart >= docEnd) {
            baseY += block.height;
            continue;
        }
        // First line of the range inside this block (block-local offsets).
        std::vector<D2D1_RECT_F> bars;
        selectionBlockBars(block, baseY,
                           std::max(docStart, bStart) - bStart,
                           std::min(docEnd, bEnd) - bStart, bars);
        if (!bars.empty()) {
            left   = bars[0].left;
            top    = bars[0].top;
            right  = bars[0].right;
            bottom = bars[0].bottom;
            return true;
        }
        baseY += block.height;
    }
    return false;
}

void MarkdownRelayout(MarkdownContext& ctx,
                      int viewportWidth,
                      int viewportHeight) {
    if (!ctx.root) return;
    ctx.width = viewportWidth;
    ctx.height = viewportHeight;
    ctx.layoutDirty = true;
    layoutDocumentViewportFirst(ctx);
}

void MarkdownUpdateSource(MarkdownContext& ctx, const std::string& source) {
    ctx.source = source;
    updateDocumentSource(ctx, source);
}

bool MarkdownLayoutContinue(MarkdownContext& ctx, int64_t budgetUs) {
    if (ctx.layoutComplete) return true;
    return layoutDocumentContinue(ctx, budgetUs);
}

void MarkdownRelayoutFull(MarkdownContext& ctx,
                          int viewportWidth,
                          int viewportHeight) {
    if (!ctx.root) return;
    ctx.width = viewportWidth;
    ctx.height = viewportHeight;
    ctx.layoutDirty = true;
    layoutDocument(ctx);   // full synchronous layout
}

bool MarkdownInitContext(MarkdownContext& ctx,
                         ID2D1Factory* d2dFactory,
                         IDWriteFactory* dwriteFactory,
                         IWICImagingFactory* wicFactory) {
    if (!d2dFactory || !dwriteFactory) return false;

    ctx.d2dFactory = d2dFactory;
    ctx.dwriteFactory = dwriteFactory;
    ctx.wicFactory = wicFactory;

    // UAX#14 line-break analysis. Without it analyzeBreakOpportunities falls
    // back to space-only breaking, which makes a whole CJK run one
    // unbreakable unit: the line breaker then moves it to the next line whole
    // and leaves the previous line short.
    if (ctx.textAnalyzer) {
        ctx.textAnalyzer->Release();
        ctx.textAnalyzer = nullptr;
    }
    dwriteFactory->CreateTextAnalyzer(&ctx.textAnalyzer);

    // The render target is provided by the host at draw time; layout never
    // needs it (image bitmaps are deferred to draw).

    MarkdownUpdateTextFormats(ctx);
    return true;
}

void MarkdownShutdown(MarkdownContext& ctx) {
    // Releases the resources this module owns (text formats, typography, font
    // fallback, brush, layout/image caches). Borrowed factories/targets are
    // left alone. Idempotent: ~MarkdownContext calls the same shutdown().
    ctx.shutdown();
}

// --- Themes ----------------------------------------------------------------

static std::string themeNameUtf8(const wchar_t* name) {
    if (!name || !*name) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0,
                                           nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, -1, out.data(), needed, nullptr,
                        nullptr);
    return out;
}

int MarkdownThemeCount() {
    return themeCount();
}

std::string MarkdownThemeName(int index) {
    return themeNameUtf8(themeAt(index).name);
}

int MarkdownThemeIndex(const MarkdownContext& ctx) {
    return ctx.currentThemeIndex;
}

void MarkdownSetThemeIndex(MarkdownContext& ctx, int index) {
    const int count = themeCount();
    if (count <= 0) return;
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;

    ctx.currentThemeIndex = index;
    ctx.theme = themeAt(index);
    ctx.darkMode = ctx.theme.isDark;

    // The theme drives the font family too, so rebuild the formats; the
    // retained paint (and cached math boxes) was measured with the old theme.
    MarkdownUpdateTextFormats(ctx);
    ctx.clearLayoutCache();
    ctx.layoutDirty = true;
    ctx.layoutComplete = false;
}
