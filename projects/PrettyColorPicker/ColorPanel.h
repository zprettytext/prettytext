#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>

// Floating panel that appears after a color is picked.
// Shows all supported format strings, each with a Copy button.
// Draggable by its header. Closes on ESC, the × button, or after Copy.
class ColorPanel {
public:
    ColorPanel();
    ~ColorPanel();

    // Create and show the panel near (pickX, pickY) in physical screen coords.
    bool Create(HINSTANCE hInstance, COLORREF color, int pickX, int pickY);

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

    void Render();
    void InitRows();
    void CopyRow(int idx);
    int  HitRow(float dipX, float dipY) const;   // -1 = none
    bool HitClose(float dipX, float dipY) const;

    bool CreateD2D();
    void DestroyD2D();
    void ResizeRT();

    HWND      m_hwnd    = nullptr;
    HINSTANCE m_hInst   = nullptr;
    COLORREF  m_color   = 0;

    // Mouse state (in DIPs)
    float m_mouseX = -1, m_mouseY = -1;
    bool  m_tracking = false;

    struct Row { std::wstring label; std::wstring value; };
    std::vector<Row> m_rows;

    // D2D resources
    ID2D1Factory*          m_pFac  = nullptr;
    ID2D1HwndRenderTarget* m_pRT   = nullptr;
    ID2D1SolidColorBrush*  m_pBrush = nullptr;
    IDWriteFactory*        m_pDW   = nullptr;
    IDWriteTextFormat*     m_pFmtLabel  = nullptr;   // 11 pt
    IDWriteTextFormat*     m_pFmtValue  = nullptr;   // 13 pt Consolas
    IDWriteTextFormat*     m_pFmtHeader = nullptr;   // 15 pt
    IDWriteTextFormat*     m_pFmtBtn    = nullptr;   // 11 pt centered

    // Layout constants (all in DIPs)
    static constexpr float W        = 390.0f;
    static constexpr float HEADER_H = 66.0f;
    static constexpr float ROW_H    = 38.0f;
    static constexpr int   NROWS    = 7;
    static constexpr float H        = HEADER_H + NROWS * ROW_H + 12.0f;

    static constexpr float MX       = 14.0f;   // horizontal margin
    static constexpr float SWATCH   = 34.0f;
    static constexpr float LABEL_W  = 56.0f;
    static constexpr float BTN_W    = 54.0f;
    static constexpr float BTN_H    = 24.0f;
    static constexpr float CLOSE_R  = 11.0f;   // × button radius
};
