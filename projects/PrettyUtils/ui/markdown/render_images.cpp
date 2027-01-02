// Image loading / bitmap placement (split out of render.cpp).
#include "MarkdownLayoutInternal.h"
#include "image_loader.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <d2d1_3.h>
#include <shlwapi.h>
#include <urlmon.h>

// Record a decoded image on a cache entry: dimensions are known immediately
// (layout needs them), while the D2D bitmap is a device resource created
// later, at draw time, when a render target exists (deferred loading).
static void setPendingImage(ImageEntry& entry,
                            DecodedImage& image) {
    entry.width = std::max(1, static_cast<int>(image.width));
    entry.height = std::max(1, static_cast<int>(image.height));
    entry.pixelWidth = image.width;
    entry.pixelHeight = image.height;
    entry.dpiX = image.dpiX;
    entry.dpiY = image.dpiY;
    entry.pixels = std::move(image.pixels);
    entry.bitmap.Reset();
    entry.failed = false;
}

// Create the D2D bitmap for a pending entry using the current render target.
static bool createDeferredBitmap(MarkdownContext& ctx,
                                 ImageEntry& entry) {
    if (entry.bitmap) return true;
    if (!ctx.renderTarget || entry.pixels.empty() ||
        entry.pixelWidth == 0 || entry.pixelHeight == 0) {
        return false;
    }
    const auto props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        entry.dpiX, entry.dpiY);
    if (FAILED(ctx.renderTarget->CreateBitmap(
            D2D1::SizeU(entry.pixelWidth, entry.pixelHeight),
            entry.pixels.data(), entry.pixelWidth * 4, props,
            entry.bitmap.GetAddressOf()))) {
        return false;
    }
    entry.pixels.clear();
    entry.pixels.shrink_to_fit();
    return true;
}

// Only pixel bytes cross the thread boundary. The UI allocates the result
// before launching so even download/decode allocation failures can complete
// the pending cache entry without an exception terminating the process.
static void asyncImageWorker(HWND hwnd, UINT maxDimension,
                             std::unique_ptr<AsyncImageResult> result) {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    try {
        if (SUCCEEDED(apartment)) {
            wchar_t tempPath[MAX_PATH] = {};
            const std::wstring wideSrc = toWide(result->src);
            if (SUCCEEDED(URLDownloadToCacheFileW(nullptr, wideSrc.c_str(), tempPath,
                                                  MAX_PATH, 0, nullptr))) {
                Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())))) {
                    result->ok = SUCCEEDED(decodeImageFile(wic.Get(), tempPath,
                                                          maxDimension, result->image));
                }
            }
        }
    } catch (const std::exception&) {
        result->ok = false;
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
    // Transfer ownership before posting: the UI can consume immediately.
    auto* delivered = result.release();
    if (!PostMessageW(hwnd, WM_APP_IMAGE_READY, 0, reinterpret_cast<LPARAM>(delivered)))
        delete delivered;
}

// SVG images rasterize at 2x through the Direct2D SVG renderer
// (ID2D1DeviceContext5, Windows 10 1703+). Shapes, paths, and gradients
// render; <text> elements are not supported by D2D's SVG subset.
static bool loadSvgBitmap(MarkdownContext& ctx, const std::wstring& path,
                          ImageEntry& entry) {
    if (!ctx.d2dFactory || !ctx.wicFactory) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::string bytes((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    if (bytes.empty()) return false;

    auto makeDc5 = [&](UINT w, UINT h, IWICBitmap** wicOut,
                       ID2D1DeviceContext5** dcOut) -> bool {
        *wicOut = nullptr;
        *dcOut = nullptr;
        if (FAILED(ctx.wicFactory->CreateBitmap(
                w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand,
                wicOut))) {
            return false;
        }
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        ID2D1RenderTarget* rt = nullptr;
        if (FAILED(ctx.d2dFactory->CreateWicBitmapRenderTarget(*wicOut, props,
                                                               &rt))) {
            (*wicOut)->Release();
            *wicOut = nullptr;
            return false;
        }
        HRESULT hr = rt->QueryInterface(IID_PPV_ARGS(dcOut));
        rt->Release();
        if (FAILED(hr) || !*dcOut) {
            // Pre-1703 Windows: no Direct2D SVG; the alt text shows instead
            (*wicOut)->Release();
            *wicOut = nullptr;
            return false;
        }
        return true;
    };
    auto makeStream = [&]() -> IStream* {
        return SHCreateMemStream((const BYTE*)bytes.data(),
                                 (UINT)bytes.size());
    };

    // Pass 1: parse only, to learn the intrinsic size
    float svgW = 0.0f, svgH = 0.0f;
    {
        IWICBitmap* tmp = nullptr;
        ID2D1DeviceContext5* dc = nullptr;
        if (!makeDc5(4, 4, &tmp, &dc)) return false;
        IStream* stream = makeStream();
        ID2D1SvgDocument* doc = nullptr;
        if (stream &&
            SUCCEEDED(dc->CreateSvgDocument(stream, D2D1::SizeF(512, 512),
                                            &doc)) &&
            doc) {
            ID2D1SvgElement* root = nullptr;
            doc->GetRoot(&root);
            if (root) {
                FLOAT w = 0, h = 0;
                if (SUCCEEDED(root->GetAttributeValue(L"width", &w)) &&
                    SUCCEEDED(root->GetAttributeValue(L"height", &h)) &&
                    w > 0 && h > 0) {
                    svgW = w;
                    svgH = h;
                } else {
                    D2D1_SVG_VIEWBOX vb{};
                    if (SUCCEEDED(root->GetAttributeValue(
                            L"viewBox", D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX,
                            &vb, sizeof(vb))) &&
                        vb.width > 0 && vb.height > 0) {
                        svgW = vb.width;
                        svgH = vb.height;
                    }
                }
                root->Release();
            }
            doc->Release();
        }
        if (stream) stream->Release();
        dc->Release();
        tmp->Release();
    }
    if (svgW <= 0.0f || svgH <= 0.0f) {
        svgW = 300.0f;  // the SVG spec's replaced-element default
        svgH = 150.0f;
    }
    svgW = std::min(svgW, 4096.0f);
    svgH = std::min(svgH, 4096.0f);

    // Pass 2: rasterize at 2x for crisp zooming
    UINT pxW = (UINT)std::ceil(svgW * 2.0f);
    UINT pxH = (UINT)std::ceil(svgH * 2.0f);
    IWICBitmap* wicBitmap = nullptr;
    ID2D1DeviceContext5* dc = nullptr;
    if (!makeDc5(pxW, pxH, &wicBitmap, &dc)) return false;
    bool drawn = false;
    {
        IStream* stream = makeStream();
        ID2D1SvgDocument* doc = nullptr;
        if (stream &&
            SUCCEEDED(dc->CreateSvgDocument(stream, D2D1::SizeF(svgW, svgH),
                                            &doc)) &&
            doc) {
            dc->BeginDraw();
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            dc->SetTransform(D2D1::Matrix3x2F::Scale(2.0f, 2.0f));
            dc->DrawSvgDocument(doc);
            drawn = SUCCEEDED(dc->EndDraw());
            doc->Release();
        }
        if (stream) stream->Release();
    }
    dc->Release();

    if (drawn) {
        // Read the rasterized pixels; the D2D bitmap is created at draw time
        // (deferred loading) so layout needs no render target.
        std::vector<uint8_t> pixels((size_t)pxW * pxH * 4);
        WICRect rect = { 0, 0, (INT)pxW, (INT)pxH };
        if (SUCCEEDED(wicBitmap->CopyPixels(&rect, pxW * 4,
                (UINT)pixels.size(), pixels.data()))) {
            entry.pixels = std::move(pixels);
            entry.pixelWidth = pxW;
            entry.pixelHeight = pxH;
            entry.width = (int)svgW;
            entry.height = (int)svgH;
            entry.dpiX = 192.0f;
            entry.dpiY = 192.0f;
            entry.failed = false;
        }
    }
    wicBitmap->Release();
    return !entry.failed;
}

// Download a remote image through the host-provided downloader (which uses
// AriaDowloadMgr) and decode it. The downloader invokes onDone on the UI
// thread, so the cache can be updated directly - no ctx.hwnd / WM_APP_IMAGE_READY.
static void startRemoteImageDownload(MarkdownContext& ctx, const std::string& src) {
    auto fail = [&ctx, &src]() {
        auto it = ctx.imageCache.find(src);
        if (it != ctx.imageCache.end()) {
            it->second.pending = false;
            it->second.failed = true;
        }
    };
    if (!ctx.downloadImage) {
        fail();
        return;
    }

    std::weak_ptr<bool> weakAlive = ctx.aliveFlag;
    ctx.downloadImage(src, [&ctx, src, weakAlive](bool ok,
                                                  const std::wstring& localPath) {
        // UI thread.
        auto alive = weakAlive.lock();
        if (!alive || !*alive) return;
        auto it = ctx.imageCache.find(src);
        if (it == ctx.imageCache.end()) return;
        if (ok && !localPath.empty()) {
            DecodedImage image;
            const UINT maxDim = ctx.renderTarget
                                    ? ctx.renderTarget->GetMaximumBitmapSize()
                                    : IMAGE_DECODE_MAX_DIMENSION;
            if (SUCCEEDED(decodeImageFile(ctx.wicFactory, localPath.c_str(),
                                         maxDim, image))) {
                ImageEntry entry;
                setPendingImage(entry, image);
                ctx.storeImageCacheEntry(src, std::move(entry));
                if (ctx.onContentChanged) ctx.onContentChanged();
                return;
            }
        }
        // Failure: drop pending so the alt-text placeholder settles.
        it->second.pending = false;
        it->second.failed = true;
    });
}

static ImageEntry& getOrLoadImage(MarkdownContext& ctx, const std::string& src) {
    auto it = ctx.imageCache.find(src);
    if (it != ctx.imageCache.end()) {
        ctx.touchImageCacheEntry(it->second);
        return it->second;
    }

    ImageEntry entry;
    entry.failed = true;  // assume failure

    if (!ctx.wicFactory) {
        ctx.storeImageCacheEntry(src, std::move(entry));
        return ctx.imageCache[src];
    }

    // Decode bound: the render target may not exist during layout, in which
    // case the bitmap is created later; fall back to the decode cap.
    const UINT maxDim = ctx.renderTarget
                            ? ctx.renderTarget->GetMaximumBitmapSize()
                            : IMAGE_DECODE_MAX_DIMENSION;

    std::wstring widePath;

    // Remote images load on a worker thread — a synchronous download here
    // stalled layout for seconds per unreachable URL (#44)
    bool isUrl = (src.rfind("http://", 0) == 0 || src.rfind("https://", 0) == 0);
    if (isUrl) {
        entry.failed = false;
        entry.pending = true;
        ctx.storeImageCacheEntry(src, std::move(entry));
        startRemoteImageDownload(ctx, src);
        return ctx.imageCache[src];
    } else {
        // Resolve relative to the current file's directory. Both strings are
        // UTF-8 and must be widened explicitly: a narrow filesystem::path
        // decodes through the ANSI codepage and mangles non-ASCII paths (#87)
        std::wstring wsrc = toWide(src);
        if (!ctx.currentFile.empty()) {
            std::filesystem::path basePath(toWide(ctx.currentFile));
            std::filesystem::path imgPath = basePath.parent_path() / wsrc;
            widePath = imgPath.wstring();
        } else {
            widePath = wsrc;
        }
    }

    // SVG renders through Direct2D's SVG document support instead of WIC
    {
        std::wstring lower = widePath;
        for (auto& c : lower) c = (wchar_t)towlower(c);
        if (lower.size() > 4 &&
            lower.compare(lower.size() - 4, 4, L".svg") == 0) {
            loadSvgBitmap(ctx, widePath, entry);
            ctx.storeImageCacheEntry(src, std::move(entry));
            return ctx.imageCache[src];
        }
    }

    DecodedImage image;
    if (SUCCEEDED(decodeImageFile(ctx.wicFactory, widePath.c_str(),
                                 maxDim, image)))
        setPendingImage(entry, image);

    ctx.storeImageCacheEntry(src, std::move(entry));
    return ctx.imageCache[src];
}

void layoutImage(MarkdownContext& ctx, const ElementPtr& elem, float& y, float indent, float maxWidth) {
    auto& entry = getOrLoadImage(ctx, elem->url);

    // Layout only needs the (now-known) dimensions; the bitmap itself is
    // created at draw time (see ensureImageBitmaps).
    if (entry.failed || entry.width <= 0 || entry.height <= 0) {
        // Render alt text as placeholder
        std::wstring altText = L"[image";
        std::wstring alt;
        std::string altUtf8;
        std::function<void(const ElementPtr&)> extract = [&](const ElementPtr& e) {
            if (!e) return;
            if (e->type == ElementType::Text) {
                alt += toWide(e->text);
                altUtf8 += e->text;
            } else for (const auto& c : e->children) extract(c);
        };
        for (const auto& c : elem->children) extract(c);
        std::string altTextUtf8 = "[image";
        if (!alt.empty()) {
            altText += L": " + alt;
            altTextUtf8 += ": " + altUtf8;
        }
        altText += L"]";
        altTextUtf8 += "]";

        float lineHeight = ctx.italicFormat->GetFontSize() * 1.7f;
        size_t docStart = ctx.docText.size();
        LayoutInfo info = createLayout(ctx, altText, altTextUtf8, ctx.italicFormat, lineHeight, ctx.bodyTypography);

        D2D1_COLOR_F color = ctx.theme.text;
        color.a = 0.6f;
        D2D1_POINT_2F pos = D2D1::Point2F(indent, y);
        D2D1_RECT_F bounds = D2D1::RectF(indent, y, indent + info.width, y + lineHeight);
        addTextRun(ctx, std::move(info), pos, bounds, color, docStart, altTextUtf8.size(), false);
        ctx.docText += altTextUtf8;
        y += lineHeight;
        return;
    }

    float scale = ctx.contentScale * ctx.zoomFactor;
    float imgW = (float)entry.width;
    float imgH = (float)entry.height;

    // Scale to fit within maxWidth, never upscale
    float displayScale = std::min(1.0f, maxWidth / imgW);
    float displayW = imgW * displayScale;
    float displayH = imgH * displayScale;

    // Cap max height
    float maxH = 600.0f * scale;
    if (displayH > maxH) {
        displayH = maxH;
        displayW = displayH * (imgW / imgH);
    }

    // The bitmap is resolved at draw time from the cache by src.
    LayoutBitmap lb;
    lb.bitmap = entry.bitmap;   // usually null here (deferred)
    lb.destRect = D2D1::RectF(indent, y, indent + displayW, y + displayH);
    lb.src = elem->url;
    ctx.layoutBitmaps.push_back(std::move(lb));

    y += displayH + 12 * scale;
}


// ---- Bitmap realization + async completion (moved from render_core) --------

void ensureImageBitmaps(MarkdownContext& ctx) {
    if (!ctx.renderTarget) return;
    // Only entries that are actually laid out this frame need their bitmap;
    // create them lazily and cache (the pixels are dropped after creation).
    for (auto& kv : ctx.imageCache) {
        ImageEntry& entry = kv.second;
        if (!entry.bitmap && !entry.pixels.empty() && !entry.failed) {
            createDeferredBitmap(ctx, entry);
        }
    }
}

void discardAsyncImage(void* asyncResult) {
    delete static_cast<AsyncImageResult*>(asyncResult);
}

void completeAsyncImage(MarkdownContext& ctx, void* asyncResult) {
    std::unique_ptr<AsyncImageResult> result(static_cast<AsyncImageResult*>(asyncResult));
    if (!result) return;
    // A document/cache reset can make an in-flight download irrelevant.
    const auto pending = ctx.imageCache.find(result->src);
    if (pending == ctx.imageCache.end() || !pending->second.pending) return;

    ImageEntry entry;
    entry.failed = true;
    if (result->ok) setPendingImage(entry, result->image);
    ctx.storeImageCacheEntry(result->src, std::move(entry));

    // Coalesce several completions into one reflow.
    if (ctx.hwnd) SetTimer(ctx.hwnd, TIMER_IMAGE_REFLOW, 60, nullptr);
}
