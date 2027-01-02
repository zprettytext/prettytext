#include "stdafx.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include <d2d1_3.h>
#include <wrl/client.h>
#include "ImageApp.h"



namespace editor_app {

// One decoded animation (GIF): every frame is already composited and scaled to the size
// the view requested, so playback is just swapping bitmaps.
struct ImageAnimation
{
    std::vector<std::shared_ptr<pixmap>> frames;
    std::vector<int>                     delays;   // milliseconds per frame
};

namespace {

using Microsoft::WRL::ComPtr;

// A preview never shows more than a screen's worth of pixels. Decoding a 45MP photo at
// full resolution would cost ~180MB for nothing, so WIC scales larger images down while
// decoding (it is much cheaper than doing it afterwards).
constexpr UINT kMaxDecodeDimension = 2560;

std::wstring LeafNameOf(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

// ---------------------------------------------------------------------------
// GIF animation
// ---------------------------------------------------------------------------

UINT ReadGifUInt(IWICMetadataQueryReader* meta, const wchar_t* name) {
    PROPVARIANT value;
    PropVariantInit(&value);
    UINT result = 0;
    if (SUCCEEDED(meta->GetMetadataByName(name, &value))) {
        switch (value.vt) {
        case VT_UI1: result = value.bVal; break;
        case VT_UI2: result = value.uiVal; break;
        case VT_UI4: result = value.ulVal; break;
        default: break;
        }
    }
    PropVariantClear(&value);
    return result;
}

bool IsGifPath(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) {
        if (c >= L'A' && c <= L'Z') {
            c += (L'a' - L'A');
        }
    }
    return ext == L".gif";
}

// Premultiplied source-over of one decoded frame onto the animation canvas. GIF frames
// carry their own offset and are usually partial rectangles.
void BlitGifFrame(std::vector<uint8_t>& canvas, UINT canvasW, UINT canvasH,
                  const std::vector<uint8_t>& frame, UINT frameW, UINT frameH,
                  UINT left, UINT top) {
    if (0 == frameW || 0 == frameH) {
        return;
    }
    const UINT x0 = std::min(left, canvasW);
    const UINT y0 = std::min(top, canvasH);
    const UINT x1 = std::min(left + frameW, canvasW);
    const UINT y1 = std::min(top + frameH, canvasH);
    for (UINT y = y0; y < y1; ++y) {
        const uint8_t* src =
            frame.data() + (static_cast<size_t>(y - top) * frameW + (x0 - left)) * 4;
        uint8_t* dst = canvas.data() + (static_cast<size_t>(y) * canvasW + x0) * 4;
        for (UINT x = x0; x < x1; ++x, src += 4, dst += 4) {
            const unsigned alpha = src[3];
            if (0 == alpha) {
                continue;                       // transparent: keep what is underneath
            }
            if (255 == alpha) {
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                dst[3] = 255;
                continue;
            }
            const unsigned inv = 255 - alpha;
            for (int c = 0; c < 4; ++c) {
                dst[c] = static_cast<uint8_t>(
                    std::min<unsigned>(255, src[c] + dst[c] * inv / 255));
            }
        }
    }
}

// Disposal method 2 ("restore to background"): the frame's area becomes transparent.
void ClearGifRect(std::vector<uint8_t>& canvas, UINT canvasW, UINT canvasH,
                  UINT left, UINT top, UINT w, UINT h) {
    const UINT x0 = std::min(left, canvasW);
    const UINT y0 = std::min(top, canvasH);
    const UINT x1 = std::min(left + w, canvasW);
    const UINT y1 = std::min(top + h, canvasH);
    for (UINT y = y0; y < y1; ++y) {
        std::memset(canvas.data() + (static_cast<size_t>(y) * canvasW + x0) * 4, 0,
                    static_cast<size_t>(x1 - x0) * 4);
    }
}

// Copies the composited canvas into a pixmap of the display size. WIC does the
// resampling, once per frame at load time.
std::shared_ptr<pixmap> SnapshotGifCanvas(IWICImagingFactory* wic,
                                          const std::vector<uint8_t>& canvas,
                                          UINT canvasW, UINT canvasH,
                                          UINT outW, UINT outH) {
    ComPtr<IWICBitmap> source;
    if (FAILED(wic->CreateBitmapFromMemory(
            canvasW, canvasH, GUID_WICPixelFormat32bppPBGRA, canvasW * 4,
            static_cast<UINT>(canvas.size()),
            const_cast<BYTE*>(reinterpret_cast<const BYTE*>(canvas.data())),
            source.GetAddressOf()))) {
        return nullptr;
    }
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateBitmapScaler(scaler.GetAddressOf())) ||
        FAILED(scaler->Initialize(source.Get(), outW, outH, WICBitmapInterpolationModeFant))) {
        return nullptr;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return nullptr;
    }
    ComPtr<IWICBitmap> out;
    if (FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad,
                                           out.GetAddressOf()))) {
        return nullptr;
    }
    out->SetResolution(96.0, 96.0);
    return std::make_shared<pixmap>(out.Get());
}

// Multi-frame GIF: composites every frame following the GIF disposal rules. Returns null
// for single-frame files, which the still-image path handles.
std::shared_ptr<ImageAnimation> DecodeAnimation(const std::wstring& path) {
    // A long animation is many full canvases; bound both the frame size and the total.
    constexpr UINT   kMaxFrames = 400;
    constexpr double kByteBudget = 96.0 * 1024.0 * 1024.0;

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf())))) {
        return nullptr;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnDemand,
                                              decoder.GetAddressOf()))) {
        return nullptr;
    }
    UINT frameCount = 0;
    if (FAILED(decoder->GetFrameCount(&frameCount)) || frameCount < 2) {
        return nullptr;
    }
    if (frameCount > kMaxFrames) {
        LOG(WARNING) << "[ImageApp] " << frameCount << " frames is too many, showing one: "
                     << ZW_W2UTF(path);
        return nullptr;
    }

    // The logical screen is the canvas every frame is composited onto.
    UINT canvasW = 0;
    UINT canvasH = 0;
    {
        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(decoder->GetMetadataQueryReader(meta.GetAddressOf()))) {
            canvasW = ReadGifUInt(meta.Get(), L"/logscrdesc/Width");
            canvasH = ReadGifUInt(meta.Get(), L"/logscrdesc/Height");
        }
    }
    if (0 == canvasW || 0 == canvasH) {
        ComPtr<IWICBitmapFrameDecode> first;
        if (FAILED(decoder->GetFrame(0, first.GetAddressOf())) ||
            FAILED(first->GetSize(&canvasW, &canvasH)) || 0 == canvasW || 0 == canvasH) {
            return nullptr;
        }
    }

    double factor = 1.0;
    const double longest = std::max(canvasW, canvasH);
    if (longest > kMaxDecodeDimension) {
        factor = kMaxDecodeDimension / longest;
    }
    const double nativeBytes =
        static_cast<double>(canvasW) * canvasH * 4.0 * frameCount;
    if (nativeBytes * factor * factor > kByteBudget) {
        factor = std::sqrt(kByteBudget / nativeBytes);
    }
    factor = std::clamp(factor, 0.05, 1.0);
    const UINT outW = static_cast<UINT>(std::max(1.0, std::floor(canvasW * factor)));
    const UINT outH = static_cast<UINT>(std::max(1.0, std::floor(canvasH * factor)));

    std::vector<uint8_t> canvas(static_cast<size_t>(canvasW) * canvasH * 4, 0);
    std::vector<uint8_t> previous;   // disposal method 3 restores the canvas before the frame
    auto animation = std::make_shared<ImageAnimation>();

    for (UINT i = 0; i < frameCount; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(i, frame.GetAddressOf()))) {
            break;
        }

        UINT left = 0, top = 0, frameW = 0, frameH = 0, delayCs = 0, disposal = 0;
        {
            ComPtr<IWICMetadataQueryReader> meta;
            if (SUCCEEDED(frame->GetMetadataQueryReader(meta.GetAddressOf()))) {
                left     = ReadGifUInt(meta.Get(), L"/imgdesc/Left");
                top      = ReadGifUInt(meta.Get(), L"/imgdesc/Top");
                frameW   = ReadGifUInt(meta.Get(), L"/imgdesc/Width");
                frameH   = ReadGifUInt(meta.Get(), L"/imgdesc/Height");
                delayCs  = ReadGifUInt(meta.Get(), L"/grctlext/Delay");
                disposal = ReadGifUInt(meta.Get(), L"/grctlext/Disposal");
            }
        }
        if (0 == frameW || 0 == frameH) {
            if (FAILED(frame->GetSize(&frameW, &frameH)) || 0 == frameW || 0 == frameH) {
                break;
            }
        }
        if (3 == disposal) {
            previous = canvas;
        }

        ComPtr<IWICFormatConverter> converter;
        if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf())) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                         WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom))) {
            break;
        }
        std::vector<uint8_t> pixels(static_cast<size_t>(frameW) * frameH * 4);
        if (FAILED(converter->CopyPixels(nullptr, frameW * 4,
                                         static_cast<UINT>(pixels.size()),
                                         pixels.data()))) {
            break;
        }

        BlitGifFrame(canvas, canvasW, canvasH, pixels, frameW, frameH, left, top);

        auto snapshot = SnapshotGifCanvas(wic.Get(), canvas, canvasW, canvasH, outW, outH);
        if (nullptr == snapshot) {
            break;
        }
        animation->frames.push_back(std::move(snapshot));
        // Browsers treat a zero delay as "as fast as possible"; 100ms avoids a flood of
        // repaints and matches what most viewers show.
        animation->delays.push_back(0 == delayCs
                                        ? 100
                                        : std::clamp(static_cast<int>(delayCs) * 10, 20, 2000));

        if (2 == disposal) {
            ClearGifRect(canvas, canvasW, canvasH, left, top, frameW, frameH);
        } else if (3 == disposal) {
            canvas = previous;
        }
    }

    if (animation->frames.size() < 2) {
        return nullptr;   // not really an animation
    }
    return animation;
}

// SVG is vector data, not a bitmap: Direct2D's built-in SVG renderer parses the file
// and rasterizes it into a WIC bitmap. No third-party decoder is involved. Files that use
// features this renderer does not implement (text, CSS, masks, patterns, filters, ...)
// never get here: EditorApp_ResolveFileOpenParas keeps them on the web viewer.
std::shared_ptr<pixmap> RasterizeSvg(const std::wstring& path) {
    // Rasterize at 2x so the viewer's wheel zoom stays sharp up to 200%, but clamp huge
    // view boxes instead of allocating an enormous target.
    constexpr float kOversample         = 2.0f;
    constexpr float kMaxRasterDimension = 4096.0f;

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        LOG(ERROR) << "[ImageApp] cannot read " << ZW_W2UTF(path);
        return nullptr;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff length = file.tellg();
    if (length <= 0) {
        return nullptr;
    }
    file.seekg(0, std::ios::beg);
    std::vector<char> bytes(static_cast<size_t>(length));
    if (!file.read(bytes.data(), static_cast<std::streamsize>(length))) {
        LOG(ERROR) << "[ImageApp] cannot read " << ZW_W2UTF(path);
        return nullptr;
    }

    ComPtr<IWICImagingFactory> wicFactory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wicFactory.GetAddressOf())))) {
        LOG(ERROR) << "[ImageApp] cannot create the WIC factory";
        return nullptr;
    }
    // A factory of its own: this runs on a worker thread, and D2D resources must stay on
    // the thread that created them.
    ComPtr<ID2D1Factory> d2dFactory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 d2dFactory.GetAddressOf()))) {
        LOG(ERROR) << "[ImageApp] cannot create the Direct2D factory";
        return nullptr;
    }

    auto makeStream = [&bytes]() -> ComPtr<IStream> {
        ComPtr<IStream> stream;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()))) {
            return nullptr;
        }
        ULONG written = 0;
        if (FAILED(stream->Write(bytes.data(), static_cast<ULONG>(bytes.size()), &written))) {
            return nullptr;
        }
        LARGE_INTEGER start{};
        stream->Seek(start, STREAM_SEEK_SET, nullptr);
        return stream;
    };

    // Parsing SVG needs a device context, and a device context needs a target bitmap.
    auto createContext = [&](UINT w, UINT h, ComPtr<IWICBitmap>& target)
        -> ComPtr<ID2D1DeviceContext5> {
        if (FAILED(wicFactory->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA,
                                            WICBitmapCacheOnDemand, target.GetAddressOf()))) {
            return nullptr;
        }
        // One pixel is one DIP, like pixmap::load() sets for still images.
        target->SetResolution(96.0, 96.0);
        const auto props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        ComPtr<ID2D1RenderTarget> rt;
        if (FAILED(d2dFactory->CreateWicBitmapRenderTarget(target.Get(), props,
                                                           rt.GetAddressOf()))) {
            return nullptr;
        }
        ComPtr<ID2D1DeviceContext5> dc;
        if (FAILED(rt.As(&dc))) {
            return nullptr;   // pre-Windows 10 1703: no SVG document support
        }
        return dc;
    };

    // Pass 1: parse only, to learn the intrinsic size.
    float svgW = 0.f;
    float svgH = 0.f;
    {
        ComPtr<IWICBitmap> probe;
        ComPtr<ID2D1DeviceContext5> dc = createContext(4, 4, probe);
        if (nullptr == dc) {
            LOG(ERROR) << "[ImageApp] Direct2D SVG support is unavailable, cannot show "
                       << ZW_W2UTF(path);
            return nullptr;
        }
        ComPtr<IStream> stream = makeStream();
        ComPtr<ID2D1SvgDocument> doc;
        if (nullptr == stream ||
            FAILED(dc->CreateSvgDocument(stream.Get(), D2D1::SizeF(512.f, 512.f),
                                         doc.GetAddressOf()))) {
            LOG(WARNING) << "[ImageApp] Direct2D cannot parse " << ZW_W2UTF(path);
            return nullptr;
        }
        ComPtr<ID2D1SvgElement> root;
        doc->GetRoot(root.GetAddressOf());
        if (nullptr != root) {
            FLOAT w = 0.f;
            FLOAT h = 0.f;
            if (SUCCEEDED(root->GetAttributeValue(L"width", &w)) &&
                SUCCEEDED(root->GetAttributeValue(L"height", &h)) && w > 0.f && h > 0.f) {
                svgW = w;
                svgH = h;
            } else {
                D2D1_SVG_VIEWBOX viewBox{};
                if (SUCCEEDED(root->GetAttributeValue(L"viewBox",
                        D2D1_SVG_ATTRIBUTE_POD_TYPE_VIEWBOX, &viewBox, sizeof(viewBox))) &&
                    viewBox.width > 0.f && viewBox.height > 0.f) {
                    svgW = viewBox.width;
                    svgH = viewBox.height;
                }
            }
        }
    }
    if (svgW <= 0.f || svgH <= 0.f) {
        svgW = 300.f;   // the SVG spec's default replaced-element size
        svgH = 150.f;
    }

    float factor = kOversample;
    const float longest = std::max(svgW, svgH);
    if (longest * factor > kMaxRasterDimension) {
        factor = kMaxRasterDimension / longest;
    }
    const UINT pxW = static_cast<UINT>(std::max(1.0f, std::ceil(svgW * factor)));
    const UINT pxH = static_cast<UINT>(std::max(1.0f, std::ceil(svgH * factor)));

    // Pass 2: draw at the raster size.
    ComPtr<IWICBitmap> target;
    ComPtr<ID2D1DeviceContext5> dc = createContext(pxW, pxH, target);
    if (nullptr == dc) {
        return nullptr;
    }
    bool drawn = false;
    {
        ComPtr<IStream> stream = makeStream();
        ComPtr<ID2D1SvgDocument> doc;
        if (nullptr != stream &&
            SUCCEEDED(dc->CreateSvgDocument(stream.Get(), D2D1::SizeF(svgW, svgH),
                                            doc.GetAddressOf()))) {
            dc->BeginDraw();
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            dc->SetTransform(D2D1::Matrix3x2F::Scale(factor, factor));
            dc->DrawSvgDocument(doc.Get());
            drawn = SUCCEEDED(dc->EndDraw());
        }
    }
    if (!drawn) {
        LOG(ERROR) << "[ImageApp] cannot rasterize " << ZW_W2UTF(path);
        return nullptr;
    }
    return std::make_shared<pixmap>(target.Get());
}

bool IsSvgPath(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) {
        if (c >= L'A' && c <= L'Z') {
            c += (L'a' - L'A');
        }
    }
    return ext == L".svg";
}

} // namespace

// Paints the decoded frame: fitted to the pane (never enlarged past 100%), zoomable with
// the wheel and pannable by dragging.
class ImageCanvas : public element
{
public:
    explicit ImageCanvas(std::wstring path) : _path(std::move(path)) {}

    void SetImage(std::shared_ptr<pixmap> image) {
        _image = std::move(image);
        if (nullptr != _image && nullptr == _image->surface()) {
            LOG(ERROR) << "[ImageApp] empty bitmap for " << ZW_W2UTF(_path);
            _image.reset();
        }
        _failed = nullptr == _image;
        _zoom = 1.f;
        _pan  = {0.f, 0.f};
        Refresh();
    }

    // Next animation frame: every frame has the canvas size, so the view keeps its zoom
    // and pan.
    void SetFrame(std::shared_ptr<pixmap> frame) {
        if (nullptr == frame) {
            return;
        }
        _image = std::move(frame);
        Refresh();
    }

    std::any get_cmd(get_cmd_id cmd) const override {
        if (cmd == get_cmd_id::title || cmd == get_cmd_id::tooltip) {
            return LeafNameOf(_path);
        }
        if (cmd == get_cmd_id::file_path) {
            return _path;
        }
        // Document-tab icon and menu, same contract as the web viewer's tab had: the tab
        // shows the app glyph and offers close / close others.
        if (cmd == get_cmd_id::has_icon) {
            return true;
        }
        if (cmd == get_cmd_id::icon_id) {
            return int64_t(icons::file);
        }
        if (cmd == get_cmd_id::tab_menu) {
            return int64_t(ElementUIId_DocTabAppMenu);
        }
        return element::get_cmd(cmd);
    }

    int mouse_interact() const override { return mouse_click; }

    void draw(context const& ctx) override {
        auto state = ctx.canvas.new_state();
        ctx.canvas.ClipRect(_region);

        const auto& style =
            pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);
        ctx.canvas.SetColor(FromColor(style.Get(pretty_theme::ColorId::EditorBack)));
        ctx.canvas.FillRect(_region);

        if (nullptr == _image) {
            if (_failed) {
                ctx.canvas.SetColor(FromColor(style.Get(pretty_theme::ColorId::EditorFront)));
                ctx.canvas.FillText(PR_STR(PR_STR_IMAGE_DECODE_FAILED), _region,
                                    align::middle | align::center);
            }
            return;   // still decoding, or the failure hint above
        }

        const point size = PixelSize();
        const float scale = Scale(size);
        const float w = size.x * scale;
        const float h = size.y * scale;
        const point center = _region.center();
        const rect src{0.f, 0.f, size.x, size.y};
        const rect dest{center.x - w * 0.5f + _pan.x, center.y - h * 0.5f + _pan.y,
                        center.x + w * 0.5f + _pan.x, center.y + h * 0.5f + _pan.y};
        ctx.canvas.DrawImage(*_image, src, dest);
    }

    void set_region(const rect& val) override {
        element::set_region(val);
        ClampPan();
    }

    bool click(context const& ctx, mouse_button btn) override {
        if (btn.state != mouse_button::left) {
            return false;
        }
        if (btn.down) {
            if (btn.num_clicks >= 2) {
                // Double click: back to the fitted view.
                _zoom = 1.f;
                _pan  = {0.f, 0.f};
                ctx.view.refresh(*this);
                return true;
            }
            _panning    = true;
            _dragAnchor = btn.pos;
            _dragPan    = _pan;
            return true;
        }
        _panning = false;
        return true;
    }

    void drag(context const& ctx, mouse_button btn) override {
        if (!_panning || btn.state != mouse_button::left) {
            return;
        }
        _pan.x = _dragPan.x + (btn.pos.x - _dragAnchor.x);
        _pan.y = _dragPan.y + (btn.pos.y - _dragAnchor.y);
        ClampPan();
        ctx.view.refresh(*this);
    }

    bool scroll(context const& ctx, point dir, point /*p*/) override {
        if (nullptr == _image || 0.f == dir.y) {
            return false;
        }
        const float factor = dir.y > 0.f ? (1.f / 1.2f) : 1.2f;
        _zoom = std::clamp(_zoom * factor, 0.1f, 16.f);
        ClampPan();
        ctx.view.refresh(*this);
        return true;
    }

private:
    point PixelSize() const {
        UINT w = 0;
        UINT h = 0;
        if (nullptr == _image || nullptr == _image->surface() ||
            FAILED(_image->surface()->GetSize(&w, &h))) {
            return {0.f, 0.f};
        }
        return {static_cast<float>(w), static_cast<float>(h)};
    }

    // Fit keeps the whole image visible and never enlarges a small one.
    float FitScale(point size) const {
        if (size.x <= 0.0 || size.y <= 0.0 || _region.width() <= 0.0 ||
            _region.height() <= 0.0) {
            return 1.f;
        }
        return static_cast<float>(
            std::min(1.0, std::min(_region.width() / size.x, _region.height() / size.y)));
    }

    float Scale(point size) const { return FitScale(size) * _zoom; }

    // Keeps the image over the pane: no panning while it fits, bounded panning when it
    // is larger than the view.
    void ClampPan() {
        const point size = PixelSize();
        if (size.x <= 0.0 || size.y <= 0.0) {
            _pan = {0.0, 0.0};
            return;
        }
        const float  scale = Scale(size);
        const double overX = std::max(0.0, size.x * scale - _region.width()) * 0.5;
        const double overY = std::max(0.0, size.y * scale - _region.height()) * 0.5;
        _pan.x = std::clamp(_pan.x, -overX, overX);
        _pan.y = std::clamp(_pan.y, -overY, overY);
    }

    void Refresh() {
        // A suspended preview (or a background tab) is not on screen: repainting the
        // window for an animation frame would be wasted work.
        if (!is_visible()) {
            return;
        }
        if (auto* v = get_view()) {
            v->refresh(*this);
        }
    }

    std::wstring           _path;
    std::shared_ptr<pixmap> _image;
    bool                   _failed  = false;
    float                  _zoom    = 1.f;
    point                  _pan     = {0.f, 0.f};
    bool                   _panning = false;
    point                  _dragAnchor;
    point                  _dragPan;
};

ImageApp::ImageApp(view* view_) : BaseApp(view_) {}

ImageApp::~ImageApp() {
    // A pending frame timer must not fire into a half-destroyed app.
    StopAnimation();
}

bool ImageApp::Create(const EditorAppInitParas& paras) {
    _filePath = paras._filePath;
    _canvas   = new ImageCanvas(_filePath);
    _canvas->flexGrow(1.f);
    _canvas->flexShrink(1.f);

    // Decoding a photo or rasterizing an SVG takes longer than a frame, and this app may
    // be created from a double click: both run on a worker, like the icon cache. The app
    // can be gone when the job finishes (tab closed, another file previewed), hence the
    // weak check.
    auto weak = GetWeakPtr();
    const std::wstring path = _filePath;
    const bool isSvg = IsSvgPath(path);
    const bool isGif = IsGifPath(path);
    pixmap_load_options loadOptions;
    loadOptions.max_dimension        = kMaxDecodeDimension;
    loadOptions.prefer_largest_frame = true;
    // The worker decodes the pixels too: the lazy path would do it during the first
    // paint, on the UI thread.
    loadOptions.decode_pixels_now = true;
    TaskManager::Singleton().PostWorkerTask([this, weak, path, isSvg, isGif, loadOptions] {
        auto animation = isGif ? DecodeAnimation(path) : nullptr;
        auto image = (nullptr != animation)
                         ? nullptr
                         : (isSvg ? RasterizeSvg(path) : pixmap::load(path, loadOptions));
        TaskManager::Singleton().PostUITask([this, weak, image, animation] {
            if (weak.WasInvalidated()) {
                return;
            }
            if (nullptr != animation) {
                StartAnimation(std::move(animation));
                return;
            }
            if (nullptr == image) {
                OnImageFailed();
                return;
            }
            StopAnimation();
            if (nullptr != _canvas) {
                _canvas->SetImage(image);
            }
        });
    });
    return true;
}

void ImageApp::StartAnimation(std::shared_ptr<ImageAnimation> animation) {
    if (nullptr == animation || animation->frames.empty()) {
        return;
    }
    StopAnimation();
    _animation  = std::move(animation);
    _frameIndex = 0;
    if (nullptr != _canvas) {
        _canvas->SetImage(_animation->frames[0]);
    }
    ScheduleNextFrame();
}

void ImageApp::ScheduleNextFrame() {
    if (nullptr == _animation || _animation->frames.empty() ||
        _animation->delays.empty()) {
        return;
    }
    const int delay = _animation->delays[_frameIndex % _animation->delays.size()];
    auto weak = GetWeakPtr();
    _frameTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _frameTask, delay, [this, weak] {
            if (weak.WasInvalidated() || nullptr == _animation ||
                _animation->frames.empty()) {
                return;
            }
            _frameIndex = (_frameIndex + 1) % _animation->frames.size();
            if (nullptr != _canvas) {
                _canvas->SetFrame(_animation->frames[_frameIndex]);
            }
            ScheduleNextFrame();
        });
}

void ImageApp::StopAnimation() {
    if (_frameTask >= 0) {
        TaskManager::Singleton().CancelDelayTask(_frameTask);
        _frameTask = -1;
    }
    _animation.reset();
    _frameIndex = 0;
}

void ImageApp::OnImageFailed() {
    LOG(WARNING) << "[ImageApp] cannot render " << ZW_W2UTF(_filePath)
                 << ", falling back to the web viewer";
    BaseAppSink* sink = GetSink();
    if (nullptr != sink) {
        InvokeParas para;
        para.iv    = GetId();
        para.wstrv = _filePath;
        sink->OnEditorAppNotify(EditorAppNotifySinkCmd_FallbackToWebViewer, para);
        return;
    }
    // No host to take over (should not happen for a tab or a preview): show the hint.
    if (nullptr != _canvas) {
        _canvas->SetImage(nullptr);
    }
}

element* ImageApp::GetEditorView() { return _canvas; }

std::any ImageApp::GetCmd(EditorAppGetCmd cmd) {
    switch (cmd) {
    case EditorAppGetCmd_GetTitle:
        return LeafNameOf(_filePath);
    case EditorAppGetCmd_Tooltip:
    case EditorAppGetCmd_GetFilePath:
        return _filePath;
    case EditorAppGetCmd_HasIcon:
        return true;
    case EditorAppGetCmd_IconId:
        return int64_t(icons::file);
    case EditorAppGetCmd_TabMenu:
        return int64_t(ElementUIId_DocTabAppMenu);
    default:
        break;
    }
    return {};
}

} // namespace editor_app
