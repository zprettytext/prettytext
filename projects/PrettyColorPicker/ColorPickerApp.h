#pragma once
#include <windows.h>
#include <memory>
#include "D2DRenderer.h"
#include "DXGICapture.h"
#include "ColorPanel.h"

class ColorPickerApp {
public:
    ColorPickerApp();
    ~ColorPickerApp();

    bool Initialize(HINSTANCE hInstance);
    int  Run();

    void UpdateMousePosition(int x, int y);
    void Render();

    HWND GetHwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    bool CreateAppWindow(HINSTANCE hInstance);

    HINSTANCE  m_hInstance;
    HWND       m_hwnd;
    D2DRenderer m_renderer;
    DXGICapture m_capture;

    // Owned panel — shown after the user picks a color
    std::unique_ptr<ColorPanel> m_panel;
    bool m_panelShown = false;   // prevents WM_DESTROY from posting quit

    int      m_mouseX;
    int      m_mouseY;
    bool     m_hasMousePosition;
    COLORREF m_currentColor;

    static constexpr int      GRID_SIZE      = 11;
    static constexpr UINT_PTR TIMER_ID       = 1;
    static constexpr UINT     TIMER_INTERVAL = 32;

    COLORREF m_pixelGrid[GRID_SIZE * GRID_SIZE];
};
