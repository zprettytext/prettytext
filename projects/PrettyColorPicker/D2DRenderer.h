#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>

class DXGICapture;

class D2DRenderer {
public:
    D2DRenderer();
    ~D2DRenderer();

    bool Initialize(HWND hwnd);
    void Cleanup();

    // Must be called once after Initialize so the renderer can build a D2D bitmap
    // from the captured screen data.  Safe to call again after device loss.
    void SetCaptureSource(DXGICapture* capture);

    // Rebuild the screen bitmap from the current capture source.
    void RebuildScreenBitmap();

    // Handle window resize: rebuild render target and screen bitmap.
    void HandleResize();

    void    BeginDraw();
    HRESULT EndDraw();

    void DrawMagnifier(float x, float y, COLORREF* pixels, int gridSize);
    void DrawColorInfo(float x, float y, COLORREF color);

    bool IsPointInMagnifier(int x, int y) const;
    bool IsPointInColorInfo(int x, int y) const;

private:
    void CreateDeviceResources();
    void DiscardDeviceResources();

    HWND m_hwnd = nullptr;
    DXGICapture* m_capture;         // Non-owning; used to (re)create the screen bitmap

    ID2D1Factory*          m_pD2DFactory;
    ID2D1HwndRenderTarget* m_pRenderTarget;
    ID2D1SolidColorBrush*  m_pBrush;
    ID2D1Bitmap*           m_pScreenBitmap;  // Full-screen screenshot
    IDWriteFactory*        m_pDWriteFactory;
    IDWriteTextFormat*     m_pTextFormat;
    IDWriteTextFormat*     m_pSmallTextFormat;

    static constexpr float MAGNIFIER_DIAMETER  = 200.0f;
    static constexpr float MAGNIFIER_OFFSET_X  = 30.0f;
    static constexpr float MAGNIFIER_OFFSET_Y  = 30.0f;
    static constexpr float INFO_PANEL_WIDTH    = 180.0f;
    static constexpr float INFO_PANEL_HEIGHT   = 120.0f;
    static constexpr float INFO_PANEL_OFFSET_Y = 20.0f;

    float m_magnifierCenterX;
    float m_magnifierCenterY;
    float m_infoPanelX;
    float m_infoPanelY;
};
