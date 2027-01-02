#pragma once
#include <windows.h>
#include <d2d1.h>
#include <vector>
#include <cstdint>

// Captures the monitor where the mouse cursor is located using GDI.
// Stores a BGRA pixel buffer at physical-pixel resolution so that
// screen coordinates map directly to buffer indices.
class DXGICapture {
public:
    DXGICapture();
    ~DXGICapture();

    // Capture the monitor containing the given point.
    bool CaptureAtPoint(int x, int y);

    // Sample a pixel from the captured image (screen coords).
    COLORREF GetPixelColor(int x, int y) const;

    // Fill a regionSize x regionSize grid centred at (centerX, centerY).
    bool CaptureRegion(int centerX, int centerY, int regionSize, COLORREF* pixels) const;

    // Create a Direct2D bitmap from the captured buffer.
    // Must be called after the render target exists; re-call after device loss.
    bool CreateD2DBitmap(ID2D1RenderTarget* pRenderTarget, ID2D1Bitmap** ppBitmap) const;

    bool IsValid()     const { return !m_pixels.empty(); }
    int  GetLeft()     const { return m_left; }
    int  GetTop()      const { return m_top; }
    int  GetWidth()    const { return m_width; }
    int  GetHeight()   const { return m_height; }

    // Check if the given point is outside the currently captured monitor.
    bool IsPointOutside(int x, int y) const;

    // Get the DPI of the currently captured monitor (returns 96 for 100% scaling).
    UINT GetDpi() const { return m_dpi; }

private:
    bool CaptureMonitor(HMONITOR hMonitor);

    std::vector<uint8_t> m_pixels;  // BGRA, row-major, physical resolution
    int m_left, m_top, m_width, m_height;
    HMONITOR m_currentMonitor;
    UINT m_dpi = 96;
};
