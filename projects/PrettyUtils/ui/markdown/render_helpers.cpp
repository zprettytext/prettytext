#include "MarkdownLayoutInternal.h"

// Layout helpers shared by the whole module.
// NOTE: this fragment opens the translation unit-level anonymous namespace;
// it is closed at the end of render_core.inc.


// Fit-to-width override lookup for a table/diagram ordinal key
bool fitBlockEnabled(const MarkdownContext& ctx, unsigned key) {
    return std::find(ctx.fitBlocks.begin(), ctx.fitBlocks.end(), key) !=
           ctx.fitBlocks.end();
}

// FNV-1a hash over an element subtree: the incremental-layout diff key. Any
// content change (structure/text/attrs/details state) flips it, so unchanged
// blocks can keep their geometry across a re-parse.
static uint64_t hashElementInto(const ElementPtr& e, uint64_t h) {
    auto mix = [&h](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    if (!e) { mix(0); return h; }
    mix((uint64_t)(int)e->type);
    for (unsigned char c : e->text) mix(c);
    for (unsigned char c : e->url) mix(c);
    for (unsigned char c : e->title) mix(c);
    mix((uint64_t)(uint32_t)e->level);
    mix((uint64_t)(uint32_t)e->ordered);
    mix((uint64_t)(uint32_t)e->align);
    mix((uint64_t)(uint32_t)e->col_count);
    mix((uint64_t)(uint32_t)e->expanded);
    for (const auto& c : e->children) h = hashElementInto(c, h);
    return h;
}
uint64_t hashElement(const ElementPtr& e) {
    return hashElementInto(e, 1469598103934665603ull);
}

// (kCodeSpanPadding is declared in MarkdownLayoutInternal.h.)

// LayoutInfo + the shared layout constants live in MarkdownLayoutInternal.h.
LayoutInfo createLayout(MarkdownContext& ctx, std::wstring_view wide, std::string_view utf8,
                               IDWriteTextFormat* format, float lineHeight,
                               IDWriteTypography* typography) {
    LayoutInfo info;
    if (!format || wide.empty()) return info;

    info.utf16ToUtf8 = buildUtf8OffsetTable(utf8, wide);

    ctx.dwriteFactory->CreateTextLayout(wide.data(), (UINT32)wide.length(),
        format, kHugeWidth, lineHeight, &info.layout);
    if (info.layout) {
        if (typography) {
            info.layout->SetTypography(typography, {0, (UINT32)wide.length()});
        }
        // Apply font fallback for emoji support
        if (ctx.fontFallback) {
            IDWriteTextLayout2* layout2 = nullptr;
            if (SUCCEEDED(info.layout->QueryInterface(__uuidof(IDWriteTextLayout2),
                    reinterpret_cast<void**>(&layout2)))) {
                layout2->SetFontFallback(ctx.fontFallback);
                layout2->Release();
            }
        }
        DWRITE_TEXT_METRICS metrics{};
        info.layout->GetMetrics(&metrics);
        info.width = metrics.widthIncludingTrailingWhitespace;
        info.height = metrics.height;
    }
    return info;
}

void addTextRect(MarkdownContext& ctx, const D2D1_RECT_F& rect, size_t docStart, size_t docLength,
                        size_t runIndex) {
    size_t idx = ctx.textRects.size();
    ctx.textRects.push_back({rect, docStart, docLength, runIndex});

    // Table cells are laid out column by column. A wrapped cell can append a
    // later line before the next column appends its first line, so buckets
    // cannot be grouped by looking only at the last one.
    //
    // Scan from the BACK: in the common in-order case the rect belongs to the
    // newest line, so this is O(1) instead of walking every bucket. A rect
    // matches at most one bucket (buckets are merged by top), so the result is
    // the same. This matters because CJK wrapping records one rect per
    // character, which turns a forward scan into quadratic work.
    for (auto it = ctx.lineBuckets.rbegin(); it != ctx.lineBuckets.rend(); ++it) {
        auto& bucket = *it;
        if (std::abs(rect.top - bucket.top) <= kLineBucketTolerance) {
            bucket.bottom = std::max(bucket.bottom, rect.bottom);
            bucket.minX = std::min(bucket.minX, rect.left);
            bucket.maxX = std::max(bucket.maxX, rect.right);
            bucket.textRectIndices.push_back(idx);
            return;
        }
    }

    if (ctx.lineBuckets.empty() || rect.top > ctx.lineBuckets.back().top) {
        LineBucket bucket;
        bucket.top = rect.top;
        bucket.bottom = rect.bottom;
        bucket.minX = rect.left;
        bucket.maxX = rect.right;
        bucket.textRectIndices.push_back(idx);
        ctx.lineBuckets.push_back(std::move(bucket));
        return;
    }

    LineBucket bucket;
    bucket.top = rect.top;
    bucket.bottom = rect.bottom;
    bucket.minX = rect.left;
    bucket.maxX = rect.right;
    bucket.textRectIndices.push_back(idx);
    auto insertAt = std::lower_bound(
        ctx.lineBuckets.begin(), ctx.lineBuckets.end(), rect.top,
        [](const LineBucket& existing, float top) {
            return existing.top < top;
        });
    ctx.lineBuckets.insert(insertAt, std::move(bucket));
}

void addTextRun(MarkdownContext& ctx, LayoutInfo&& info, const D2D1_POINT_2F& pos,
                       const D2D1_RECT_F& bounds, D2D1_COLOR_F color,
                       size_t docStart, size_t docLength, bool selectable,
                       size_t sourceStart, size_t sourceLength) {
    if (!info.layout) return;

    LayoutTextRun run;
    run.layout = info.layout;
    run.pos = pos;
    run.bounds = bounds;
    run.color = color;
    run.docStart = docStart;
    run.docLength = docLength;
    run.selectable = selectable;
    run.sourceStart = sourceStart;
    run.sourceLength = sourceLength;
    run.utf16ToUtf8 = std::move(info.utf16ToUtf8);
    ctx.layoutTextRuns.push_back(run);

    if (selectable) {
        addTextRect(ctx, bounds, docStart, docLength, ctx.layoutTextRuns.size() - 1);
    }
}

// (LayoutSnapshot is declared in MarkdownLayoutInternal.h.)

LayoutSnapshot takeSnapshot(MarkdownContext& ctx) {
    return {
        ctx.layoutTextRuns.size(),
        ctx.layoutRects.size(),
        ctx.layoutLines.size(),
        ctx.layoutShapes.size(),
        ctx.layoutConnectors.size(),
        ctx.layoutBitmaps.size(),
        ctx.linkRects.size(),
        ctx.textRects.size(),
        ctx.lineBuckets.size(),
        ctx.docText.size(),
        ctx.taskRects.size()
    };
}

void rollbackTo(MarkdownContext& ctx, const LayoutSnapshot& s) {
    for (size_t i = s.textRuns; i < ctx.layoutTextRuns.size(); i++) {
        if (ctx.layoutTextRuns[i].layout) {
            ctx.layoutTextRuns[i].layout->Release();
        }
    }
    for (size_t i = s.shapes; i < ctx.layoutShapes.size(); i++) {
        if (ctx.layoutShapes[i].geometry) {
            ctx.layoutShapes[i].geometry->Release();
        }
    }
    ctx.layoutTextRuns.resize(s.textRuns);
    ctx.layoutRects.resize(s.rects);
    ctx.layoutLines.resize(s.lines);
    ctx.layoutShapes.resize(s.shapes);
    ctx.layoutConnectors.resize(s.connectors);
    ctx.layoutBitmaps.resize(s.bitmaps);
    ctx.linkRects.resize(s.links);
    ctx.textRects.resize(s.textRects);
    ctx.lineBuckets.resize(s.lineBuckets);
    ctx.docText.resize(s.docTextLen);
    ctx.taskRects.resize(s.tasks);
}

void shiftLayoutItems(MarkdownContext& ctx, const LayoutSnapshot& from, float dx) {
    if (dx == 0.0f) return;
    for (size_t i = from.textRuns; i < ctx.layoutTextRuns.size(); i++) {
        auto& r = ctx.layoutTextRuns[i];
        r.pos.x += dx;
        r.bounds.left += dx;
        r.bounds.right += dx;
    }
    for (size_t i = from.rects; i < ctx.layoutRects.size(); i++) {
        auto& r = ctx.layoutRects[i];
        r.rect.left += dx;
        r.rect.right += dx;
    }
    for (size_t i = from.lines; i < ctx.layoutLines.size(); i++) {
        auto& r = ctx.layoutLines[i];
        r.p1.x += dx;
        r.p2.x += dx;
    }
    for (size_t i = from.shapes; i < ctx.layoutShapes.size(); i++) {
        auto& shape = ctx.layoutShapes[i];
        shape.rect.left += dx;
        shape.rect.right += dx;
    }
    for (size_t i = from.connectors; i < ctx.layoutConnectors.size(); i++) {
        auto& connector = ctx.layoutConnectors[i];
        connector.bounds.left += dx;
        connector.bounds.right += dx;
        for (auto& point : connector.points) point.x += dx;
    }
    for (size_t i = from.bitmaps; i < ctx.layoutBitmaps.size(); i++) {
        auto& bitmap = ctx.layoutBitmaps[i].destRect;
        bitmap.left += dx;
        bitmap.right += dx;
    }
    for (size_t i = from.links; i < ctx.linkRects.size(); i++) {
        auto& r = ctx.linkRects[i];
        r.bounds.left += dx;
        r.bounds.right += dx;
    }
    for (size_t i = from.textRects; i < ctx.textRects.size(); i++) {
        auto& r = ctx.textRects[i];
        r.rect.left += dx;
        r.rect.right += dx;
    }
    for (size_t i = from.tasks; i < ctx.taskRects.size(); i++) {
        ctx.taskRects[i].rect.left += dx;
        ctx.taskRects[i].rect.right += dx;
    }

    // A cell can share a line bucket with content laid out before it. Rebuild
    // the affected bucket extents from their rectangles after the shift.
    for (auto& bucket : ctx.lineBuckets) {
        bool affected = false;
        for (size_t idx : bucket.textRectIndices) {
            if (idx >= from.textRects) {
                affected = true;
                break;
            }
        }
        if (!affected) continue;

        bucket.minX = std::numeric_limits<float>::max();
        bucket.maxX = std::numeric_limits<float>::lowest();
        for (size_t idx : bucket.textRectIndices) {
            const auto& rect = ctx.textRects[idx].rect;
            bucket.minX = std::min(bucket.minX, rect.left);
            bucket.maxX = std::max(bucket.maxX, rect.right);
        }
    }
}

float getSpaceWidth(MarkdownContext& ctx, IDWriteTextFormat* format) {
    if (format == ctx.textFormat) return ctx.spaceWidthText;
    if (format == ctx.boldFormat) return ctx.spaceWidthBold;
    if (format == ctx.italicFormat) return ctx.spaceWidthItalic;
    if (format == ctx.codeFormat) return ctx.spaceWidthCode;
    return measureText(ctx, L" ", format);
}

// layoutElement / layoutImage / etc. are declared in MarkdownLayoutInternal.h.

// --- UAX#14 line-break analysis ---
//
// DirectWrite's text analyzer implements the Unicode line breaking
// algorithm, including CJK rules (a break opportunity between almost every
// pair of ideographs, but never before closing punctuation like 。，」or
// after opening brackets). Chinese prose has no spaces, so anything less
// treats an entire sentence as one unbreakable word.

namespace {

class LineBreakAnalysis final : public IDWriteTextAnalysisSource,
                                public IDWriteTextAnalysisSink {
public:
    LineBreakAnalysis(const wchar_t* text, UINT32 length)
        : text_(text), length_(length), breakpoints_(length) {}

    std::vector<DWRITE_LINE_BREAKPOINT> breakpoints_;

    // Stack-allocated and used synchronously: refcounting is inert
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (riid == __uuidof(IDWriteTextAnalysisSource)) {
            *object = static_cast<IDWriteTextAnalysisSource*>(this);
            return S_OK;
        }
        if (riid == __uuidof(IDWriteTextAnalysisSink)) {
            *object = static_cast<IDWriteTextAnalysisSink*>(this);
            return S_OK;
        }
        if (riid == __uuidof(IUnknown)) {
            *object = static_cast<IUnknown*>(static_cast<IDWriteTextAnalysisSource*>(this));
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    // IDWriteTextAnalysisSource
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 position, const WCHAR** text,
                                                UINT32* textLength) override {
        if (position >= length_) { *text = nullptr; *textLength = 0; return S_OK; }
        *text = text_ + position;
        *textLength = length_ - position;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 position, const WCHAR** text,
                                                    UINT32* textLength) override {
        if (position == 0 || position > length_) { *text = nullptr; *textLength = 0; return S_OK; }
        // Hand back a bounded window ending at `position`. Returning the whole
        // prefix makes the analyzer re-scan from the start at every position,
        // which turns AnalyzeLineBreakpoints into O(n^2) work. UAX#14 only
        // looks back a few characters.
        const UINT32 kLookBack = 64;
        const UINT32 start = position > kLookBack ? position - kLookBack : 0;
        *text = text_ + start;
        *textLength = position - start;
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 position, UINT32* textLength,
                                            const WCHAR** localeName) override {
        *localeName = L"en-us";
        *textLength = length_ - position;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 position, UINT32* textLength,
                                                    IDWriteNumberSubstitution** substitution) override {
        *substitution = nullptr;
        *textLength = length_ - position;
        return S_OK;
    }

    // IDWriteTextAnalysisSink
    HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32 position, UINT32 length,
                                                 const DWRITE_LINE_BREAKPOINT* lineBreakpoints) override {
        for (UINT32 i = 0; i < length && position + i < breakpoints_.size(); i++) {
            breakpoints_[position + i] = lineBreakpoints[i];
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32, UINT32, const DWRITE_SCRIPT_ANALYSIS*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32, UINT32, UINT8, UINT8) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution*) override { return S_OK; }

private:
    const wchar_t* text_;
    UINT32 length_;
};

// canBreak[i] == true when a line may break before text[i]; canBreak[len]
// is always true. Falls back to space-only breaking if analysis fails.
} // namespace

// CJK (and fullwidth) ranges: characters UAX#14 would let us break between.
static bool isCjkChar(wchar_t c) {
    return (c >= 0x1100 && c <= 0x11FF) ||   // Hangul Jamo
           (c >= 0x2E80 && c <= 0x303F) ||   // CJK radicals / Kangxi / CJK punct
           (c >= 0x3040 && c <= 0x30FF) ||   // Hiragana + Katakana
           (c >= 0x3400 && c <= 0x4DBF) ||   // CJK Ext A
           (c >= 0x4E00 && c <= 0x9FFF) ||   // CJK Unified
           (c >= 0xA960 && c <= 0xA97F) ||   // Hangul Jamo Ext A
           (c >= 0xAC00 && c <= 0xD7AF) ||   // Hangul syllables
           (c >= 0xF900 && c <= 0xFAFF) ||   // CJK compat ideographs
           (c >= 0xFF00 && c <= 0xFF60);     // Fullwidth forms
}

// Punctuation that must not start a line, so a break BEFORE it is forbidden.
static bool isNoLineStart(wchar_t c) {
    switch (c) {
        case L'\uFF0C': case L'\u3002': case L'\u3001': case L'\uFF1B': case L'\uFF1A':
        case L'\uFF1F': case L'\uFF01': case L'\uFF09': case L'\u3011': case L'\u300B':
        case L'\u300D': case L'\u300F': case L'\u3015': case L'\u3009': case L'\uFF5D':
        case L'\u201D': case L'\u2019': case L'\uFF05': case L'\uFF0E': case L'\u2026':
        case L'.': case L',': case L'!': case L'?': case L':': case L';':
        case L')': case L']': case L'}':
            return true;
        default:
            return false;
    }
}

void analyzeBreakOpportunities(MarkdownContext& ctx, const std::wstring& text, std::vector<bool>& canBreak) {
    canBreak.assign(text.size() + 1, false);
    if (text.empty()) return;
    canBreak[text.size()] = true;

    // Fast path: plain ASCII prose with ordinary token lengths breaks at
    // spaces exactly like the full algorithm — skip the analyzer round trip
    bool simple = true;
    size_t tokenLen = 0;
    for (wchar_t c : text) {
        if (c >= 0x80) { simple = false; break; }
        if (c == L' ') tokenLen = 0;
        else if (++tokenLen > 60) { simple = false; break; }  // long URLs etc. want real breaks
    }
    if (simple) {
        for (size_t i = 1; i < text.size(); i++) {
            if (text[i - 1] == L' ') canBreak[i] = true;
        }
        return;
    }

    bool analyzed = false;
    if (ctx.textAnalyzer) {
        LineBreakAnalysis analysis(text.c_str(), (UINT32)text.size());
        if (SUCCEEDED(ctx.textAnalyzer->AnalyzeLineBreakpoints(
                &analysis, 0, (UINT32)text.size(), &analysis))) {
            for (size_t i = 1; i < text.size(); i++) {
                UINT8 after = analysis.breakpoints_[i - 1].breakConditionAfter;
                canBreak[i] = (after == DWRITE_BREAK_CONDITION_CAN_BREAK ||
                               after == DWRITE_BREAK_CONDITION_MUST_BREAK);
            }
            analyzed = true;
        }
    }
    if (!analyzed) {
        for (size_t i = 1; i < text.size(); i++) {
            if (text[i - 1] == L' ') canBreak[i] = true;
        }
    }

    // CJK runs: make sure they are breakable even when the analysis above is
    // unavailable or offers nothing. Without this a whole ideograph run is one
    // unbreakable unit, so it gets moved to the next line whole and the line
    // before it is left short. Breaks before line-start-forbidden punctuation
    // stay disallowed.
    for (size_t i = 1; i < text.size(); i++) {
        if (canBreak[i]) continue;
        if (isCjkChar(text[i - 1]) && isCjkChar(text[i]) && !isNoLineStart(text[i])) {
            canBreak[i] = true;
        }
    }
}

