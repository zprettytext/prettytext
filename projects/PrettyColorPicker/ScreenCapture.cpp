#include "ScreenCapture.h"

ScreenCapture::ScreenCapture()
    : m_screenDC(nullptr)
    , m_memoryDC(nullptr)
    , m_bitmap(nullptr)
    , m_oldBitmap(nullptr)
    , m_bitmapWidth(0)
    , m_bitmapHeight(0)
{
}

ScreenCapture::~ScreenCapture() {
    Cleanup();
}

bool ScreenCapture::Initialize() {
    // Get screen DC
    m_screenDC = GetDC(nullptr);
    if (!m_screenDC) {
        return false;
    }

    // Create compatible memory DC
    m_memoryDC = CreateCompatibleDC(m_screenDC);
    if (!m_memoryDC) {
        ReleaseDC(nullptr, m_screenDC);
        m_screenDC = nullptr;
        return false;
    }

    // Create a small bitmap for capturing regions (e.g., 21x21 is enough for 11x11 at 200% DPI)
    m_bitmapWidth = 21;
    m_bitmapHeight = 21;
    m_bitmap = CreateCompatibleBitmap(m_screenDC, m_bitmapWidth, m_bitmapHeight);
    if (!m_bitmap) {
        DeleteDC(m_memoryDC);
        ReleaseDC(nullptr, m_screenDC);
        m_memoryDC = nullptr;
        m_screenDC = nullptr;
        return false;
    }

    // Select bitmap into memory DC
    m_oldBitmap = (HBITMAP)SelectObject(m_memoryDC, m_bitmap);

    return true;
}

void ScreenCapture::Cleanup() {
    if (m_memoryDC && m_oldBitmap) {
        SelectObject(m_memoryDC, m_oldBitmap);
        m_oldBitmap = nullptr;
    }

    if (m_bitmap) {
        DeleteObject(m_bitmap);
        m_bitmap = nullptr;
    }

    if (m_memoryDC) {
        DeleteDC(m_memoryDC);
        m_memoryDC = nullptr;
    }

    if (m_screenDC) {
        ReleaseDC(nullptr, m_screenDC);
        m_screenDC = nullptr;
    }
}

COLORREF ScreenCapture::GetPixelColor(int x, int y) {
    // Use BitBlt to capture single pixel (more efficient than GetPixel)
    if (!BitBlt(m_memoryDC, 0, 0, 1, 1, m_screenDC, x, y, SRCCOPY)) {
        return RGB(0, 0, 0);
    }

    return GetPixel(m_memoryDC, 0, 0);
}

bool ScreenCapture::CaptureRegion(int centerX, int centerY, int regionSize, COLORREF* pixels) {
    if (!pixels || regionSize <= 0 || regionSize > m_bitmapWidth) {
        return false;
    }

    // Calculate top-left corner of the region
    int halfSize = regionSize / 2;
    int left = centerX - halfSize;
    int top = centerY - halfSize;

    // Capture the region using BitBlt
    if (!BitBlt(m_memoryDC, 0, 0, regionSize, regionSize, m_screenDC, left, top, SRCCOPY)) {
        return false;
    }

    // Read pixels from the captured bitmap
    for (int y = 0; y < regionSize; y++) {
        for (int x = 0; x < regionSize; x++) {
            pixels[y * regionSize + x] = GetPixel(m_memoryDC, x, y);
        }
    }

    return true;
}
