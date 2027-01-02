#include "D2DRenderer.h"
#include "DXGICapture.h"
#include "ColorUtils.h"
#include <cmath>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

D2DRenderer::D2DRenderer()
    : m_hwnd(nullptr)
    , m_capture(nullptr)
    , m_pD2DFactory(nullptr)
    , m_pRenderTarget(nullptr)
    , m_pBrush(nullptr)
    , m_pScreenBitmap(nullptr)
    , m_pDWriteFactory(nullptr)
    , m_pTextFormat(nullptr)
    , m_pSmallTextFormat(nullptr)
    , m_magnifierCenterX(0)
    , m_magnifierCenterY(0)
    , m_infoPanelX(0)
    , m_infoPanelY(0)
{}

D2DRenderer::~D2DRenderer() {
    Cleanup();
}

bool D2DRenderer::Initialize(HWND hwnd) {
    if (m_hwnd)
    {
        return false; // Already initialized with a window handle
    }
    m_hwnd = hwnd;

    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pD2DFactory);
    if (FAILED(hr)) return false;

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&m_pDWriteFactory));
    if (FAILED(hr)) return false;

    hr = m_pDWriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        16.0f, L"en-us", &m_pTextFormat);
    if (FAILED(hr)) return false;

    hr = m_pDWriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.0f, L"en-us", &m_pSmallTextFormat);
    if (FAILED(hr)) return false;

    m_pTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_pTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    m_pSmallTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_pSmallTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    CreateDeviceResources();
    return true;
}

void D2DRenderer::SetCaptureSource(DXGICapture* capture) {
    m_capture = capture;
    // If a render target already exists, create the bitmap immediately.
    if (m_pRenderTarget && m_capture && m_capture->IsValid()) {
        if (m_pScreenBitmap) { m_pScreenBitmap->Release(); m_pScreenBitmap = nullptr; }
        m_capture->CreateD2DBitmap(m_pRenderTarget, &m_pScreenBitmap);
    }
}

void D2DRenderer::RebuildScreenBitmap() {
    if (m_pRenderTarget && m_capture && m_capture->IsValid()) {
        if (m_pScreenBitmap) { m_pScreenBitmap->Release(); m_pScreenBitmap = nullptr; }
        m_capture->CreateD2DBitmap(m_pRenderTarget, &m_pScreenBitmap);
    }
}

void D2DRenderer::HandleResize() {
    DiscardDeviceResources();
    CreateDeviceResources();
}

void D2DRenderer::CreateDeviceResources() {
    if (m_pRenderTarget) return;

    RECT rc;
    GetClientRect(m_hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

    // Opaque render target — the window is a solid overlay, not transparent
    HRESULT hr = m_pD2DFactory->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)),
        D2D1::HwndRenderTargetProperties(m_hwnd, size),
        &m_pRenderTarget);

    if (SUCCEEDED(hr)) {
        m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &m_pBrush);

        // Rebuild the screen bitmap after device loss
        if (m_capture && m_capture->IsValid()) {
            m_capture->CreateD2DBitmap(m_pRenderTarget, &m_pScreenBitmap);
        }
    }
}

void D2DRenderer::DiscardDeviceResources() {
    if (m_pScreenBitmap) { m_pScreenBitmap->Release(); m_pScreenBitmap = nullptr; }
    if (m_pBrush)        { m_pBrush->Release();        m_pBrush = nullptr; }
    if (m_pRenderTarget) { m_pRenderTarget->Release();  m_pRenderTarget = nullptr; }
}

void D2DRenderer::Cleanup() {
    DiscardDeviceResources();
    if (m_pSmallTextFormat) { m_pSmallTextFormat->Release(); m_pSmallTextFormat = nullptr; }
    if (m_pTextFormat)      { m_pTextFormat->Release();      m_pTextFormat = nullptr; }
    if (m_pDWriteFactory)   { m_pDWriteFactory->Release();   m_pDWriteFactory = nullptr; }
    if (m_pD2DFactory)      { m_pD2DFactory->Release();      m_pD2DFactory = nullptr; }
}

void D2DRenderer::BeginDraw() {
    CreateDeviceResources();
    m_pRenderTarget->BeginDraw();

    // Draw the frozen screenshot as the window background.
    // GetSize() returns the render-target size in DIPs (independent of DPI),
    // ensuring the bitmap fills exactly the visible area without up/down-scaling.
    if (m_pScreenBitmap) {
        D2D1_SIZE_F sz = m_pRenderTarget->GetSize();
        m_pRenderTarget->DrawBitmap(m_pScreenBitmap,
            D2D1::RectF(0, 0, sz.width, sz.height),
            1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        m_pRenderTarget->Clear(D2D1::ColorF(0.05f, 0.05f, 0.05f));
    }
}

HRESULT D2DRenderer::EndDraw() {
    HRESULT hr = m_pRenderTarget->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }
    return hr;
}

void D2DRenderer::DrawMagnifier(float mouseX, float mouseY, COLORREF* pixels, int gridSize) {
    if (!m_pRenderTarget || !pixels) return;

    FLOAT dpiX, dpiY;
    m_pRenderTarget->GetDpi(&dpiX, &dpiY);
    float physPerDip = dpiX / 96.0f;

    // Physical coords → DIPs
    float mx = mouseX / physPerDip;
    float my = mouseY / physPerDip;

    // ── Pixel-perfect cell sizing ────────────────────────────────────────────
    // Compute cell side as a whole physical-pixel count so every cell is
    // identical and adjacent cells share an exact physical-pixel boundary.
    int cellPhys  = (int)floorf(MAGNIFIER_DIAMETER * physPerDip / gridSize);
    if (cellPhys < 1) cellPhys = 1;
    int   totalPhys   = cellPhys * gridSize;
    float actualRadius = totalPhys / (2.0f * physPerDip);   // DIPs

    // Smart positioning: flip offset when near edges to avoid overlapping cursor
    float offsetX = MAGNIFIER_OFFSET_X;
    float offsetY = MAGNIFIER_OFFSET_Y;
    
    D2D1_SIZE_F rtSize = m_pRenderTarget->GetSize();
    float magnifierWidth = MAGNIFIER_DIAMETER;
    float magnifierHeight = MAGNIFIER_DIAMETER;
    
    // Check if magnifier would go off-screen with default offset
    if (mx + offsetX + magnifierWidth > rtSize.width) {
        // Flip to left side of cursor
        offsetX = -magnifierWidth - MAGNIFIER_OFFSET_X;
    }
    if (my + offsetY + magnifierHeight > rtSize.height) {
        // Flip to top side of cursor
        offsetY = -magnifierHeight - MAGNIFIER_OFFSET_Y;
    }
    
    // Ensure we don't go off-screen on the other side after flipping
    if (mx + offsetX < 0) offsetX = -mx;
    if (my + offsetY < 0) offsetY = -my;

    float centerX = mx + offsetX + actualRadius;
    float centerY = my + offsetY + actualRadius;

    // Final boundary clamp to ensure magnifier stays within screen
    float minX = actualRadius;
    float minY = actualRadius;
    float maxX = rtSize.width - actualRadius;
    float maxY = rtSize.height - actualRadius;
    centerX = max(minX, min(centerX, maxX));
    centerY = max(minY, min(centerY, maxY));

    m_magnifierCenterX = centerX;
    m_magnifierCenterY = centerY;

    // Grid origin: snap magnifier centre to the nearest physical pixel, then
    // step back exactly half the grid so all cell edges land on pixel boundaries.
    int centerPhysX = (int)roundf(centerX * physPerDip);
    int centerPhysY = (int)roundf(centerY * physPerDip);
    int originPhysX = centerPhysX - totalPhys / 2;
    int originPhysY = centerPhysY - totalPhys / 2;
    float radiusSq  = actualRadius * actualRadius;
    int   halfGrid  = gridSize / 2;

    // Aliased mode: no antialiasing between adjacent colour cells
    m_pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);

    for (int row = 0; row < gridSize; row++) {
        for (int col = 0; col < gridSize; col++) {
            // Integer physical-pixel edges — no floating-point accumulation drift
            int Lp = originPhysX +  col      * cellPhys;
            int Tp = originPhysY +  row      * cellPhys;
            int Rp = originPhysX + (col + 1) * cellPhys;
            int Bp = originPhysY + (row + 1) * cellPhys;

            // Circular clip (in DIPs)
            float pcx = (Lp + Rp) * 0.5f / physPerDip;
            float pcy = (Tp + Bp) * 0.5f / physPerDip;
            float dx  = pcx - centerX;
            float dy  = pcy - centerY;
            if (dx * dx + dy * dy > radiusSq) continue;

            m_pBrush->SetColor(ColorUtils::ColorRefToD2DColor(pixels[row * gridSize + col]));
            m_pRenderTarget->FillRectangle(
                D2D1::RectF(Lp / physPerDip, Tp / physPerDip,
                            Rp / physPerDip, Bp / physPerDip),
                m_pBrush);
        }
    }

    // Centre-pixel highlight (red border, still aliased → crisp)
    {
        int Lp = originPhysX + halfGrid * cellPhys;
        int Tp = originPhysY + halfGrid * cellPhys;
        int Rp = Lp + cellPhys;
        int Bp = Tp + cellPhys;
        m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::Red));
        m_pRenderTarget->DrawRectangle(
            D2D1::RectF(Lp / physPerDip, Tp / physPerDip,
                        Rp / physPerDip, Bp / physPerDip),
            m_pBrush, 2.0f);
    }

    // Restore smooth antialiasing for the circular border
    m_pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    D2D1_ELLIPSE circle = D2D1::Ellipse(
        D2D1::Point2F(centerX, centerY), actualRadius, actualRadius);
    // Draw a wider dark ring first so the white ring has contrast on any background.
    // The 6 px dark stroke extends 3 px each side; the 3 px white stroke covers the
    // inner 1.5 px on each side, leaving ~1.5 px of dark visible as an outline.
    m_pBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.55f));
    m_pRenderTarget->DrawEllipse(circle, m_pBrush, 6.0f);
    m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
    m_pRenderTarget->DrawEllipse(circle, m_pBrush, 3.0f);
}

void D2DRenderer::DrawColorInfo(float mouseX, float mouseY, COLORREF color) {
    if (!m_pRenderTarget) return;

    FLOAT dpiX, dpiY;
    m_pRenderTarget->GetDpi(&dpiX, &dpiY);
    mouseX = mouseX * 96.0f / dpiX;
    mouseY = mouseY * 96.0f / dpiY;

    // Position ColorInfo directly below the magnifier center
    float panelX = m_magnifierCenterX - INFO_PANEL_WIDTH / 2.0f;
    float panelY = m_magnifierCenterY + MAGNIFIER_DIAMETER / 2.0f + INFO_PANEL_OFFSET_Y;

    // Clamp panel position to keep it within screen boundaries
    D2D1_SIZE_F rtSize = m_pRenderTarget->GetSize();
    if (panelX < 0.0f) panelX = 0.0f;
    if (panelX + INFO_PANEL_WIDTH > rtSize.width) panelX = rtSize.width - INFO_PANEL_WIDTH;
    if (panelY + INFO_PANEL_HEIGHT > rtSize.height) {
        // If below would go off-screen, place it above the magnifier instead
        panelY = m_magnifierCenterY - MAGNIFIER_DIAMETER / 2.0f - INFO_PANEL_HEIGHT - INFO_PANEL_OFFSET_Y;
        if (panelY < 0.0f) panelY = 0.0f;
    }

    m_infoPanelX = panelX;
    m_infoPanelY = panelY;

    D2D1_ROUNDED_RECT roundedRect = D2D1::RoundedRect(
        D2D1::RectF(panelX, panelY, panelX + INFO_PANEL_WIDTH, panelY + INFO_PANEL_HEIGHT),
        8.0f, 8.0f);
    m_pBrush->SetColor(D2D1::ColorF(0.1f, 0.1f, 0.1f, 0.92f));
    m_pRenderTarget->FillRoundedRectangle(roundedRect, m_pBrush);
    m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::White, 0.5f));
    m_pRenderTarget->DrawRoundedRectangle(roundedRect, m_pBrush, 1.0f);

    float previewSize = 40.0f;
    float previewX    = panelX + (INFO_PANEL_WIDTH - previewSize) / 2;
    float previewY    = panelY + 10.0f;
    D2D1_ROUNDED_RECT previewRect = D2D1::RoundedRect(
        D2D1::RectF(previewX, previewY, previewX + previewSize, previewY + previewSize),
        4.0f, 4.0f);
    m_pBrush->SetColor(ColorUtils::ColorRefToD2DColor(color));
    m_pRenderTarget->FillRoundedRectangle(previewRect, m_pBrush);
    m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
    m_pRenderTarget->DrawRoundedRectangle(previewRect, m_pBrush, 1.0f);

    std::wstring rgbText = ColorUtils::ColorToRGB(color);
    D2D1_RECT_F rgbRect = D2D1::RectF(
        panelX, previewY + previewSize + 5.0f,
        panelX + INFO_PANEL_WIDTH, previewY + previewSize + 25.0f);
    m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
    m_pRenderTarget->DrawText(rgbText.c_str(), (UINT32)rgbText.length(), m_pTextFormat, rgbRect, m_pBrush);

    std::wstring hexText = ColorUtils::ColorToHex(color);
    D2D1_RECT_F hexRect = D2D1::RectF(
        panelX, rgbRect.bottom,
        panelX + INFO_PANEL_WIDTH, rgbRect.bottom + 20.0f);
    m_pRenderTarget->DrawText(hexText.c_str(), (UINT32)hexText.length(), m_pTextFormat, hexRect, m_pBrush);

    std::wstring hintText = L"Click to copy";
    D2D1_RECT_F hintRect = D2D1::RectF(
        panelX, hexRect.bottom + 5.0f,
        panelX + INFO_PANEL_WIDTH, panelY + INFO_PANEL_HEIGHT - 5.0f);
    m_pBrush->SetColor(D2D1::ColorF(D2D1::ColorF::White, 0.6f));
    m_pRenderTarget->DrawText(hintText.c_str(), (UINT32)hintText.length(), m_pSmallTextFormat, hintRect, m_pBrush);
}

bool D2DRenderer::IsPointInMagnifier(int x, int y) const {
    if (!m_pRenderTarget) return false;
    FLOAT dpiX, dpiY;
    m_pRenderTarget->GetDpi(&dpiX, &dpiY);
    float dx = x * 96.0f / dpiX - m_magnifierCenterX;
    float dy = y * 96.0f / dpiY - m_magnifierCenterY;
    float r  = MAGNIFIER_DIAMETER / 2.0f;
    return (dx * dx + dy * dy) <= (r * r);
}

bool D2DRenderer::IsPointInColorInfo(int x, int y) const {
    if (!m_pRenderTarget) return false;
    FLOAT dpiX, dpiY;
    m_pRenderTarget->GetDpi(&dpiX, &dpiY);
    float fx = x * 96.0f / dpiX;
    float fy = y * 96.0f / dpiY;
    return (fx >= m_infoPanelX && fx <= m_infoPanelX + INFO_PANEL_WIDTH &&
            fy >= m_infoPanelY && fy <= m_infoPanelY + INFO_PANEL_HEIGHT);
}
