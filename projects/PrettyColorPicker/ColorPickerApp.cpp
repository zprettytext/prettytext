#include "ColorPickerApp.h"
#include "ColorUtils.h"
#include <windowsx.h>

ColorPickerApp::ColorPickerApp()
    : m_hInstance(nullptr), m_hwnd(nullptr)
    , m_mouseX(0), m_mouseY(0)
    , m_hasMousePosition(false)
    , m_currentColor(RGB(0, 0, 0))
{
    ZeroMemory(m_pixelGrid, sizeof(m_pixelGrid));
}

ColorPickerApp::~ColorPickerApp() {}

bool ColorPickerApp::Initialize(HINSTANCE hInstance) {
    m_hInstance = hInstance;

    POINT pt; GetCursorPos(&pt);
    if (!m_capture.CaptureAtPoint(pt.x, pt.y)) {
        MessageBoxW(nullptr, L"Screen capture failed", L"Color Picker", MB_OK | MB_ICONERROR);
        return false;
    }

    if (!CreateAppWindow(hInstance)) return false;
   
    m_renderer.SetCaptureSource(&m_capture);

    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    return true;
}

bool ColorPickerApp::CreateAppWindow(HINSTANCE hInstance) {
    WNDCLASSEXW wcex = {};
    wcex.cbSize        = sizeof(WNDCLASSEX);
    wcex.style         = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc   = WndProc;
    wcex.cbWndExtra    = sizeof(LONG_PTR);
    wcex.hInstance     = hInstance;
    wcex.hCursor       = LoadCursor(nullptr, IDC_CROSS);
    wcex.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wcex.lpszClassName = L"ColorPickerWindowClass";
    if (!RegisterClassExW(&wcex)) return false;

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"ColorPickerWindowClass", L"Color Picker",
        WS_POPUP,
        m_capture.GetLeft(), m_capture.GetTop(),
        m_capture.GetWidth(), m_capture.GetHeight(),
        nullptr, nullptr, hInstance, this);

    return m_hwnd != nullptr;
}

int ColorPickerApp::Run() {
    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void ColorPickerApp::UpdateMousePosition(int x, int y) {
    bool monitorSwitched = false;
    if (m_capture.IsPointOutside(x, y)) {
        if (!m_capture.CaptureAtPoint(x, y)) return;
        // Resize and reposition window to match the new monitor
        SetWindowPos(m_hwnd, HWND_TOPMOST,
                     m_capture.GetLeft(), m_capture.GetTop(),
                     m_capture.GetWidth(), m_capture.GetHeight(),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        m_renderer.RebuildScreenBitmap();
        monitorSwitched = true;
    }
    m_mouseX = x;
    m_mouseY = y;
    m_hasMousePosition = true;
    m_capture.CaptureRegion(x, y, GRID_SIZE, m_pixelGrid);
    int centerIdx = (GRID_SIZE / 2) * GRID_SIZE + (GRID_SIZE / 2);
    m_currentColor = m_pixelGrid[centerIdx];
    InvalidateRect(m_hwnd, nullptr, FALSE);
    if (monitorSwitched) {
        // Force an immediate repaint so the new monitor's screenshot
        // appears right away, avoiding a flicker of stale content.
        UpdateWindow(m_hwnd);
    }
}

void ColorPickerApp::Render() {
    m_renderer.BeginDraw();
    if (m_hasMousePosition) {
        float relX = (float)(m_mouseX - m_capture.GetLeft());
        float relY = (float)(m_mouseY - m_capture.GetTop());
        m_renderer.DrawMagnifier(relX, relY, m_pixelGrid, GRID_SIZE);
        m_renderer.DrawColorInfo(relX, relY, m_currentColor);
    }
    m_renderer.EndDraw();
}

LRESULT CALLBACK ColorPickerApp::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    ColorPickerApp* pApp = nullptr;

    if (message == WM_CREATE) {
      
        pApp = (ColorPickerApp*)((CREATESTRUCT*)lParam)->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)pApp);
        pApp->m_renderer.Initialize(hwnd);
        SetTimer(hwnd, TIMER_ID, TIMER_INTERVAL, nullptr);
    } else {
        pApp = (ColorPickerApp*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    }

    if (pApp) {
        switch (message) {
        case WM_TIMER:
            if (wParam == TIMER_ID) {
                POINT pt; GetCursorPos(&pt);
                pApp->UpdateMousePosition(pt.x, pt.y);
            }
            return 0;

        case WM_NCHITTEST:
            return HTCLIENT;

        case WM_LBUTTONDOWN: {
            // Create the format panel near the cursor, then tear down the overlay.
            POINT pt; GetCursorPos(&pt);
            pApp->m_panel = std::make_unique<ColorPanel>();
            if (pApp->m_panel->Create(pApp->m_hInstance, pApp->m_currentColor, pt.x, pt.y)) {
                pApp->m_panelShown = true;
            }
            DestroyWindow(hwnd);
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) DestroyWindow(hwnd);
            return 0;

        case WM_SIZE:
            // Rebuild render target and screen bitmap after resize
            if (pApp) {
                pApp->m_renderer.HandleResize();
            }
            return 0;

        case WM_DPICHANGED: {
            // Refresh D2D resources for the new DPI. Do NOT resize the
            // window using the suggested rect from lParam — the window
            // always fills an entire monitor, and the system's scaled
            // suggestion would produce an incorrect size when switching
            // between monitors with different DPI scales.
            if (pApp) {
                pApp->m_renderer.HandleResize();
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            pApp->Render();
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_ID);
            // Only exit if no panel was spawned; otherwise the panel drives the loop.
            if (!pApp->m_panelShown) PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProc(hwnd, message, wParam, lParam);
}
