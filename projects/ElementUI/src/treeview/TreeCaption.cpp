#include "stdafx.h"
#include "TreeCaption.h"
#include "TreeBaseItem.h"

// D2DCanvas is a host type of the elements library: its header is not part of the
// public include set, but it is reachable through the third-party root (same way
// elements/element/text.hpp includes D2DTextRenderer.h).
#include "elements/lib/host/windows/D2DCanvas.h"

#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"

#include <algorithm>

namespace element_ui {

namespace {

// Tree captions use the UI font (Segoe UI), one step larger than the canvas
// default (14px) so they stay readable inside the 20px rows. The canvas text
// format is fixed at 14px and D2DCanvas::SetFontSize() is a stub, so the caption
// lays out its own text format here.
constexpr float   kCaptionFontSize  = 15.f;
constexpr wchar_t kCaptionFont[]    = L"Segoe UI";
constexpr float   kMeasureMaxWidth  = 100000.f;

IDWriteFactory* CaptionFactory() {
    static Microsoft::WRL::ComPtr<IDWriteFactory> factory =
        DirectDeviceFactory::SingleInstance().GetDWriteFactory();
    return factory.Get();
}

IDWriteTextFormat* CaptionFormat() {
    static Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
    if (!format) {
        IDWriteFactory* factory = CaptionFactory();
        if (nullptr == factory) return nullptr;
        if (FAILED(factory->CreateTextFormat(kCaptionFont, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                             DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                             kCaptionFontSize, L"en-US", &format))) {
            return nullptr;
        }
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return format.Get();
}

IDWriteInlineObject* CaptionEllipsis() {
    static Microsoft::WRL::ComPtr<IDWriteInlineObject> sign;
    if (!sign) {
        IDWriteFactory* factory = CaptionFactory();
        IDWriteTextFormat* format = CaptionFormat();
        if (nullptr == factory || nullptr == format) return nullptr;
        factory->CreateEllipsisTrimmingSign(format, &sign);
    }
    return sign.Get();
}

// Full (untrimmed) width of the caption, used for the doc width / tooltip cache.
float MeasureCaptionWidth(const std::wstring& text) {
    IDWriteFactory* factory = CaptionFactory();
    IDWriteTextFormat* format = CaptionFormat();
    if (nullptr == factory || nullptr == format || text.empty()) return 0.f;

    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(factory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format,
                                         kMeasureMaxWidth, kCaptionFontSize * 2.f, &layout)) ||
        nullptr == layout) {
        return 0.f;
    }

    DWRITE_TEXT_METRICS metrics = {};
    layout->GetMetrics(&metrics);
    return metrics.width;
}

} // namespace

void DrawTreeCaption(context const& ctx, const rect& row, float captionLeft,
                     TreeBaseItem* item, const std::wstring& text, color textColor) {
    const rect area{ captionLeft, row.top, row.right, row.bottom };

    if (nullptr != item && item->_captionWidth < 0.f) {
        // Mirrors TreeView::MeasureItemCaptionWidth(): the cached value is the
        // caption's right edge measured from the row's left edge. Measured once
        // per item (NewTreeItemEx resets it to -1).
        item->_captionWidth = (captionLeft - row.left) + MeasureCaptionWidth(text);
    }

    if (area.width() <= 0.f || area.height() <= 0.f) return;

    IDWriteFactory* factory = CaptionFactory();
    IDWriteTextFormat* format = CaptionFormat();
    if (nullptr == factory || nullptr == format) return;

    D2DCanvas* native = ctx.canvas.GetNativeCanvas();
    if (nullptr == native) return;
    ID2D1DeviceContext* target = native->GetRenderTarget();
    if (nullptr == target) return;

    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(factory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, area.width(),
                                         area.height(), &layout)) || nullptr == layout) {
        return;
    }
    if (IDWriteInlineObject* sign = CaptionEllipsis()) {
        DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 1, 10 };
        layout->SetTrimming(&trimming, sign);
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    DWRITE_TEXT_METRICS metrics = {};
    layout->GetMetrics(&metrics);
    const float top = area.top + (area.height() - metrics.height) / 2.f;

    ctx.canvas.SetColor(textColor);
    const D2D1_DRAW_TEXT_OPTIONS options = static_cast<D2D1_DRAW_TEXT_OPTIONS>(
        D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    target->DrawTextLayout(D2D1::Point2F(area.left, top), layout.Get(), native->GetBrush(),
                           options);
}

rect TreeCaptionRegion(const TreeViewNotify& notifyItem, float captionLeft,
                       const std::wstring& text) {
    TreeBaseItem* item = notifyItem._item ? notifyItem._item->GetRealItem() : nullptr;

    rect rc = notifyItem._rc;
    const float left = static_cast<float>(notifyItem._rc.left) + captionLeft;
    rc.left = left;

    const float width = (nullptr != item && item->_captionWidth > 0.f)
                            ? (item->_captionWidth - captionLeft)
                            : DWriteFontMgr::Singleton().MeasureTextWidth(text);
    rc.right = left + std::max(0.f, width);
    return rc;
}

float TreeCaptionTextWidth(const std::wstring& text) {
    return MeasureCaptionWidth(text);
}

} // namespace element_ui
