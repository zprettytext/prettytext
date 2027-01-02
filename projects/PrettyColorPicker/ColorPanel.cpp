#include "ColorPanel.h"
#include "ColorUtils.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <cmath>

#pragma comment(lib, "dwmapi.lib")

static constexpr wchar_t PANEL_CLASS[] = L"ColorPickerPanel";

ColorPanel::ColorPanel()  = default;
ColorPanel::~ColorPanel() { DestroyD2D(); }

// ── Row data ──────────────────────────────────────────────────────────────────

void ColorPanel::InitRows() {
    m_rows = {
        { L"HEX",   ColorUtils::FmtHex(m_color)  },
        { L"RGB",   ColorUtils::FmtRGB(m_color)   },
        { L"RGBA",  ColorUtils::FmtRGBA(m_color)  },
        { L"HSL",   ColorUtils::FmtHSL(m_color)   },
        { L"HSV",   ColorUtils::FmtHSV(m_color)   },
        { L"INT",   ColorUtils::FmtINT(m_color)   },
        { L"0xHEX", ColorUtils::Fmt0xHex(m_color) },
    };
}

// ── Create ────────────────────────────────────────────────────────────────────

bool ColorPanel::Create(HINSTANCE hInstance, COLORREF color, int pickX, int pickY) {
    m_hInst = hInstance;
    m_color = color;
    InitRows();

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.cbWndExtra    = sizeof(LONG_PTR);
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = PANEL_CLASS;
    RegisterClassExW(&wc);   // ok if already registered

    // Scale logical DIP dimensions to physical pixels
    UINT dpi = GetDpiForSystem();
    float scale = dpi / 96.0f;
    int winW = (int)ceilf(W * scale);
    int winH = (int)ceilf(H * scale);

    // Position near pick point, adjusted to stay on screen
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    int x = pickX + 16;
    int y = pickY + 16;
    if (x + winW > vx + vw) x = pickX - winW - 16;
    if (y + winH > vy + vh) y = vy + vh - winH - 8;
    if (x < vx) x = vx + 8;
    if (y < vy) y = vy + 8;

    m_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        PANEL_CLASS, L"Color Formats",
        WS_POPUP,
        x, y, winW, winH,
        nullptr, nullptr, hInstance, this);

    if (!m_hwnd) return false;

    // Rounded corners (Windows 11)
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(m_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                          &corner, sizeof(corner));

    if (!CreateD2D()) return false;

    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    SetForegroundWindow(m_hwnd);
    return true;
}

// ── D2D ──────────────────────────────────────────────────────────────────────

bool ColorPanel::CreateD2D() {
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pFac);
    if (FAILED(hr)) return false;

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                             __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(&m_pDW));
    if (FAILED(hr)) return false;

    auto mkFmt = [&](const wchar_t* face, float size,
                     DWRITE_FONT_WEIGHT w, IDWriteTextFormat** pp) {
        return m_pDW->CreateTextFormat(face, nullptr, w,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size, L"en-us", pp);
    };

    if (FAILED(mkFmt(L"Segoe UI", 11.0f, DWRITE_FONT_WEIGHT_NORMAL, &m_pFmtLabel)))  return false;
    if (FAILED(mkFmt(L"Consolas", 13.0f, DWRITE_FONT_WEIGHT_NORMAL, &m_pFmtValue)))  return false;
    if (FAILED(mkFmt(L"Segoe UI", 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_pFmtHeader))) return false;
    if (FAILED(mkFmt(L"Segoe UI", 11.0f, DWRITE_FONT_WEIGHT_NORMAL, &m_pFmtBtn)))    return false;

    m_pFmtLabel->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    m_pFmtValue->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    m_pFmtBtn->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_pFmtBtn->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    ResizeRT();
    return true;
}

void ColorPanel::ResizeRT() {
    if (!m_pFac) return;
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

    if (m_pRT) {
        m_pRT->Resize(sz);
        return;
    }

    FLOAT dpiX = (FLOAT)GetDpiForSystem(), dpiY = dpiX;
    m_pFac->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            dpiX, dpiY),
        D2D1::HwndRenderTargetProperties(m_hwnd, sz),
        &m_pRT);

    if (m_pRT)
        m_pRT->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &m_pBrush);
}

void ColorPanel::DestroyD2D() {
    auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    rel(m_pBrush); rel(m_pRT);
    rel(m_pFmtBtn); rel(m_pFmtHeader);
    rel(m_pFmtValue); rel(m_pFmtLabel);
    rel(m_pDW); rel(m_pFac);
}

// ── Hit testing ───────────────────────────────────────────────────────────────

int ColorPanel::HitRow(float dx, float dy) const {
    if (dx < 0 || dx > W) return -1;
    float ry = dy - HEADER_H;
    if (ry < 0 || ry >= NROWS * ROW_H) return -1;
    return (int)(ry / ROW_H);
}

bool ColorPanel::HitClose(float dx, float dy) const {
    float cx = W - MX - CLOSE_R;
    float cy = HEADER_H / 2.0f;
    float ddx = dx - cx, ddy = dy - cy;
    return (ddx * ddx + ddy * ddy) <= (CLOSE_R * CLOSE_R);
}

// ── Clipboard helper ──────────────────────────────────────────────────────────

void ColorPanel::CopyRow(int idx) {
    if (idx < 0 || idx >= (int)m_rows.size()) return;
    const std::wstring& text = m_rows[idx].value;
    if (!OpenClipboard(m_hwnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hm = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hm) {
        wchar_t* p = (wchar_t*)GlobalLock(hm);
        if (p) { wcscpy_s(p, text.size() + 1, text.c_str()); GlobalUnlock(hm); }
        SetClipboardData(CF_UNICODETEXT, hm);
    }
    CloseClipboard();
    DestroyWindow(m_hwnd);
}

// ── Render ────────────────────────────────────────────────────────────────────

void ColorPanel::Render() {
    if (!m_pRT || !m_pBrush) return;

    FLOAT dpiX, dpiY;
    m_pRT->GetDpi(&dpiX, &dpiY);
    float physPerDip = dpiX / 96.0f;

    // Convert physical mouse → DIPs
    float mx = m_mouseX / physPerDip;
    float my = m_mouseY / physPerDip;

    m_pRT->BeginDraw();

    D2D1_SIZE_F sz = m_pRT->GetSize();

    // ── Background ──────────────────────────────────────────────────────────
    m_pBrush->SetColor(D2D1::ColorF(0x1C1C1E));
    m_pRT->FillRectangle(D2D1::RectF(0, 0, sz.width, sz.height), m_pBrush);

    // ── Header ──────────────────────────────────────────────────────────────
    float swatchX = MX, swatchY = (HEADER_H - SWATCH) / 2.0f;
    D2D1_ROUNDED_RECT swatch = D2D1::RoundedRect(
        D2D1::RectF(swatchX, swatchY, swatchX + SWATCH, swatchY + SWATCH), 5, 5);
    m_pBrush->SetColor(ColorUtils::ColorRefToD2DColor(m_color));
    m_pRT->FillRoundedRectangle(swatch, m_pBrush);
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.25f));
    m_pRT->DrawRoundedRectangle(swatch, m_pBrush, 1.0f);

    // Hex value + hint below it
    float tx = swatchX + SWATCH + 12.0f;
    std::wstring hexStr = ColorUtils::FmtHex(m_color);
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
    m_pRT->DrawText(hexStr.c_str(), (UINT32)hexStr.size(), m_pFmtHeader,
                    D2D1::RectF(tx, swatchY, W - MX - 2*CLOSE_R - 8, swatchY + 22), m_pBrush);
    std::wstring hint = L"Select a format to copy";
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.38f));
    m_pRT->DrawText(hint.c_str(), (UINT32)hint.size(), m_pFmtLabel,
                    D2D1::RectF(tx, swatchY + 22, W - MX - 2*CLOSE_R - 8, HEADER_H), m_pBrush);

    // × close button
    float closeCX = W - MX - CLOSE_R;
    float closeCY = HEADER_H / 2.0f;
    bool closeHov = HitClose(mx, my);
    m_pBrush->SetColor(closeHov ? D2D1::ColorF(1, 1, 1, 0.18f) : D2D1::ColorF(1, 1, 1, 0.08f));
    m_pRT->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(closeCX, closeCY), CLOSE_R, CLOSE_R), m_pBrush);
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, closeHov ? 0.9f : 0.5f));
    float cr = 4.5f;
    m_pRT->DrawLine({closeCX - cr, closeCY - cr}, {closeCX + cr, closeCY + cr}, m_pBrush, 1.5f);
    m_pRT->DrawLine({closeCX + cr, closeCY - cr}, {closeCX - cr, closeCY + cr}, m_pBrush, 1.5f);

    // ── Divider ─────────────────────────────────────────────────────────────
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.08f));
    m_pRT->DrawLine({0, HEADER_H}, {sz.width, HEADER_H}, m_pBrush, 1.0f);

    // ── Rows ─────────────────────────────────────────────────────────────────
    int hovRow = HitRow(mx, my);
    for (int i = 0; i < NROWS; i++) {
        float ry  = HEADER_H + i * ROW_H;
        bool  hov = (i == hovRow);

        // Row hover highlight
        if (hov) {
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.06f));
            m_pRT->FillRectangle(D2D1::RectF(0, ry, sz.width, ry + ROW_H), m_pBrush);
        }

        // Subtle row separator (skip first)
        if (i > 0) {
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.04f));
            m_pRT->DrawLine({MX, ry}, {sz.width - MX, ry}, m_pBrush, 1.0f);
        }

        // Label — e.g., "HEX"
        m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.42f));
        m_pRT->DrawText(m_rows[i].label.c_str(), (UINT32)m_rows[i].label.size(),
                        m_pFmtLabel,
                        D2D1::RectF(MX, ry, MX + LABEL_W, ry + ROW_H), m_pBrush);

        // Value text — e.g., "#FF5733"
        m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, hov ? 0.97f : 0.82f));
        float vx0 = MX + LABEL_W + 4;
        float vx1 = W - MX - BTN_W - 10;
        m_pRT->DrawText(m_rows[i].value.c_str(), (UINT32)m_rows[i].value.size(),
                        m_pFmtValue,
                        D2D1::RectF(vx0, ry, vx1, ry + ROW_H), m_pBrush);

        // Copy button
        float bx = W - MX - BTN_W;
        float by = ry + (ROW_H - BTN_H) / 2.0f;
        D2D1_ROUNDED_RECT btn = D2D1::RoundedRect(
            D2D1::RectF(bx, by, bx + BTN_W, by + BTN_H), 4, 4);

        if (hov) {
            m_pBrush->SetColor(D2D1::ColorF(0.27f, 0.49f, 1.0f, 0.92f));
            m_pRT->FillRoundedRectangle(btn, m_pBrush);
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
        } else {
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            m_pRT->FillRoundedRectangle(btn, m_pBrush);
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.22f));
            m_pRT->DrawRoundedRectangle(btn, m_pBrush, 1.0f);
            m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.55f));
        }
        m_pRT->DrawText(L"Copy", 4, m_pFmtBtn,
                        D2D1::RectF(bx, by, bx + BTN_W, by + BTN_H), m_pBrush);
    }

    // ── Outer border ─────────────────────────────────────────────────────────
    m_pBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
    m_pRT->DrawRectangle(D2D1::RectF(0.5f, 0.5f, sz.width - 0.5f, sz.height - 0.5f),
                         m_pBrush, 1.0f);

    if (m_pRT->EndDraw() == D2DERR_RECREATE_TARGET) {
        if (m_pBrush) { m_pBrush->Release(); m_pBrush = nullptr; }
        if (m_pRT)    { m_pRT->Release();    m_pRT    = nullptr; }
        ResizeRT();
    }
}

// ── WndProc ───────────────────────────────────────────────────────────────────

LRESULT CALLBACK ColorPanel::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ColorPanel* p = nullptr;

    if (msg == WM_CREATE) {
        p = (ColorPanel*)((CREATESTRUCT*)lParam)->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)p);
    } else {
        p = (ColorPanel*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    }

    if (!p) return DefWindowProc(hwnd, msg, wParam, lParam);

    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        p->Render();
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        // Track in physical pixels; Render() converts to DIPs
        p->m_mouseX = (float)GET_X_LPARAM(lParam);
        p->m_mouseY = (float)GET_Y_LPARAM(lParam);
        if (!p->m_tracking) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            p->m_tracking = true;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSELEAVE:
        p->m_mouseX = p->m_mouseY = -1.0f;
        p->m_tracking = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_LBUTTONDOWN: {
        FLOAT dpiX, dpiY;
        if (!p->m_pRT) break;
        p->m_pRT->GetDpi(&dpiX, &dpiY);
        float scale = dpiX / 96.0f;
        float dx = GET_X_LPARAM(lParam) / scale;
        float dy = GET_Y_LPARAM(lParam) / scale;

        if (p->HitClose(dx, dy)) {
            DestroyWindow(hwnd);
            return 0;
        }
        int row = p->HitRow(dx, dy);
        if (row >= 0) {
            p->CopyRow(row);
            return 0;
        }
        break;
    }

    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hwnd, &pt);
        if (!p->m_pRT) break;
        FLOAT dpiX, dpiY;
        p->m_pRT->GetDpi(&dpiX, &dpiY);
        float dx = pt.x * 96.0f / dpiX;
        float dy = pt.y * 96.0f / dpiY;
        if (dy < HEADER_H) {
            // Close button must return HTCLIENT so WM_LBUTTONDOWN is delivered.
            // Everything else in the header is HTCAPTION for dragging.
            if (p->HitClose(dx, dy)) return HTCLIENT;
            return HTCAPTION;
        }
        return HTCLIENT;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;

    case WM_SIZE:
        p->ResizeRT();
        return 0;

    case WM_DESTROY:
        p->DestroyD2D();
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}
