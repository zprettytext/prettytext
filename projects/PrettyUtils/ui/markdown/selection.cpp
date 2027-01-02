#include "selection.h"
#include "utils.h"

#include <algorithm>
#include <cmath>

namespace {

using Block = Block;
using TextRect = TextRect;
using LineBucket = LineBucket;
using LayoutTextRun = LayoutTextRun;

// The layout run backing a text rect within a block (runIndex is block-local).
const LayoutTextRun* runFor(const Block& block, const TextRect& tr) {
    if (tr.runIndex >= block.textRuns.size()) return nullptr;
    const LayoutTextRun& run = block.textRuns[tr.runIndex];
    if (!run.layout || run.docLength == 0) return nullptr;
    return &run;
}

// Caret offset for a BLOCK-LOCAL point inside (or near) one rect.
size_t offsetInRect(const Block& block, const TextRect& tr, float localX, float localY) {
    if (const LayoutTextRun* run = runFor(block, tr)) {
        BOOL trailing = FALSE, inside = FALSE;
        DWRITE_HIT_TEST_METRICS m{};
        if (SUCCEEDED(run->layout->HitTestPoint(localX - run->pos.x,
                                                localY - run->pos.y,
                                                &trailing, &inside, &m))) {
            // m.textPosition / m.length are UTF-16 layout indices; map them
            // onto the run's UTF-8 byte range via the per-run table.
            const auto& tab = run->utf16ToUtf8;
            size_t utf16 = m.textPosition + (trailing ? m.length : 0);
            if (!tab.empty() && utf16 < tab.size()) {
                return std::clamp(run->docStart + (size_t)tab[utf16],
                                  run->docStart, run->docStart + run->docLength);
            }
            size_t lo = run->docStart;
            size_t hi = run->docStart + run->docLength;
            return std::clamp(run->docStart + m.textPosition, lo, hi);
        }
    }
    if (tr.docLength == 0) return tr.docStart;
    float w = tr.rect.right - tr.rect.left;
    if (w <= 0.0f) return tr.docStart;
    float frac = std::clamp((localX - tr.rect.left) / w, 0.0f, 1.0f);
    return tr.docStart + (size_t)std::lround(frac * (float)tr.docLength);
}

// Doc-offset range covered by a line bucket (block-local rect indices).
void bucketRange(const Block& block, const LineBucket& b, size_t& lo, size_t& hi) {
    lo = SIZE_MAX;
    hi = 0;
    for (size_t idx : b.textRectIndices) {
        if (idx >= block.textRects.size()) continue;
        const TextRect& tr = block.textRects[idx];
        lo = std::min(lo, tr.docStart);
        hi = std::max(hi, tr.docStart + tr.docLength);
    }
}

} // namespace

size_t selectionOffsetAtPoint(const MarkdownContext& ctx, float docX, float docY) {
    if (ctx.blocks.empty() || ctx.docText.empty()) return 0;

    // Locate the block by document Y (O(log n)); when outside every block,
    // clamp to the nearest one vertically.
    const Block* block = ctx.blockIndex.blockAtY(docY);
    if (!block) {
        float bestDist = 1e9f;
        float by = 0.0f;
        for (const auto& b : ctx.blocks) {
            float dist = docY < by ? by - docY
                                   : (docY > by + b.height ? docY - (by + b.height) : 0.0f);
            if (dist < bestDist) { bestDist = dist; block = &b; }
            by += b.height;
        }
        if (!block) return 0;
    }

    const float baseY = ctx.blockIndex.prefixY(block);
    const float localY = docY - baseY;
    const size_t blockBase = block->docStart;   // block text is block-local
    const auto& lineBuckets = block->lineBuckets;
    const auto& textRects = block->textRects;
    if (lineBuckets.empty()) return std::min(blockBase, ctx.docText.size());

    const LineBucket* best = nullptr;
    float bestDist = 1e9f;
    for (const LineBucket& b : lineBuckets) {
        float dist = localY < b.top ? b.top - localY
                                    : (localY > b.bottom ? localY - b.bottom : 0.0f);
        if (dist < bestDist) { bestDist = dist; best = &b; }
    }
    if (!best) return 0;

    const TextRect* nearest = nullptr;
    float nearestDx = 1e9f;
    for (size_t idx : best->textRectIndices) {
        if (idx >= textRects.size()) continue;
        const TextRect& tr = textRects[idx];
        if (docX >= tr.rect.left && docX <= tr.rect.right) {
            size_t local = offsetInRect(*block, tr, docX, localY);
            return std::min(blockBase + local, ctx.docText.size());
        }
        float dx = docX < tr.rect.left ? tr.rect.left - docX : docX - tr.rect.right;
        if (dx < nearestDx) { nearestDx = dx; nearest = &tr; }
    }
    if (!nearest) return 0;
    size_t local = docX < nearest->rect.left ? nearest->docStart
                                              : nearest->docStart + nearest->docLength;
    return std::min(blockBase + local, ctx.docText.size());
}

namespace {
// Byte length of the UTF-8 sequence starting at `b` (1 for ASCII/continuation).
size_t utf8CharLenAt(const std::string& s, size_t b) {
    if (b >= s.size()) return 1;
    const unsigned char c = static_cast<unsigned char>(s[b]);
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

// Byte offset of the character preceding byte `b` (b must be a char start).
size_t prevCharOffset(const std::string& s, size_t b) {
    if (b == 0) return 0;
    size_t i = b - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

bool wordBoundaryAt(const std::string& s, size_t b) {
    const unsigned char c = static_cast<unsigned char>(s[b]);
    if (c >= 0x80) return false;  // non-ASCII chars are word characters
    return isWordBoundary((wchar_t)c);
}
} // namespace

void selectionWordRange(const MarkdownContext& ctx, size_t offset, size_t& start, size_t& end) {
    const std::string& t = ctx.docText;
    if (t.empty()) {
        start = end = 0;
        return;
    }
    if (offset >= t.size()) offset = t.size() - 1;
    // Snap to a character start (never split a UTF-8 sequence).
    while (offset > 0 && ((unsigned char)t[offset] & 0xC0) == 0x80) offset--;
    if (offset > 0 && wordBoundaryAt(t, offset) &&
        !wordBoundaryAt(t, prevCharOffset(t, offset))) {
        offset = prevCharOffset(t, offset);
    }
    if (wordBoundaryAt(t, offset)) {
        start = offset;
        end = offset + utf8CharLenAt(t, offset);
        return;
    }
    start = offset;
    while (start > 0 && !wordBoundaryAt(t, prevCharOffset(t, start))) {
        start = prevCharOffset(t, start);
    }
    end = offset + utf8CharLenAt(t, offset);
    while (end < t.size() && !wordBoundaryAt(t, end)) end += utf8CharLenAt(t, end);
}

bool selectionLineRange(const MarkdownContext& ctx, size_t offset, size_t& start, size_t& end) {
    for (const auto& block : ctx.blocks) {
        if (offset < block.docStart || offset > block.docStart + block.docLength) continue;
        const size_t local = offset - block.docStart;
        for (const LineBucket& b : block.lineBuckets) {
            size_t lo, hi;
            bucketRange(block, b, lo, hi);
            if (lo != SIZE_MAX && lo <= local && local <= hi) {
                start = block.docStart + lo;
                end = block.docStart + hi;
                return true;
            }
        }
    }
    return false;
}

// Horizontal extent (block-local x) selected inside one text rect.
static bool rectSelectedX(const Block& block, const TextRect& tr,
                          size_t lo, size_t hi, float& x0, float& x1) {
    if (tr.runIndex < block.textRuns.size()) {
        const LayoutTextRun& run = block.textRuns[tr.runIndex];
        if (run.layout && run.docLength > 0 && !run.utf16ToUtf8.empty()) {
            const auto& tab = run.utf16ToUtf8;
            size_t utf16Lo = std::lower_bound(tab.begin(), tab.end(),
                                              (uint32_t)(lo - run.docStart)) - tab.begin();
            size_t utf16Hi = std::lower_bound(tab.begin(), tab.end(),
                                              (uint32_t)(hi - run.docStart)) - tab.begin();

            DWRITE_HIT_TEST_METRICS metrics{};
            UINT32 metricCount = 0;
            if (SUCCEEDED(run.layout->HitTestTextRange(
                    (UINT32)utf16Lo, (UINT32)(utf16Hi - utf16Lo),
                    run.pos.x, run.pos.y, &metrics, 1, &metricCount)) &&
                metricCount == 1 && metrics.width > 0.0f) {
                x0 = metrics.left;
                x1 = metrics.left + metrics.width;
                return true;
            }

            FLOAT ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
            DWRITE_HIT_TEST_METRICS edge{};
            if (SUCCEEDED(run.layout->HitTestTextPosition(
                    (UINT32)utf16Lo, FALSE, &ax, &ay, &edge)) &&
                SUCCEEDED(run.layout->HitTestTextPosition(
                    (UINT32)utf16Hi, FALSE, &bx, &by, &edge))) {
                x0 = run.pos.x + std::min(ax, bx);
                x1 = run.pos.x + std::max(ax, bx);
                return x1 > x0;
            }
            return false;
        }
    }

    const float width = tr.rect.right - tr.rect.left;
    if (width <= 0.0f || tr.docLength == 0) return false;
    x0 = tr.rect.left + (float)(lo - tr.docStart) / (float)tr.docLength * width;
    x1 = tr.rect.left + (float)(hi - tr.docStart) / (float)tr.docLength * width;
    return x1 > x0;
}

void selectionBlockBars(const Block& block, float baseY, size_t lo0, size_t hi0,
                        std::vector<D2D1_RECT_F>& out) {
    // One bar per visual line: merge the selected x extent of every text rect
    // in the line bucket. Per-run bars would leave gaps between runs (inline
    // code padding, spaces between separately-styled runs).
    for (const LineBucket& bucket : block.lineBuckets) {
        float x0 = 0.0f, x1 = 0.0f;
        bool any = false;
        for (size_t idx : bucket.textRectIndices) {
            if (idx >= block.textRects.size()) continue;
            const TextRect& tr = block.textRects[idx];
            const size_t lo = std::max(lo0, tr.docStart);
            const size_t hi = std::min(hi0, tr.docStart + tr.docLength);
            if (lo >= hi) continue;

            float rx0 = 0.0f, rx1 = 0.0f;
            if (!rectSelectedX(block, tr, lo, hi, rx0, rx1)) continue;
            if (!any) { x0 = rx0; x1 = rx1; any = true; }
            else { x0 = std::min(x0, rx0); x1 = std::max(x1, rx1); }
        }
        if (any && x1 > x0) {
            out.push_back(D2D1::RectF(x0, baseY + bucket.top,
                                      x1, baseY + bucket.bottom));
        }
    }
}

void selectionHighlightRects(const MarkdownContext& ctx, size_t start, size_t end,
                             std::vector<D2D1_RECT_F>& out) {
    if (start >= end) return;

    // Blocks are in document order and docStart is monotonic, so jump to the
    // first block that can intersect [start, end) instead of walking the whole
    // document (this runs on every paint while a selection exists).
    auto it = std::lower_bound(
        ctx.blocks.begin(), ctx.blocks.end(), start,
        [](const Block& b, size_t value) {
            return b.docStart + b.docLength <= value;
        });
    if (it == ctx.blocks.end()) return;

    float baseY = ctx.blockIndex.prefixY(&*it);
    for (; it != ctx.blocks.end() && it->docStart < end; ++it) {
        const Block& block = *it;
        const size_t bStart = block.docStart;
        const size_t bEnd = block.docStart + block.docLength;
        // Clip the global range to this block, then work in block-local offsets
        // (the runs' and rects' docStart are block-local).
        selectionBlockBars(block, baseY, std::max(start, bStart) - bStart,
                           std::min(end, bEnd) - bStart, out);
        baseY += block.height;
    }
}

std::string selectionTextForRange(const MarkdownContext& ctx, size_t start, size_t end) {
    start = std::min(start, ctx.docText.size());
    end = std::min(end, ctx.docText.size());
    if (start >= end) return {};
    return ctx.docText.substr(start, end - start);
}

void clearSelection(MarkdownContext& ctx) {
    ctx.selecting = false;
    ctx.hasSelection = false;
    ctx.selAnchor = 0;
    ctx.selFocus = 0;
    ctx.selAutoScrollVel = 0.0f;
    ctx.selShiftExtend = false;
}
