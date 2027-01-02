#include "DXGICapture.h"
#include <algorithm>
#include <shellscalingapi.h>

#pragma comment(lib, "Shcore.lib")

DXGICapture::DXGICapture()
    : m_left(0), m_top(0), m_width(0), m_height(0)
    , m_currentMonitor(nullptr)
    , m_dpi(96)
{}

DXGICapture::~DXGICapture() {}

bool DXGICapture::CaptureAtPoint(int x, int y) {
    HMONITOR hMon = MonitorFromPoint(POINT{ x, y }, MONITOR_DEFAULTTONEAREST);
    if (hMon == m_currentMonitor && IsValid()) return true;
    return CaptureMonitor(hMon);
}

bool DXGICapture::CaptureMonitor(HMONITOR hMonitor) {
    MONITORINFO mi = { sizeof(mi) };
    if (!GetMonitorInfo(hMonitor, &mi)) return false;

    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    m_dpi = dpiX;

    m_left   = mi.rcMonitor.left;
    m_top    = mi.rcMonitor.top;
    m_width  = mi.rcMonitor.right  - mi.rcMonitor.left;
    m_height = mi.rcMonitor.bottom - mi.rcMonitor.top;

    if (m_width <= 0 || m_height <= 0) return false;

    m_pixels.assign(static_cast<size_t>(m_width) * m_height * 4, 0xFF);

    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return false;

    HDC memDC = CreateCompatibleDC(screenDC);
    if (!memDC) { ReleaseDC(nullptr, screenDC); return false; }

    HBITMAP hBmp = CreateCompatibleBitmap(screenDC, m_width, m_height);
    if (!hBmp) {
        DeleteDC(memDC);
        ReleaseDC(nullptr, screenDC);
        return false;
    }

    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, hBmp);
    BitBlt(memDC, 0, 0, m_width, m_height, screenDC, m_left, m_top,
           SRCCOPY | CAPTUREBLT);

    BITMAPINFOHEADER bi = {};
    bi.biSize      = sizeof(bi);
    bi.biWidth     = m_width;
    bi.biHeight    = -m_height;
    bi.biPlanes    = 1;
    bi.biBitCount  = 32;
    bi.biCompression = BI_RGB;

    GetDIBits(memDC, hBmp, 0, m_height, m_pixels.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS);

    for (size_t i = 3; i < m_pixels.size(); i += 4)
        m_pixels[i] = 0xFF;

    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);

    m_currentMonitor = hMonitor;
    return true;
}

COLORREF DXGICapture::GetPixelColor(int x, int y) const {
    int lx = x - m_left;
    int ly = y - m_top;
    if (lx < 0 || ly < 0 || lx >= m_width || ly >= m_height)
        return RGB(0, 0, 0);
    const uint8_t* p = m_pixels.data() + ((size_t)ly * m_width + lx) * 4;
    return RGB(p[2], p[1], p[0]);
}

bool DXGICapture::CaptureRegion(int centerX, int centerY, int regionSize, COLORREF* pixels) const {
    if (!pixels || regionSize <= 0 || m_pixels.empty()) return false;
    int half = regionSize / 2;
    for (int row = 0; row < regionSize; row++) {
        for (int col = 0; col < regionSize; col++) {
            pixels[row * regionSize + col] =
                GetPixelColor(centerX - half + col, centerY - half + row);
        }
    }
    return true;
}

bool DXGICapture::IsPointOutside(int x, int y) const {
    int lx = x - m_left;
    int ly = y - m_top;
    return lx < 0 || ly < 0 || lx >= m_width || ly >= m_height;
}

bool DXGICapture::CreateD2DBitmap(ID2D1RenderTarget* pRT, ID2D1Bitmap** ppBitmap) const {
    if (m_pixels.empty() || !pRT || !ppBitmap) return false;

    FLOAT dpiX, dpiY;
    pRT->GetDpi(&dpiX, &dpiY);

    D2D1_BITMAP_PROPERTIES props = {};
    props.pixelFormat.format    = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    props.dpiX = dpiX;
    props.dpiY = dpiY;

    HRESULT hr = pRT->CreateBitmap(
        D2D1::SizeU(m_width, m_height),
        m_pixels.data(),
        m_width * 4,
        props,
        ppBitmap);
    return SUCCEEDED(hr);
}
