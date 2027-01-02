#include "MarkdownLayoutInternal.h"

#include <unordered_set>

// Document orchestration + block-index machinery.
// NOTE: closes the anonymous namespace opened in render_helpers.inc.

static size_t findFirstSourceOffset(const ElementPtr& elem) {
    if (!elem) return SIZE_MAX;
    if (elem->sourceOffset != SIZE_MAX) return elem->sourceOffset;
    for (const auto& child : elem->children) {
        size_t off = findFirstSourceOffset(child);
        if (off != SIZE_MAX) return off;
    }
    return SIZE_MAX;
}

// Count total elements in AST for vector pre-allocation
static size_t countElements(const ElementPtr& elem) {
    if (!elem) return 0;
    size_t count = 1;
    for (const auto& child : elem->children) {
        count += countElements(child);
    }
    return count;
}

namespace {

// Reset layout state and prepare for laying out blocks. Returns false when
// there is nothing to lay out (no document).
// Move the scratch output (ctx.layoutXxx, written by layoutElement) into the
// block's own lists. Y stays relative to the block top.
static void moveScratchToBlock(MarkdownContext& ctx, Block& b) {
    b.textRuns.swap(ctx.layoutTextRuns);
    b.rects.swap(ctx.layoutRects);
    b.lines.swap(ctx.layoutLines);
    b.shapes.swap(ctx.layoutShapes);
    b.connectors.swap(ctx.layoutConnectors);
    b.bitmaps.swap(ctx.layoutBitmaps);
    b.textRects.swap(ctx.textRects);
    b.lineBuckets.swap(ctx.lineBuckets);
    b.detailsRects.swap(ctx.detailsRects);
    b.taskRects.swap(ctx.taskRects);
    b.linkRects.swap(ctx.linkRects);
    b.codeBlocks.swap(ctx.codeBlocks);
    b.tableRects.swap(ctx.tableRects);
    b.tableCellRects.swap(ctx.tableCellRects);
}

// Gather the document's headings (text + slug) before layout. Uses a local
// slug counter so headingSlugCounts stays untouched for layoutHeading.
static void collectTocEntries(MarkdownContext& ctx) {
    ctx.tocEntries.clear();
    if (!ctx.root) return;
    std::unordered_map<std::string, int> counts;
    std::function<void(const ElementPtr&)> walk = [&](const ElementPtr& e) {
        if (!e) return;
        if (e->type == ElementType::Heading && e->level >= 1 && e->level <= 6) {
            std::wstring text;
            std::function<void(const ElementPtr&)> extract =
                [&](const ElementPtr& n) {
                    if (!n) return;
                    if (n->type == ElementType::Text) text += toWide(n->text);
                    else for (const auto& c : n->children) extract(c);
                };
            for (const auto& c : e->children) extract(c);
            std::string base = slugifyHeading(text);
            int& n = counts[base];
            std::string id = (n == 0) ? base : (base + "-" + std::to_string(n));
            n++;
            ctx.tocEntries.push_back({text, e->level, id});
        }
        for (const auto& c : e->children) walk(c);
    };
    for (const auto& c : ctx.root->children) walk(c);
}

bool layoutBegin(MarkdownContext& ctx) {
    ctx.clearLayoutCache();
    ctx.layoutTimeUs = 0;

    if (!ctx.root) {
        ctx.contentHeight = 0;
        ctx.contentWidth = static_cast<float>(ctx.width);
        ctx.layoutComplete = true;
        return false;
    }

    // [TOC] is usually the first block, but the headings it lists are laid out
    // later; collect them up front (same slug rules as layoutHeading, so the
    // links resolve).
    collectTocEntries(ctx);

    // Stable Block addresses: the block index stores Block* pointers.
    ctx.blocks.reserve(ctx.root->children.size());

    // Pre-allocate vectors based on estimated element count
    size_t elemCount = countElements(ctx.root);
    ctx.layoutTextRuns.reserve(elemCount * 2);
    ctx.layoutRects.reserve(elemCount);
    ctx.layoutLines.reserve(elemCount);
    ctx.layoutShapes.reserve(elemCount);
    ctx.layoutConnectors.reserve(elemCount);
    ctx.linkRects.reserve(elemCount / 4);
    ctx.textRects.reserve(elemCount * 2);
    ctx.lineBuckets.reserve(elemCount);
    ctx.docText.reserve(elemCount * 20);  // ~20 chars per element average

    float scale = ctx.contentScale * ctx.zoomFactor;

    float layoutWidth = documentViewportWidth(ctx);

    ctx.layoutIndent = 40.0f * scale;
    ctx.layoutMaxWidth = layoutWidth - ctx.layoutIndent * 2;
    // Reading column (#82): a centered percentage of the window, with a
    // separate preference for fullscreen (zen). Edit-mode panes are exempt.
    {
        int pct = ctx.zenMode ? ctx.zenWidthPct : ctx.readingWidthPct;
        if (pct < 100 && !ctx.editMode) {
            float column = ctx.layoutMaxWidth * (float)pct / 100.0f;
            ctx.layoutIndent += (ctx.layoutMaxWidth - column) / 2.0f;
            ctx.layoutMaxWidth = column;
        }
    }
    // Content starts below the title-bar tab strip; the strip paints over
    // anything that scrolls up under it. On the edit-mode floating sheet
    // (design 10a) content instead starts just inside the sheet's top
    // edge — the sheet rises past the strip, so the page top is its own.
    // Embedded renderer: no window chrome; start just below the top edge.
    ctx.layoutCursorY = 20.0f * scale;
    ctx.layoutNextBlock = 0;
    ctx.layoutComplete = false;
    ctx.contentWidth = layoutWidth;
    ctx.scrollAnchors.clear();
    ctx.layoutTableSeq = 0;
    ctx.layoutDiagramSeq = 0;
    return true;
}

// Lay out top-level blocks until targetY is passed (targetY < 0: no limit) or
// budgetUs is exhausted (budgetUs <= 0: no limit). Returns true when all
// blocks are done.
bool layoutStep(MarkdownContext& ctx, float targetY, int64_t budgetUs) {
    auto t0 = Clock::now();
    const auto& children = ctx.root->children;
    float y = ctx.layoutCursorY;
    // Global text offset where the next block's text starts (chunk resume).
    size_t textTotal = 0;
    for (const auto& b : ctx.blocks) textTotal += b.docLength;

    while (ctx.layoutNextBlock < children.size()) {
        if (targetY >= 0.0f && y > targetY) break;
        if (budgetUs > 0 && usElapsed(t0) > budgetUs) break;

        const auto& child = children[ctx.layoutNextBlock];
        // Record scroll anchor from source offset
        size_t offset = findFirstSourceOffset(child);
        (void)offset;
        // Endnotes can move definitions ahead of their source order. Keep the
        // editor/preview mapping ordered; note jumps use their explicit anchors.
        if (offset != SIZE_MAX && child->type != ElementType::Footnotes &&
            (ctx.scrollAnchors.empty() || ctx.scrollAnchors.back().sourceOffset < offset)) {
            ctx.scrollAnchors.push_back({offset, y});
        }

        // Lay out one top-level block with Y relative to its own top, then
        // hand its output to the block and register it in the height index.
        ctx.blocks.emplace_back();
        Block& b = ctx.blocks.back();
        b.element = child;
        b.sourceOffset = offset;
        b.hash = hashElement(child);

        // Block-local text: layoutElement appends to ctx.docText starting at 0,
        // so every item's doc offset is relative to this block. The global
        // docText is the running concatenation.
        ctx.docText.clear();
        float relY = 0.0f;
        const size_t headingMark = ctx.headings.size();
        layoutElement(ctx, child, relY, ctx.layoutIndent, ctx.layoutMaxWidth);
        // Headings are recorded with a block-local Y; remember the owning block
        // so MarkdownAnchorY can add its document top when it is queried.
        for (size_t i = headingMark; i < ctx.headings.size(); ++i) {
            ctx.headings[i].blockSource = b.sourceOffset;
        }
        b.height = relY;
        b.text = std::move(ctx.docText);
        ctx.docText.clear();
        moveScratchToBlock(ctx, b);

        b.docStart = textTotal;
        b.docLength = b.text.size();
        textTotal += b.docLength;

        ctx.blockIndex.insert(&b);

        y += b.height;
        ctx.layoutNextBlock++;
    }

    ctx.layoutCursorY = y;
    // Partial content height grows as layout fills in (keeps scrollbar sane)
    float scale = ctx.contentScale * ctx.zoomFactor;
    ctx.contentHeight = y + 40.0f * scale;
    return ctx.layoutNextBlock >= children.size();
}

// Rebuild the global docText as the concatenation of the blocks' text and
// (re)assign each block's global doc offset. O(total text), cheap.
static void rebuildGlobalText(MarkdownContext& ctx) {
    size_t off = 0;
    ctx.docText.clear();
    for (auto& b : ctx.blocks) {
        b.docStart = off;
        b.docLength = b.text.size();
        off += b.docLength;
        ctx.docText += b.text;
    }
}

void layoutFinish(MarkdownContext& ctx) {
    rebuildGlobalText(ctx);
    ctx.layoutComplete = true;
}

} // namespace

void layoutDocument(MarkdownContext& ctx) {
    auto t0 = Clock::now();
    if (layoutBegin(ctx)) {
        layoutStep(ctx, -1.0f, -1);
        layoutFinish(ctx);
    }
    ctx.layoutDirty = false;
    ctx.layoutTimeUs += (size_t)usElapsed(t0);
}

void layoutDocumentViewportFirst(MarkdownContext& ctx) {
    auto t0 = Clock::now();
    if (layoutBegin(ctx)) {
        // Lay out through two viewports past the current scroll so the first
        // frame presents immediately; the rest continues in chunks.
        float targetY = ctx.scrollY + (float)ctx.height * 2.0f;
        if (layoutStep(ctx, targetY, -1)) {
            layoutFinish(ctx);
        }
    }
    ctx.layoutDirty = false;
    ctx.layoutTimeUs += (size_t)usElapsed(t0);
}

bool layoutDocumentContinue(MarkdownContext& ctx, int64_t budgetUs) {
    if (ctx.layoutComplete) return true;
    auto t0 = Clock::now();
    bool done = layoutStep(ctx, -1.0f, budgetUs);
    if (done) layoutFinish(ctx);
    ctx.layoutTimeUs += (size_t)usElapsed(t0);
    return done;
}

void relayoutBlock(MarkdownContext& ctx, Block* block) {
    if (!block || !block->element) return;

    // Rebuild this block alone (Y relative to its own top).
    block->releaseLayouts();
    block->textRuns.clear();
    block->rects.clear();
    block->lines.clear();
    block->shapes.clear();
    block->connectors.clear();
    block->bitmaps.clear();
    block->textRects.clear();
    block->lineBuckets.clear();
    block->detailsRects.clear();
    block->taskRects.clear();
    block->linkRects.clear();
    block->codeBlocks.clear();
    block->tableRects.clear();
    block->tableCellRects.clear();

    // Build the block's new text into a scratch docText (ctx.docText is the
    // global; save and restore it around the block layout).
    std::string savedDoc = std::move(ctx.docText);
    ctx.docText.clear();
    float relY = 0.0f;
    layoutElement(ctx, block->element, relY, ctx.layoutIndent, ctx.layoutMaxWidth);
    block->height = relY;
    block->text = std::move(ctx.docText);
    ctx.docText = std::move(savedDoc);
    moveScratchToBlock(ctx, *block);
    block->hash = hashElement(block->element);

    // O(log n) height update: other blocks' geometry is untouched.
    ctx.blockIndex.updateHeight(block, block->height);
    ctx.contentHeight = ctx.blockIndex.totalHeight() +
                        40.0f * ctx.contentScale * ctx.zoomFactor;

    // Rebuild the global docText + all block doc offsets (cheap, O(total text)).
    rebuildGlobalText(ctx);
}

// Re-parse the whole source and rebuild the block list, REUSING the geometry
// of blocks whose subtree hash is unchanged (so a small edit re-lays-out only
// the affected block). The global docText + height index are rebuilt cheaply.
void updateDocumentSource(MarkdownContext& ctx, const std::string& source) {
    auto result = parseDocument(ctx.parser, source, ctx.currentFile);
    if (!result.success) return;

    auto newRoot = result.root;
    const auto& elems = newRoot->children;

    std::vector<Block> oldBlocks = std::move(ctx.blocks);
    std::vector<Block> newBlocks;
    newBlocks.reserve(elems.size());

    ctx.blockIndex.clear();
    ctx.docText.clear();
    ctx.dashedStrokeProbed = false;

    const float scale = ctx.contentScale * ctx.zoomFactor;
    float y = 20.0f * scale;   // initial top padding (matches layoutBegin)
    size_t textTotal = 0;
    size_t j = 0;              // cursor into oldBlocks
    const size_t lookahead = 128;

    for (const auto& e : elems) {
        const uint64_t h = hashElement(e);

        // Greedy in-order match by hash (bounded lookahead) => reuse geometry.
        size_t found = SIZE_MAX;
        for (size_t k = j; k < oldBlocks.size() && k < j + lookahead; k++) {
            if (oldBlocks[k].hash == h) { found = k; break; }
        }

        newBlocks.emplace_back();
        Block& b = newBlocks.back();
        if (found != SIZE_MAX) {
            b = std::move(oldBlocks[found]);
            b.element = e;
            b.sourceOffset = findFirstSourceOffset(e);
            j = found + 1;
        } else {
            b.element = e;
            b.sourceOffset = findFirstSourceOffset(e);
            b.hash = h;
            ctx.docText.clear();
            float relY = 0.0f;
            const size_t headingMark = ctx.headings.size();
            layoutElement(ctx, e, relY, ctx.layoutIndent, ctx.layoutMaxWidth);
            for (size_t i = headingMark; i < ctx.headings.size(); ++i) {
                ctx.headings[i].blockSource = b.sourceOffset;
            }
            b.height = relY;
            b.text = std::move(ctx.docText);
            ctx.docText.clear();
            moveScratchToBlock(ctx, b);
        }
        b.docStart = textTotal;
        b.docLength = b.text.size();
        textTotal += b.docLength;
        y += b.height;
    }

    // Drop the unmatched old blocks' retained layouts.
    for (auto& b : oldBlocks) b.releaseLayouts();

    ctx.blocks = std::move(newBlocks);
    ctx.root = newRoot;

    rebuildGlobalText(ctx);
    ctx.blockIndex.clear();
    for (auto& b : ctx.blocks) ctx.blockIndex.insert(&b);

    // Headings are recorded while their block is laid out and keep a block-local
    // Y, so entries whose block was replaced are stale: drop them (a newer entry
    // for the same source offset wins) instead of letting them accumulate across
    // edits. MarkdownAnchorY resolves the surviving ones through the height index.
    {
        std::unordered_set<size_t> liveSources;
        liveSources.reserve(ctx.blocks.size());
        for (const auto& b : ctx.blocks) liveSources.insert(b.sourceOffset);

        std::unordered_set<size_t> seen;
        std::vector<MarkdownContext::HeadingInfo> kept;
        kept.reserve(ctx.headings.size());
        for (auto it = ctx.headings.rbegin(); it != ctx.headings.rend(); ++it) {
            if (it->blockSource != SIZE_MAX) {
                if (!liveSources.count(it->blockSource)) continue;
                if (!seen.insert(it->blockSource).second) continue;
            }
            kept.push_back(std::move(*it));
        }
        std::reverse(kept.begin(), kept.end());
        ctx.headings = std::move(kept);
    }

    ctx.contentHeight = y + 40.0f * scale;
    ctx.layoutComplete = true;
    ctx.layoutDirty = false;
}

// ensureImageBitmaps / discardAsyncImage / completeAsyncImage live in
// render_images.cpp (they use the image-private deferred-bitmap helpers).

void ensureLayoutComplete(MarkdownContext& ctx) {
    if (ctx.layoutDirty) {
        layoutDocument(ctx);
        return;
    }
    if (!ctx.layoutComplete) {
        auto t0 = Clock::now();
        layoutStep(ctx, -1.0f, -1);
        layoutFinish(ctx);
        ctx.layoutTimeUs += (size_t)usElapsed(t0);
    }
}


// Public face of the role resolver for the exporters (the implementation
// lives in this file's anonymous namespace beside the palette helpers)
D2D1_COLOR_F resolveDiagramRole(const MarkdownContext& ctx, const mermaidext::Prim& prim,
                                mermaidext::Role role) {
    return resolveDiagramRoleImpl(ctx, prim, role);
}
