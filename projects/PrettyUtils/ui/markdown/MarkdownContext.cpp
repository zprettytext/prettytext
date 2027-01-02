#include "MarkdownContext.h"

// MarkdownContext lifecycle / cache bookkeeping (kept out of the header so it
// stays a readable declaration of the renderer's state).

MarkdownContext::~MarkdownContext() {
    if (aliveFlag) *aliveFlag = false;
    shutdown();
}

void MarkdownContext::storeImageCacheEntry(const std::string& key, ImageEntry entry) {
    if (entry.bitmap) {
        const auto px = entry.bitmap->GetPixelSize();
        entry.bytes = static_cast<size_t>(px.width) * px.height * 4;
    } else {
        entry.bytes = entry.pixels.size();   // pending: budget the CPU pixels
    }
    touchImageCacheEntry(entry);

    auto it = imageCache.find(key);
    if (it != imageCache.end()) {
        imageCacheBytes -= it->second.bytes;
        it->second = std::move(entry);
        imageCacheBytes += it->second.bytes;
    } else {
        auto result = imageCache.emplace(key, std::move(entry));
        imageCacheBytes += result.first->second.bytes;
    }

    // Keep the just-stored key alive, then evict the least-recently-used.
    while (imageCache.size() > IMAGE_CACHE_MAX_ENTRIES ||
           imageCacheBytes > IMAGE_CACHE_BUDGET) {
        auto victim = imageCache.end();
        for (auto candidate = imageCache.begin(); candidate != imageCache.end();
             ++candidate) {
            if (candidate->first == key || candidate->second.pending) continue;
            if (victim == imageCache.end() ||
                candidate->second.lastUsed < victim->second.lastUsed) {
                victim = candidate;
            }
        }
        if (victim == imageCache.end()) break;
        imageCacheBytes -= victim->second.bytes;
        imageCache.erase(victim);
    }
}

void MarkdownContext::clearLayoutCache() {
    // Release every block's retained DirectWrite layouts/geometries before
    // dropping the blocks (Block holds raw pointers, not RAII).
    for (auto& b : blocks) {
        b.releaseLayouts();
    }
    blocks.clear();
    blockIndex.clear();
    currentBlock = nullptr;

    for (auto& run : layoutTextRuns) {
        if (run.layout) run.layout->Release();
    }
    for (auto& shape : layoutShapes) {
        if (shape.geometry) shape.geometry->Release();
    }
    layoutTextRuns.clear();
    layoutRects.clear();
    layoutLines.clear();
    layoutShapes.clear();
    layoutConnectors.clear();
    layoutBitmaps.clear();
    taskRects.clear();
    detailsRects.clear();
    linkRects.clear();
    codeBlocks.clear();
    tableRects.clear();
    tableCellRects.clear();
    textRects.clear();
    lineBuckets.clear();
    docText.clear();
    headings.clear();
    tocEntries.clear();
    headingSlugCounts.clear();
    footnoteAnchors.clear();
    fileRefCache.clear();
    // The block list is gone; probe it again when the next document draws.
    dashedStrokeProbed = false;
}

void MarkdownContext::releaseImageCache() {
    imageCache.clear();
    imageCacheBytes = 0;
    imageCacheUseClock = 0;
}

void MarkdownContext::shutdown() {
    clearLayoutCache();
    releaseImageCache();

    // Document text formats / typography / fallback (created by this module).
    auto rel = [](IDWriteTextFormat*& f) { if (f) { f->Release(); f = nullptr; } };
    rel(textFormat);
    rel(supSubFormat);
    rel(headingFormat);
    rel(codeFormat);
    rel(boldFormat);
    rel(italicFormat);
    rel(boldItalicFormat);
    rel(codeBoldFormat);
    rel(codeItalicFormat);
    rel(codeBoldItalicFormat);
    for (auto& f : headingFormats) rel(f);
    if (bodyTypography) { bodyTypography->Release(); bodyTypography = nullptr; }
    if (codeTypography) { codeTypography->Release(); codeTypography = nullptr; }
    if (fontFallback) { fontFallback->Release(); fontFallback = nullptr; }
    if (textAnalyzer) { textAnalyzer->Release(); textAnalyzer = nullptr; }
    if (brush) { brush->Release(); brush = nullptr; }
    brushTarget = nullptr;
    if (dashedStrokeStyle) { dashedStrokeStyle->Release(); dashedStrokeStyle = nullptr; }

    // The factories / render target / WIC factory are borrowed from the host
    // and are NOT released here.
    d2dFactory = nullptr;
    renderTarget = nullptr;
    deviceContext = nullptr;
    wicFactory = nullptr;
    dwriteFactory = nullptr;
}
