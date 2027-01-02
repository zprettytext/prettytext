#pragma once
#include <windows.h>

class ScreenCapture {
public:
    ScreenCapture();
    ~ScreenCapture();

    // Initialize screen capture resources
    bool Initialize();

    // Clean up resources
    void Cleanup();

    // Get the color of a specific pixel at screen coordinates (x, y)
    COLORREF GetPixelColor(int x, int y);

    // Capture a region of pixels centered at (x, y)
    // regionSize should be odd number (e.g., 11 for 11x11 grid)
    // pixels array must be pre-allocated: pixels[regionSize * regionSize]
    bool CaptureRegion(int centerX, int centerY, int regionSize, COLORREF* pixels);

private:
    HDC m_screenDC;      // Screen device context
    HDC m_memoryDC;      // Memory device context for BitBlt
    HBITMAP m_bitmap;    // Bitmap for capturing
    HBITMAP m_oldBitmap; // Old bitmap to restore
    int m_bitmapWidth;   // Bitmap dimensions
    int m_bitmapHeight;
};
