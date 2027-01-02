// ============================================================
//  screenshot.exe  —  screen capture + annotation tool
//
//  Workflow:
//    1. Capture the monitor under the cursor via BitBlt
//       (before the overlay window appears)
//    2. Show full-screen topmost overlay on that monitor
//    3. SELECTING state: drag to pick a region
//    4. ANNOTATING state: toolbar + rect/arrow/text/brush tools
//       Ctrl+Z = undo  |  Enter / toolbar ✓ = copy to clipboard
//    5. ESC = cancel / back one level  |  RMB = back one level
//
//  Stack: C++17 · Win32 · Direct2D · DirectWrite · WIC
//  Zero external dependencies; links to Windows system DLLs only.
// ============================================================

#define UNICODE
#define _UNICODE
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>           // GET_X/Y_LPARAM
#include <shellscalingapi.h>    // SetProcessDpiAwarenessContext, GetDpiForMonitor
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wincodec.h>           // WIC: HBITMAP -> ID2D1Bitmap
#include <cstdio>               // swprintf_s
#include <fstream>              // reading the client's setting file
#include <iterator>             // istreambuf_iterator
#include <vector>
#include <string>
#include <nlohmann/json.hpp>
#include <cmath>
#include <algorithm>

#include <imm.h>             // ImmSetCompositionWindow
#include <shlobj.h>          // SHGetKnownFolderPath, FOLDERID_Pictures
#include <curl/curl.h>        // libcurl for OCR API calls
#include <wincrypt.h>        // CryptBinaryToStringA for base64 encoding
#include "PrettyUtils/PrettyUtils.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"
#include "PrettyUtils/base/io/PrettyUtilsDb.h"
#include "nlohmann/json.hpp"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "libcurl.lib")
#pragma comment(lib, "crypt32.lib") 

// ─────────────────────────────────────────────
// UI language
//
// Same rule as the main client: the Display Language setting ('en' / 'zh') wins, anything
// else (including "system") follows the Windows UI language. This tool is a separate process
// launched by the client, so it reads the setting file directly instead of asking the host.
// ─────────────────────────────────────────────
static bool g_chineseUi = false;

static void ReadLanguageSetting() {
    const std::filesystem::path path(GetAppDataFolderPath() + L"\\setting\\setting_new.json");
    // std::filesystem::path also takes the wide string on MSVC's STL, and opening through it
    // does not rely on the MSVC-only `ifstream(const wchar_t*)` overload.
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // The client writes this file with a UTF-8 BOM; drop it before parsing.
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text.erase(0, 3);
    }
    try {
        const nlohmann::json data = nlohmann::json::parse(text);
        const auto it = data.find("language");
        if (it == data.end() || !it->is_string()) return;
        const std::string value = it->get<std::string>();
        if (value == "zh")      g_chineseUi = true;
        else if (value == "en") g_chineseUi = false;
    } catch (...) {
        // A broken or half-written setting file just leaves the OS language in charge.
    }
}

// OS UI language first, then the client's explicit choice on top of it.
static void InitUiLanguage() {
    g_chineseUi = (PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
    ReadLanguageSetting();
}

/** Chinese when the UI is Chinese, English otherwise. */
static const wchar_t* Tr(const wchar_t* zh, const wchar_t* en) {
    return g_chineseUi ? zh : en;
}

// ─────────────────────────────────────────────
// Base UI constants (logical pixels at 96 DPI)
// All calls to dp() scale these to physical px.
// ─────────────────────────────────────────────
static constexpr wchar_t  kWndClass[]  = L"ScreenshotOverlay";
static constexpr float    kTbH        = 40.f;   // toolbar height
static constexpr float    kBtnW       = 36.f;   // button width
static constexpr float    kBtnH       = 28.f;   // button height
static constexpr float    kBtnGap     = 3.f;    // gap between buttons
static constexpr float    kGrpGap     = 10.f;   // gap between groups
static constexpr float    kTbPad      = 7.f;    // toolbar horizontal padding
static constexpr float    kTbOff      = 8.f;    // toolbar distance from selection
static constexpr float    kMinSel     = 5.f;    // minimum selection size (px)
// Popup panel constants
static constexpr float    kPopPad     = 10.f;   // popup padding
static constexpr float    kPopRowGap  = 8.f;    // gap between color and width rows
static constexpr float    kSwatchSz   = 32.f;   // color swatch cell size
static constexpr float    kSwatchGap  = 8.f;    // gap between swatches
static constexpr UINT_PTR kBlinkTimer = 1;

// ─────────────────────────────────────────────
// Enums / structs
// ─────────────────────────────────────────────
enum class Tool  : int { Rect=0, Arrow=1, Line=2, Text=3, Brush=4, Ellipse=5 };
enum class State : int { Selecting, Annotating };

// 5 preset colors
static const D2D1_COLOR_F kPalette[5] = {
    {0.94f, 0.19f, 0.19f, 1.f},   // red
    {0.20f, 0.54f, 1.00f, 1.f},   // blue
    {0.16f, 0.84f, 0.34f, 1.f},   // green
    {1.00f, 0.84f, 0.10f, 1.f},   // yellow
    {1.00f, 1.00f, 1.00f, 1.f},   // white
};

// 4 stroke-width presets
static const float kWidths[4] = {1.5f, 2.5f, 4.0f, 7.0f};

struct Annot {
    Tool                       type  = Tool::Rect;
    float                      x1=0, y1=0, x2=0, y2=0;
    std::vector<D2D1_POINT_2F> pts;     // brush path
    D2D1_COLOR_F               color   = {1,0,0,1};
    float                      sw      = 2.f;
    std::wstring               text;
    bool                       filled  = false;
};

// Toolbar button IDs
constexpr int BTN_TOOL0   = 0;   // 0-5 : tools
constexpr int BTN_STROKE  = 6;   // stroke settings popup toggle
constexpr int BTN_UNDO    = 7;
constexpr int BTN_REDO    = 8;
constexpr int BTN_COPY    = 9;
constexpr int BTN_SAVE    = 10;
constexpr int BTN_OCR     = 11;  // OCR text recognition
constexpr int BTN_EXIT    = 12;
constexpr int BTN_COUNT   = 13;

// Popup item IDs
constexpr int POP_COLOR0  = 0;   // 0-4 : color swatches
constexpr int POP_WIDTH0  = 5;   // 5-8 : stroke widths
constexpr int POP_COUNT   = 9;

struct TbLayout {
    float        x, y, w;
    D2D1_RECT_F  btn[BTN_COUNT];
};

struct PopupLayout {
    float        x, y, w, h;
    D2D1_RECT_F  item[POP_COUNT];
};

// ─────────────────────────────────────────────
// Global state
// ─────────────────────────────────────────────
static HINSTANCE   g_hInst  = nullptr;
static HWND        g_hwnd   = nullptr;

// DPI
static float       g_dpi    = 96.f;    // effective DPI of target monitor
inline float dp(float v)    { return v * g_dpi / 96.f; }

// Captured desktop image (GDI)
static HBITMAP     g_hBmp   = nullptr;
static int         g_bmpW   = 0, g_bmpH = 0;

// D2D / DWrite / WIC
static ID2D1Factory*           g_d2dFac = nullptr;
static IDWriteFactory*         g_dwFac  = nullptr;
static IWICImagingFactory*     g_wicFac = nullptr;
static ID2D1HwndRenderTarget*  g_rt     = nullptr;
static ID2D1Bitmap*            g_bgBm   = nullptr;   // screenshot as D2D bitmap

// Brushes (device resources, recreated with g_rt)
static ID2D1SolidColorBrush*   g_brOver  = nullptr;  // dark overlay
static ID2D1SolidColorBrush*   g_brWhite = nullptr;
static ID2D1SolidColorBrush*   g_brDraw  = nullptr;  // reused for annotations & UI
static ID2D1SolidColorBrush*   g_brTb    = nullptr;  // toolbar background

// Text format (device-independent but released with g_rt for simplicity)
static IDWriteTextFormat*      g_fmtTb  = nullptr;  // toolbar labels

// App state machine
static State       g_state     = State::Selecting;

// Selection (in bitmap/window pixel coords)
static float       g_sx0=0, g_sy0=0;   // drag anchor
static float       g_sx1=0, g_sy1=0;   // drag current
static bool        g_dragging  = false;
static bool        g_hasSel    = false;

// Annotations
static std::vector<Annot>  g_annots;
static std::vector<Annot>  g_redo;     // redo stack (cleared on new action)
static Annot               g_cur;
static bool                g_drawing   = false;

// Text-input mode
static bool                g_textEdit  = false;
static std::wstring        g_textBuf;
static bool                g_caretVis  = true;

// Active tool settings
static Tool  g_tool      = Tool::Rect;
static int   g_colorIdx  = 0;
static int   g_widthIdx  = 1;

// Popup panel state
static bool    g_popupOpen      = false;

// Save status toast (shown briefly after BTN_SAVE)
static std::wstring        g_saveMsg;
static std::wstring        g_savePath;   // path of last successful save
static constexpr UINT_PTR  kSaveTimer = 2;

// Custom cursor for Brush tool
static HCURSOR g_hCursorPencil  = nullptr;

// Resize handle constants
static constexpr float kHandleSize = 6.f;
static constexpr float kHandleHitTest = 10.f;

// Handle hit test result
enum class HandleType { None, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };

// Resize state
static HandleType g_resizeHandle = HandleType::None;
static bool       g_resizing     = false;
static float      g_resizeStartX = 0;
static float      g_resizeStartY = 0;
static float      g_resizeStartSX0 = 0;
static float      g_resizeStartSY0 = 0;
static float      g_resizeStartSX1 = 0;
static float      g_resizeStartSY1 = 0;

// ─────────────────────────────────────────────
// Small helpers
// ─────────────────────────────────────────────
template<class T> void SR(T*& p) { if (p) { p->Release(); p = nullptr; } }

inline float fmin2(float a, float b) { return a < b ? a : b; }
inline float fmax2(float a, float b) { return a > b ? a : b; }
inline float fabs2(float a)          { return a < 0 ? -a : a; }

inline D2D1_RECT_F SelRectF() {
    return D2D1::RectF(fmin2(g_sx0,g_sx1), fmin2(g_sy0,g_sy1),
                       fmax2(g_sx0,g_sx1), fmax2(g_sy0,g_sy1));
}

static HandleType HitTestHandle(float mx, float my, const D2D1_RECT_F& sel) {
    float halfHandle = dp(kHandleHitTest);
    float left = sel.left, right = sel.right, top = sel.top, bottom = sel.bottom;
    bool onLeft   = mx >= left - halfHandle && mx <= left + halfHandle;
    bool onRight  = mx >= right - halfHandle && mx <= right + halfHandle;
    bool onTop    = my >= top - halfHandle && my <= top + halfHandle;
    bool onBottom = my >= bottom - halfHandle && my <= bottom + halfHandle;
    if (onTop && onLeft)   return HandleType::TopLeft;
    if (onTop && onRight)  return HandleType::TopRight;
    if (onBottom && onLeft)   return HandleType::BottomLeft;
    if (onBottom && onRight)  return HandleType::BottomRight;
    if (onLeft)   return HandleType::Left;
    if (onRight)  return HandleType::Right;
    if (onTop)    return HandleType::Top;
    if (onBottom) return HandleType::Bottom;
    return HandleType::None;
}

// ─────────────────────────────────────────────
// Screen Capture
// ─────────────────────────────────────────────
static bool CaptureMonitor() {
    // Must be called BEFORE the overlay window is created so the
    // window itself doesn't appear in the screenshot.
    POINT cur; GetCursorPos(&cur);
    HMONITOR hMon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);

    MONITORINFO mi = {}; mi.cbSize = sizeof(mi);
    GetMonitorInfo(hMon, &mi);
    RECT& mr = mi.rcMonitor;
    int w = mr.right - mr.left, h = mr.bottom - mr.top;

    HDC hdcScr = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScr);
    HBITMAP hBm  = CreateCompatibleBitmap(hdcScr, w, h);
    HGDIOBJ hOld = SelectObject(hdcMem, hBm);
    // CAPTUREBLT ensures layered/transparent windows are included
    BitBlt(hdcMem, 0, 0, w, h, hdcScr, mr.left, mr.top, SRCCOPY | CAPTUREBLT);
    SelectObject(hdcMem, hOld);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScr);

    if (g_hBmp) DeleteObject(g_hBmp);
    g_hBmp = hBm; g_bmpW = w; g_bmpH = h;

    // Also read DPI for this monitor
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(hMon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    g_dpi = (float)dpiX;

    return hBm != nullptr;
}

// ─────────────────────────────────────────────
// D2D Resource Management
// ─────────────────────────────────────────────
static HRESULT CreateBgBitmap() {
    SR(g_bgBm);
    IWICBitmap* wicBm = nullptr;
    HRESULT hr = g_wicFac->CreateBitmapFromHBITMAP(
        g_hBmp, nullptr, WICBitmapIgnoreAlpha, &wicBm);
    if (SUCCEEDED(hr)) {
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        hr = g_rt->CreateBitmapFromWicBitmap(wicBm, &bp, &g_bgBm);
        wicBm->Release();
    }
    return hr;
}

static HRESULT EnsureDeviceResources() {
    if (g_rt) return S_OK;

    // Force 96 DPI on the render target so that D2D coordinates == physical pixels.
    // By default D2D uses the system/monitor DPI (e.g. 144 at 150% scale), which
    // means 1 DIP != 1 px.  All our inputs (BitBlt dimensions, WM_MOUSE* coords)
    // are in physical pixels, so we must align D2D's coordinate system to match.
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(),
        96.f, 96.f);   // <-- 1 DIP = 1 physical pixel
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwp =
        D2D1::HwndRenderTargetProperties(g_hwnd, D2D1::SizeU(g_bmpW, g_bmpH));

    HRESULT hr = g_d2dFac->CreateHwndRenderTarget(rtp, hwp, &g_rt);
    if (FAILED(hr)) return hr;

    g_rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    g_rt->CreateSolidColorBrush({0.f, 0.f, 0.f, 0.65f},              &g_brOver);
    g_rt->CreateSolidColorBrush({1.f, 1.f, 1.f, 1.f},                &g_brWhite);
    g_rt->CreateSolidColorBrush({1.f, 0.f, 0.f, 1.f},                &g_brDraw);
    g_rt->CreateSolidColorBrush({0.11f, 0.11f, 0.11f, 0.93f},        &g_brTb);

    g_dwFac->CreateTextFormat(L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, dp(13.f), L"", &g_fmtTb);
    if (g_fmtTb) {
        g_fmtTb->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g_fmtTb->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    return CreateBgBitmap();
}

static void DiscardDeviceResources() {
    SR(g_bgBm);
    SR(g_brOver); SR(g_brWhite); SR(g_brDraw); SR(g_brTb);
    SR(g_fmtTb);
    SR(g_rt);
}

// ─────────────────────────────────────────────
// Annotation Rendering  (D2D – interactive view)
// ─────────────────────────────────────────────
static void DrawArrowD2D(float x1,float y1, float x2,float y2, float sw) {
    float len = sqrtf((x2-x1)*(x2-x1)+(y2-y1)*(y2-y1));
    if (len < 2.f) return;
    float dx=(x2-x1)/len, dy=(y2-y1)/len;
    float aL = fmax2(sw*3.f, dp(12.f));
    float aS = aL * 0.45f;

    // Shaft: stop at the arrowhead base so the filled triangle covers the end cap.
    if (len > aL)
        g_rt->DrawLine({x1,y1},{x2-dx*aL, y2-dy*aL}, g_brDraw, sw);

    // Arrowhead: filled triangle — apex always perfectly sharp at any stroke width.
    D2D1_POINT_2F tip = {x2, y2};
    D2D1_POINT_2F h1  = {x2-dx*aL+dy*aS, y2-dy*aL-dx*aS};
    D2D1_POINT_2F h2  = {x2-dx*aL-dy*aS, y2-dy*aL+dx*aS};
    ID2D1PathGeometry* pg = nullptr;
    if (SUCCEEDED(g_d2dFac->CreatePathGeometry(&pg))) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(pg->Open(&sink))) {
            sink->BeginFigure(tip, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(h1);
            sink->AddLine(h2);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close(); sink->Release();
        }
        g_rt->FillGeometry(pg, g_brDraw);
        pg->Release();
    }
}

static void DrawAnnotD2D(const Annot& a) {
    g_brDraw->SetColor(a.color);

    switch (a.type) {
    case Tool::Rect: {
        D2D1_RECT_F rect = D2D1::RectF(fmin2(a.x1,a.x2), fmin2(a.y1,a.y2),
                                       fmax2(a.x1,a.x2), fmax2(a.y1,a.y2));
        if (a.filled)
            g_rt->FillRectangle(rect, g_brDraw);
        else
            g_rt->DrawRectangle(rect, g_brDraw, a.sw);
        break;
    }

    case Tool::Arrow:
        DrawArrowD2D(a.x1,a.y1, a.x2,a.y2, a.sw);
        break;

    case Tool::Line:
        g_rt->DrawLine({a.x1,a.y1},{a.x2,a.y2}, g_brDraw, a.sw);
        break;

    case Tool::Text:
        if (!a.text.empty()) {
            float fontSize = fmax2(dp(12.f), a.sw*5.f + dp(8.f));
            IDWriteTextFormat* fmt = nullptr;
            if (SUCCEEDED(g_dwFac->CreateTextFormat(L"Segoe UI", nullptr,
                    DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, fontSize, L"", &fmt))) {
                D2D1_RECT_F r={a.x1, a.y1, a.x1+600.f, a.y1+400.f};
                g_rt->DrawText(a.text.c_str(),(UINT32)a.text.size(),fmt,r,g_brDraw);
                fmt->Release();
            }
        }
        break;

    case Tool::Ellipse: {
        float cx = (a.x1 + a.x2) * 0.5f, cy = (a.y1 + a.y2) * 0.5f;
        float rx = fabsf(a.x2 - a.x1) * 0.5f, ry = fabsf(a.y2 - a.y1) * 0.5f;
        g_rt->DrawEllipse(D2D1::Ellipse({cx, cy}, rx, ry), g_brDraw, a.sw);
        break;
    }

    case Tool::Brush:
        if (a.pts.size() >= 2) {
            ID2D1PathGeometry* pg = nullptr;
            if (SUCCEEDED(g_d2dFac->CreatePathGeometry(&pg))) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(pg->Open(&sink))) {
                    sink->BeginFigure(a.pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
                    for (size_t i=1;i<a.pts.size();i++) sink->AddLine(a.pts[i]);
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close(); sink->Release();
                }
                D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
                    D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
                ID2D1StrokeStyle* ss = nullptr;
                g_d2dFac->CreateStrokeStyle(ssp, nullptr, 0, &ss);
                g_rt->DrawGeometry(pg, g_brDraw, a.sw, ss);
                SR(ss); pg->Release();
            }
        }
        break;
    }
}

// Measure the pixel width of g_textBuf using the same font as the text annotation.
// Returns 0.0 for an empty buffer.
static float MeasureTextBufWidth() {
    if (g_textBuf.empty() || !g_dwFac) return 0.f;
    float fontSize = fmax2(dp(12.f), kWidths[g_widthIdx]*5.f + dp(8.f));
    float w = 0.f;
    IDWriteTextFormat* fmt = nullptr;
    if (SUCCEEDED(g_dwFac->CreateTextFormat(L"Segoe UI", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, fontSize, L"", &fmt))) {
        IDWriteTextLayout* layout = nullptr;
        if (SUCCEEDED(g_dwFac->CreateTextLayout(
                g_textBuf.c_str(), (UINT32)g_textBuf.size(),
                fmt, 600.f, 400.f, &layout))) {
            DWRITE_TEXT_METRICS m = {};
            if (SUCCEEDED(layout->GetMetrics(&m)))
                w = m.widthIncludingTrailingWhitespace;
            layout->Release();
        }
        fmt->Release();
    }
    return w;
}

// Read a pending IME composition / result string (bytes, excluding null).
static std::wstring ReadImeString(HIMC himc, DWORD index) {
    LONG nbytes = ImmGetCompositionString(himc, index, nullptr, 0);
    if (nbytes <= 0) return {};
    std::wstring s(nbytes / sizeof(wchar_t), L'\0');
    ImmGetCompositionString(himc, index, s.data(), nbytes);
    return s;
}

// Commit in-progress text (including unconfirmed IME composition) into g_annots.
static void CommitPendingTextEdit(HWND hwnd) {
    if (!g_textEdit) return;

    if (hwnd) {
        HIMC himc = ImmGetContext(hwnd);
        if (himc) {
            std::wstring comp   = ReadImeString(himc, GCS_COMPSTR);
            std::wstring result = ReadImeString(himc, GCS_RESULTSTR);
            if (!comp.empty())   g_textBuf += comp;
            if (!result.empty()) g_textBuf += result;
            ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(hwnd, himc);
        }
    }

    if (!g_textBuf.empty()) {
        Annot ta = g_cur;
        ta.text  = g_textBuf;
        g_annots.push_back(ta);
        g_redo.clear();
    }
    g_textBuf.clear();
    g_textEdit = false;
}

static float TextAnnotFontSize(const Annot& a) {
    return fmax2(dp(12.f), a.sw * 5.f + dp(8.f));
}

// GDI text rendering for export (matches DrawAnnotD2D sizing/position).
static void DrawTextAnnotGdi(HDC hdc, const Annot& a, int x0, int y0) {
    if (a.text.empty()) return;

    float fontSize = TextAnnotFontSize(a);
    int fh = -(int)(fontSize + 0.5f);

    HFONT hF = CreateFontW(
        fh, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HFONT hOldF = (HFONT)SelectObject(hdc, hF);

    COLORREF cr = RGB((int)(a.color.r * 255.f),
                      (int)(a.color.g * 255.f),
                      (int)(a.color.b * 255.f));
    SetTextColor(hdc, cr);

    int ax1 = (int)(a.x1 - x0);
    int ay1 = (int)(a.y1 - y0);
    RECT tr = { ax1, ay1, ax1 + 1600, ay1 + 400 };
    DrawTextW(hdc, a.text.c_str(), -1, &tr, DT_LEFT | DT_TOP | DT_NOPREFIX);

    SelectObject(hdc, hOldF);
    DeleteObject(hF);
}

// Draw a thin vertical caret line at the end of the current text buffer.
// Must be called inside a D2D BeginDraw / EndDraw pair.
static void DrawTextCaret() {
    float fontSize = fmax2(dp(12.f), kWidths[g_widthIdx]*5.f + dp(8.f));
    float cx = g_cur.x1 + MeasureTextBufWidth();
    g_brDraw->SetColor(kPalette[g_colorIdx]);
    g_rt->DrawLine({cx + 2.f, g_cur.y1 + fontSize/4.f},
                   {cx + 2.f, g_cur.y1 + fontSize + fontSize / 4.f },
                   g_brDraw, dp(1.5f));
}

static void DrawAllAnnots() {
    for (const auto& a : g_annots) DrawAnnotD2D(a);
    if (g_drawing) DrawAnnotD2D(g_cur);
    if (g_textEdit) {
        // Draw text content (no baked-in caret character — avoids layout shift on blink)
        Annot tmp;
        tmp.type  = Tool::Text;
        tmp.x1    = g_cur.x1; tmp.y1 = g_cur.y1;
        tmp.color = kPalette[g_colorIdx];
        tmp.sw    = kWidths[g_widthIdx];
        tmp.text  = g_textBuf;
        DrawAnnotD2D(tmp);
        // Draw caret as a separate vertical line at the measured end position
        if (g_caretVis) DrawTextCaret();
    }
}

// ─────────────────────────────────────────────
// Toolbar Layout & Rendering
// ─────────────────────────────────────────────
static TbLayout CalcToolbar() {
    // Groups: [6 tools] | [1 stroke] | [undo redo copy save ocr exit]
    float btnStep = dp(kBtnW) + dp(kBtnGap);
    float w = (6 + 1 + 6) * btnStep + 2*dp(kGrpGap) + 2*dp(kTbPad);

    D2D1_RECT_F sel = SelRectF();
    float cx  = (sel.left + sel.right) * 0.5f;
    float tbX = fmax2(4.f, fmin2(cx - w*0.5f, (float)g_bmpW - w - 4.f));

    // Below selection if room, otherwise above
    float tbY = sel.bottom + dp(kTbOff);
    if (tbY + dp(kTbH) > g_bmpH - 4.f)
        tbY = sel.top - dp(kTbH) - dp(kTbOff);
    if (tbY < 4.f)
        tbY = sel.bottom + dp(kTbOff);

    TbLayout tb; tb.x=tbX; tb.y=tbY; tb.w=w;

    float x  = tbX + dp(kTbPad);
    float by = tbY + (dp(kTbH) - dp(kBtnH)) * 0.5f;

    auto next = [&](int id) {
        tb.btn[id] = D2D1::RectF(x, by, x+dp(kBtnW), by+dp(kBtnH));
        x += dp(kBtnW) + dp(kBtnGap);
    };

    for (int i=0;i<6;i++) next(BTN_TOOL0+i);  x += dp(kGrpGap);
    next(BTN_STROKE);                           x += dp(kGrpGap);
    next(BTN_UNDO); next(BTN_REDO); next(BTN_COPY); next(BTN_SAVE); next(BTN_OCR); next(BTN_EXIT);

    return tb;
}

static int HitTest(const TbLayout& tb, float x, float y) {
    if (x<tb.x || x>tb.x+tb.w || y<tb.y || y>tb.y+dp(kTbH)) return -1;
    for (int i=0;i<BTN_COUNT;i++) {
        const auto& r=tb.btn[i];
        if (x>=r.left && x<=r.right && y>=r.top && y<=r.bottom) return i;
    }
    return -2;   // inside toolbar bg, no button
}

// ─────────────────────────────────────────────
// Popup Panel Layout & Rendering
// ─────────────────────────────────────────────
static PopupLayout CalcPopup(const TbLayout& tb) {
    float swatchStep = dp(kSwatchSz) + dp(kSwatchGap);
    float colorRowW  = 5*swatchStep - dp(kSwatchGap);
    float widthRowW  = 4*(dp(kBtnW)+dp(kBtnGap)) - dp(kBtnGap);
    float innerW     = fmax2(colorRowW, widthRowW);
    float panelW     = innerW + 2*dp(kPopPad);
    float panelH     = dp(kSwatchSz) + dp(kPopRowGap) + dp(kBtnH) + 2*dp(kPopPad);

    // Horizontally centered over BTN_STROKE
    const D2D1_RECT_F& sb = tb.btn[BTN_STROKE];
    float sbCx = (sb.left + sb.right) * 0.5f;
    float px = sbCx - panelW * 0.5f;
    px = fmax2(4.f, fmin2(px, (float)g_bmpW - panelW - 4.f));

    // Above toolbar by default, below if no room
    float py = tb.y - dp(6.f) - panelH;
    if (py < 4.f) py = tb.y + dp(kTbH) + dp(6.f);

    PopupLayout pop;
    pop.x=px; pop.y=py; pop.w=panelW; pop.h=panelH;

    float iy = py + dp(kPopPad);

    // Color swatch row (centered)
    float cx0 = px + (panelW - colorRowW) * 0.5f;
    for (int i=0; i<5; i++) {
        float bx = cx0 + i*swatchStep;
        pop.item[POP_COLOR0+i] = D2D1::RectF(bx, iy, bx+dp(kSwatchSz), iy+dp(kSwatchSz));
    }
    iy += dp(kSwatchSz) + dp(kPopRowGap);

    // Width button row (centered)
    float wx0 = px + (panelW - widthRowW) * 0.5f;
    for (int i=0; i<4; i++) {
        float bx = wx0 + i*(dp(kBtnW)+dp(kBtnGap));
        pop.item[POP_WIDTH0+i] = D2D1::RectF(bx, iy, bx+dp(kBtnW), iy+dp(kBtnH));
    }

    return pop;
}

static int HitTestPopup(const PopupLayout& pop, float x, float y) {
    if (x<pop.x || x>pop.x+pop.w || y<pop.y || y>pop.y+pop.h) return -1;
    for (int i=0; i<POP_COUNT; i++) {
        const auto& r = pop.item[i];
        if (x>=r.left && x<=r.right && y>=r.top && y<=r.bottom) return i;
    }
    return -2;   // inside panel bg, no item
}

static void DrawPopup(const PopupLayout& pop) {
    // Background pill
    g_rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(pop.x,pop.y,pop.x+pop.w,pop.y+pop.h),
                          dp(8.f), dp(8.f)),
        g_brTb);

    // Thin separator between color and width rows
    float sepY = pop.item[POP_COLOR0].bottom + dp(kPopRowGap)*0.5f;
    g_brWhite->SetOpacity(0.12f);
    g_rt->DrawLine({pop.x+dp(kPopPad), sepY}, {pop.x+pop.w-dp(kPopPad), sepY}, g_brWhite, 1.f);
    g_brWhite->SetOpacity(1.f);

    ID2D1SolidColorBrush* brHi = nullptr;
    g_rt->CreateSolidColorBrush({1.f,1.f,1.f,0.20f}, &brHi);

    // ── Color swatches
    for (int i=0; i<5; i++) {
        const D2D1_RECT_F& r = pop.item[POP_COLOR0+i];
        float cx = (r.left+r.right)*0.5f, cy = (r.top+r.bottom)*0.5f;
        float rad = dp(kSwatchSz)*0.5f * 0.82f;
        g_brDraw->SetColor(kPalette[i]);
        g_rt->FillEllipse({{cx,cy},rad,rad}, g_brDraw);
        if (g_colorIdx==i) {
            g_brWhite->SetOpacity(0.9f);
            g_rt->DrawEllipse({{cx,cy},rad+dp(2.f),rad+dp(2.f)}, g_brWhite, dp(2.f));
            g_brWhite->SetOpacity(1.f);
        }
    }

    // ── Width buttons (line preview)
    for (int i=0; i<4; i++) {
        const D2D1_RECT_F& r = pop.item[POP_WIDTH0+i];
        bool active = (g_widthIdx==i);
        if (active && brHi) {
            g_rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(r.left-1,r.top-1,r.right+1,r.bottom+1),
                                  dp(4.f), dp(4.f)),
                brHi);
        }
        float mcy = (r.top+r.bottom)*0.5f;
        g_brWhite->SetOpacity(active ? 1.f : 0.5f);
        g_rt->DrawLine({r.left+dp(6),mcy},{r.right-dp(6),mcy}, g_brWhite, kWidths[i]);
        g_brWhite->SetOpacity(1.f);
    }

    if (brHi) brHi->Release();
}

static void DrawToolbar(const TbLayout& tb) {
    // Background pill
    g_rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(tb.x,tb.y,tb.x+tb.w,tb.y+dp(kTbH)),
                          dp(7.f), dp(7.f)),
        g_brTb);

    // Ephemeral highlight brush for active buttons
    ID2D1SolidColorBrush* brHi = nullptr;
    g_rt->CreateSolidColorBrush({1.f,1.f,1.f,0.20f}, &brHi);

    auto Highlight = [&](const D2D1_RECT_F& r) {
        if (!brHi) return;
        g_rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(r.left-1,r.top-1,r.right+1,r.bottom+1),
                              dp(4.f), dp(4.f)),
            brHi);
    };

    auto Label = [&](const D2D1_RECT_F& r, const wchar_t* s, bool active) {
        if (active) Highlight(r);
        g_brWhite->SetOpacity(active ? 1.f : 0.58f);
        g_rt->DrawText(s,(UINT32)wcslen(s),g_fmtTb,r,g_brWhite);
        g_brWhite->SetOpacity(1.f);
    };

    // ── Tool buttons
    static const wchar_t* kToolLbl[] = {L"□", L"→", L"/", L"A", L"✏", L"○"};
    for (int i=0;i<6;i++)
        Label(tb.btn[BTN_TOOL0+i], kToolLbl[i], (int)g_tool==i);

    // ── Stroke preview button: colored line of current width
    {
        const D2D1_RECT_F& r = tb.btn[BTN_STROKE];
        if (g_popupOpen) Highlight(r);
        float cy = (r.top+r.bottom)*0.5f;
        D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
        ID2D1StrokeStyle* ss = nullptr;
        g_d2dFac->CreateStrokeStyle(ssp, nullptr, 0, &ss);
        g_brDraw->SetColor(kPalette[g_colorIdx]);
        g_rt->DrawLine({r.left+dp(7),cy},{r.right-dp(7),cy},
                       g_brDraw, kWidths[g_widthIdx], ss);
        SR(ss);
        // Faint ring to signal it's a button
        if (!g_popupOpen) {
            g_brWhite->SetOpacity(0.18f);
            g_rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(r.left,r.top,r.right,r.bottom),
                                  dp(4.f), dp(4.f)),
                g_brWhite, 1.f);
            g_brWhite->SetOpacity(1.f);
        }
    }

    // ── Action buttons
    g_brWhite->SetOpacity(g_annots.empty() ? 0.25f : 1.f);
    g_rt->DrawText(L"↩", 1, g_fmtTb, tb.btn[BTN_UNDO], g_brWhite);
    g_brWhite->SetOpacity(g_redo.empty()   ? 0.25f : 1.f);
    g_rt->DrawText(L"↪", 1, g_fmtTb, tb.btn[BTN_REDO], g_brWhite);
    g_brWhite->SetOpacity(1.f);
    Label(tb.btn[BTN_COPY], L"✓", false);

    // ── Save button: downward-arrow + tray line icon
    {
        const D2D1_RECT_F& r = tb.btn[BTN_SAVE];
        float cx  = (r.left + r.right) * 0.5f;
        float top = r.top  + dp(5.f);
        float mid = r.top  + dp(kBtnH) * 0.48f;
        float bot = r.bottom - dp(5.f);
        float hw  = dp(4.5f);
        g_brWhite->SetOpacity(1.f);
        g_rt->DrawLine({cx, top}, {cx, mid},              g_brWhite, dp(1.5f));
        g_rt->DrawLine({cx - hw, mid - dp(3.f)}, {cx, mid + dp(2.f)}, g_brWhite, dp(1.5f));
        g_rt->DrawLine({cx + hw, mid - dp(3.f)}, {cx, mid + dp(2.f)}, g_brWhite, dp(1.5f));
        g_rt->DrawLine({r.left + dp(5.f), bot}, {r.right - dp(5.f), bot}, g_brWhite, dp(1.5f));
    }

    Label(tb.btn[BTN_OCR],  L"W", false);
    Label(tb.btn[BTN_EXIT], L"✕", false);

    if (brHi) brHi->Release();
}

static void DrawSelectionHandles(const D2D1_RECT_F& sel) {
    float hs = dp(kHandleSize);
    float half = hs * 0.5f;
    ID2D1SolidColorBrush* brHandle = nullptr;
    g_rt->CreateSolidColorBrush({1.f, 1.f, 1.f, 1.f}, &brHandle);
    auto drawHandle = [&](float cx, float cy) {
        g_rt->FillRectangle(D2D1::RectF(cx - half, cy - half, cx + half, cy + half), brHandle);
    };
    drawHandle(sel.left, sel.top);
    drawHandle(sel.right, sel.top);
    drawHandle(sel.left, sel.bottom);
    drawHandle(sel.right, sel.bottom);
    drawHandle((sel.left + sel.right) * 0.5f, sel.top);
    drawHandle((sel.left + sel.right) * 0.5f, sel.bottom);
    drawHandle(sel.left, (sel.top + sel.bottom) * 0.5f);
    drawHandle(sel.right, (sel.top + sel.bottom) * 0.5f);
    if (brHandle) brHandle->Release();
}

// ─────────────────────────────────────────────
// Toast rect (same formula used by Render and WM_LBUTTONDOWN)
// ─────────────────────────────────────────────
static D2D1_RECT_F CalcToastRect() {
    D2D1_RECT_F sel = SelRectF();
    float toastW = dp(300.f);
    float toastH = dp(36.f);
    float tcx = (sel.left + sel.right)  * 0.5f;
    float tcy = (sel.top  + sel.bottom) * 0.5f;
    return D2D1::RectF(tcx - toastW*0.5f, tcy - toastH*0.5f,
                       tcx + toastW*0.5f, tcy + toastH*0.5f);
}

// ─────────────────────────────────────────────
// Main Render
// ─────────────────────────────────────────────
static void Render() {
    if (FAILED(EnsureDeviceResources())) return;

    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());

    // 1. Full screenshot background
    if (g_bgBm)
        g_rt->DrawBitmap(g_bgBm,
            D2D1::RectF(0.f,0.f,(float)g_bmpW,(float)g_bmpH));

    // 2. Dark overlay on everything
    g_rt->FillRectangle(
        D2D1::RectF(0.f,0.f,(float)g_bmpW,(float)g_bmpH), g_brOver);

    if (g_state == State::Selecting) {
        if (g_dragging || g_hasSel) {
            D2D1_RECT_F sel = SelRectF();

            // Reveal selection: redraw the captured pixels, clearing the overlay
            if (g_bgBm)
                g_rt->DrawBitmap(g_bgBm, sel, 1.f,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, sel);

            // Selection border
            g_rt->DrawRectangle(sel, g_brWhite, dp(1.5f));

            // Resize handles
            DrawSelectionHandles(sel);

            // Dimension label
            int sw=(int)(sel.right-sel.left), sh=(int)(sel.bottom-sel.top);
            wchar_t dim[40]; swprintf_s(dim, L"%d × %d", sw, sh);
            D2D1_RECT_F lr={sel.left+dp(2), sel.top-dp(20),
                            sel.left+dp(160), sel.top-dp(3)};
            if (lr.top < 2.f)
                lr={sel.left+dp(2), sel.bottom+dp(3),
                    sel.left+dp(160), sel.bottom+dp(20)};
            g_rt->DrawText(dim,(UINT32)wcslen(dim),g_fmtTb,lr,g_brWhite);
        }
        else {
            // Hint text before any drag
            const wchar_t* kHint = Tr(L"拖拽选取区域  ·  ESC 退出", L"Drag to select  ·  ESC to exit");
            D2D1_RECT_F hr={0.f, (float)g_bmpH*0.5f-dp(16),
                            (float)g_bmpW, (float)g_bmpH*0.5f+dp(16)};
            g_brWhite->SetOpacity(0.5f);
            g_rt->DrawText(kHint,(UINT32)wcslen(kHint),g_fmtTb,hr,g_brWhite);
            g_brWhite->SetOpacity(1.f);
        }
    }
    else {  // Annotating
        D2D1_RECT_F sel = SelRectF();

        // Reveal selection
        if (g_bgBm)
            g_rt->DrawBitmap(g_bgBm, sel, 1.f,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, sel);

        // Draw annotations clipped to selection
        {
            ID2D1Layer* layer = nullptr;
            g_rt->CreateLayer(nullptr, &layer);
            g_rt->PushLayer(D2D1::LayerParameters(sel), layer);
            DrawAllAnnots();
            g_rt->PopLayer();
            SR(layer);
        }

        // Selection border (thinner in annotation mode)
        g_rt->DrawRectangle(sel, g_brWhite, dp(1.f));

        // Resize handles
        DrawSelectionHandles(sel);

        // Toolbar (always on top)
        TbLayout tb = CalcToolbar();
        DrawToolbar(tb);

        // Stroke popup panel (above toolbar if open)
        if (g_popupOpen)
            DrawPopup(CalcPopup(tb));

        // Save status toast — centered in selection, auto-dismisses or click to open
        if (!g_saveMsg.empty()) {
            D2D1_RECT_F tr = CalcToastRect();
            g_rt->FillRoundedRectangle(D2D1::RoundedRect(tr, dp(8.f), dp(8.f)), g_brTb);
            g_brWhite->SetOpacity(1.f);
            g_rt->DrawText(g_saveMsg.c_str(), (UINT32)g_saveMsg.size(), g_fmtTb, tr, g_brWhite);
        }
    }

    HRESULT hr = g_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
        DiscardDeviceResources();
}

// ─────────────────────────────────────────────
// GDI annotation rendering helper
// Creates an HBITMAP of the selected region with
// all committed annotations replayed via GDI.
// Caller is responsible for DeleteObject(result).
// ─────────────────────────────────────────────
static HBITMAP CreateAnnotatedHBitmap() {
    D2D1_RECT_F sel = SelRectF();
    int x0=(int)sel.left, y0=(int)sel.top;
    int w =(int)(sel.right-sel.left);
    int h =(int)(sel.bottom-sel.top);
    if (w<1||h<1) return nullptr;

    // Ensure text still being edited (or IME-composing) is included in the export.
    CommitPendingTextEdit(g_hwnd);

    HDC hdcScr = GetDC(nullptr);
    HDC hdcOut = CreateCompatibleDC(hdcScr);
    HBITMAP hOut = CreateCompatibleBitmap(hdcScr, w, h);
    HGDIOBJ hOld = SelectObject(hdcOut, hOut);

    // 1. Blit the captured screenshot, cropped to selection
    HDC hdcSrc = CreateCompatibleDC(hdcScr);
    HGDIOBJ hOldSrc = SelectObject(hdcSrc, g_hBmp);
    BitBlt(hdcOut, 0, 0, w, h, hdcSrc, x0, y0, SRCCOPY);
    SelectObject(hdcSrc, hOldSrc);
    DeleteDC(hdcSrc);

    // 2. Replay annotations using GDI
    SetBkMode(hdcOut, TRANSPARENT);

    for (const auto& a : g_annots) {
        COLORREF cr = RGB((int)(a.color.r*255.f),
                         (int)(a.color.g*255.f),
                         (int)(a.color.b*255.f));
        int penW = (int)(a.sw + 0.5f);
        HPEN   hPen   = CreatePen(PS_SOLID, penW, cr);
        HBRUSH hNullB = (HBRUSH)GetStockObject(NULL_BRUSH);
        HPEN   hOldP  = (HPEN)SelectObject(hdcOut, hPen);
        HBRUSH hOldB  = (HBRUSH)SelectObject(hdcOut, hNullB);

        int ax1=(int)(a.x1-x0), ay1=(int)(a.y1-y0);
        int ax2=(int)(a.x2-x0), ay2=(int)(a.y2-y0);

        switch (a.type) {
        case Tool::Rect:
            if (a.filled) {
                HBRUSH hFill = CreateSolidBrush(cr);
                HPEN   hSaveP = (HPEN)SelectObject(hdcOut, GetStockObject(NULL_PEN));
                HBRUSH hSaveB = (HBRUSH)SelectObject(hdcOut, hFill);
                Rectangle(hdcOut,
                    (int)(fmin2(a.x1,a.x2)-x0), (int)(fmin2(a.y1,a.y2)-y0),
                    (int)(fmax2(a.x1,a.x2)-x0), (int)(fmax2(a.y1,a.y2)-y0));
                SelectObject(hdcOut, hSaveP);
                SelectObject(hdcOut, hSaveB);
                DeleteObject(hFill);
            } else {
                Rectangle(hdcOut,
                    (int)(fmin2(a.x1,a.x2)-x0), (int)(fmin2(a.y1,a.y2)-y0),
                    (int)(fmax2(a.x1,a.x2)-x0), (int)(fmax2(a.y1,a.y2)-y0));
            }
            break;

        case Tool::Arrow: {
            float len = sqrtf((float)((ax2-ax1)*(ax2-ax1)+(ay2-ay1)*(ay2-ay1)));
            if (len < 2.f) break;
            float dx=(ax2-ax1)/len, dy=(ay2-ay1)/len;
            float aL=fmax2(a.sw*3.f,12.f), aS=aL*.45f;
            int   h1x=(int)(ax2-dx*aL+dy*aS), h1y=(int)(ay2-dy*aL-dx*aS);
            int   h2x=(int)(ax2-dx*aL-dy*aS), h2y=(int)(ay2-dy*aL+dx*aS);

            if (len > aL) {
                MoveToEx(hdcOut, ax1, ay1, nullptr);
                LineTo(hdcOut, (int)(ax2-dx*aL), (int)(ay2-dy*aL));
            }

            // Arrowhead: filled triangle
            POINT tri[3] = {{ax2,ay2},{h1x,h1y},{h2x,h2y}};
            HBRUSH hFill  = CreateSolidBrush(cr);
            HPEN   hSaveP = (HPEN)  SelectObject(hdcOut, GetStockObject(NULL_PEN));
            HBRUSH hSaveB = (HBRUSH)SelectObject(hdcOut, hFill);
            Polygon(hdcOut, tri, 3);
            SelectObject(hdcOut, hSaveP);
            SelectObject(hdcOut, hSaveB);
            DeleteObject(hFill);
            break;
        }

        case Tool::Line:
            MoveToEx(hdcOut, ax1, ay1, nullptr);
            LineTo(hdcOut, ax2, ay2);
            break;

        case Tool::Text:
            DrawTextAnnotGdi(hdcOut, a, x0, y0);
            break;

        case Tool::Ellipse:
            Ellipse(hdcOut,
                (int)(fmin2(a.x1,a.x2)-x0), (int)(fmin2(a.y1,a.y2)-y0),
                (int)(fmax2(a.x1,a.x2)-x0), (int)(fmax2(a.y1,a.y2)-y0));
            break;

        case Tool::Brush:
            if (!a.pts.empty()) {
                std::vector<POINT> gpts;
                gpts.reserve(a.pts.size());
                for (auto& p:a.pts)
                    gpts.push_back({(int)(p.x-x0),(int)(p.y-y0)});
                Polyline(hdcOut, gpts.data(), (int)gpts.size());
            }
            break;
        }

        SelectObject(hdcOut,hOldP); SelectObject(hdcOut,hOldB);
        DeleteObject(hPen);
    }

    SelectObject(hdcOut, hOld);
    DeleteDC(hdcOut);
    ReleaseDC(nullptr, hdcScr);

    return hOut;
}

// ─────────────────────────────────────────────
// Clipboard Export
// ─────────────────────────────────────────────
static bool CopyToClipboard() {
    HBITMAP hOut = CreateAnnotatedHBitmap();
    if (!hOut) return false;

    bool ok = false;
    if (OpenClipboard(g_hwnd)) {
        EmptyClipboard();
        SetClipboardData(CF_BITMAP, hOut);   // clipboard takes ownership
        CloseClipboard();
        ok = true;
    } else {
        DeleteObject(hOut);
    }
    return ok;
}

// ─────────────────────────────────────────────
// Save as PNG
// Saves the annotated selection to
// %USERPROFILE%\Pictures\Screenshot_YYYYMMDD_HHMMSS.png
// ─────────────────────────────────────────────
static bool SaveAsPng() {
    D2D1_RECT_F sel = SelRectF();
    int w = (int)(sel.right - sel.left);
    int h = (int)(sel.bottom - sel.top);
    if (w < 1 || h < 1) return false;

    HBITMAP hBmp = CreateAnnotatedHBitmap();
    if (!hBmp) return false;

    // Build output path: Pictures folder + timestamp filename
    PWSTR pPath = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pPath))) {
        DeleteObject(hBmp); return false;
    }
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\Screenshot_%04d%02d%02d_%02d%02d%02d.png",
               pPath, st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
    CoTaskMemFree(pPath);

    // WIC PNG encode
    IWICBitmap* wicBmp = nullptr;
    HRESULT hr = g_wicFac->CreateBitmapFromHBITMAP(
        hBmp, nullptr, WICBitmapIgnoreAlpha, &wicBmp);
    DeleteObject(hBmp);
    if (FAILED(hr)) return false;

    IWICStream* stream = nullptr;
    hr = g_wicFac->CreateStream(&stream);
    if (SUCCEEDED(hr))
        hr = stream->InitializeFromFilename(path, GENERIC_WRITE);

    IWICBitmapEncoder* encoder = nullptr;
    if (SUCCEEDED(hr))
        hr = g_wicFac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr))
        hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);

    IWICBitmapFrameEncode* frame = nullptr;
    if (SUCCEEDED(hr))
        hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr))
        hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr))
        hr = frame->SetSize((UINT)w, (UINT)h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(hr))
        hr = frame->SetPixelFormat(&fmt);
    if (SUCCEEDED(hr))
        hr = frame->WriteSource(wicBmp, nullptr);
    if (SUCCEEDED(hr))
        hr = frame->Commit();
    if (SUCCEEDED(hr))
        hr = encoder->Commit();

    if (frame)   frame->Release();
    if (encoder) encoder->Release();
    if (stream)  stream->Release();
    if (wicBmp)  wicBmp->Release();

    if (SUCCEEDED(hr)) { g_savePath = path; return true; }
    g_savePath.clear();
    return false;
}

// ─────────────────────────────────────────────
// OCR Helpers — Baidu OCR via WinHTTP + Crypt32
// ─────────────────────────────────────────────

// Encode an HBITMAP to PNG bytes in memory (WIC → IStream on global heap).
static std::vector<BYTE> GetPngBytes(HBITMAP hBmp) {
    std::vector<BYTE> result;
    if (!hBmp) return result;

    IWICBitmap* wicBmp = nullptr;
    HRESULT hr = g_wicFac->CreateBitmapFromHBITMAP(
        hBmp, nullptr, WICBitmapIgnoreAlpha, &wicBmp);
    if (FAILED(hr)) return result;

    UINT w = 0, h = 0;
    wicBmp->GetSize(&w, &h);

    // Create an in-memory stream backed by global heap
    IStream* memStream = nullptr;
    hr = CreateStreamOnHGlobal(nullptr, TRUE, &memStream);
    if (FAILED(hr)) { wicBmp->Release(); return result; }

    IWICStream* wicStream = nullptr;
    hr = g_wicFac->CreateStream(&wicStream);
    if (SUCCEEDED(hr))
        hr = wicStream->InitializeFromIStream(memStream);

    IWICBitmapEncoder* encoder = nullptr;
    if (SUCCEEDED(hr))
        hr = g_wicFac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr))
        hr = encoder->Initialize(wicStream, WICBitmapEncoderNoCache);

    IWICBitmapFrameEncode* frame = nullptr;
    if (SUCCEEDED(hr))
        hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr))
        hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr))
        hr = frame->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(hr))
        hr = frame->SetPixelFormat(&fmt);
    if (SUCCEEDED(hr))
        hr = frame->WriteSource(wicBmp, nullptr);
    if (SUCCEEDED(hr))
        hr = frame->Commit();
    if (SUCCEEDED(hr))
        hr = encoder->Commit();

    if (SUCCEEDED(hr)) {
        // Read all bytes from the memory stream
        STATSTG stat = {};
        memStream->Stat(&stat, STATFLAG_NONAME);
        ULONG cbSize = (ULONG)stat.cbSize.QuadPart;
        if (cbSize > 4 * 1024 * 1024) {
            // Image too large (>4MB) — Baidu OCR limit
            // Just return what we have; DoOcr will handle the empty case
        }
        LARGE_INTEGER li = {};
        memStream->Seek(li, STREAM_SEEK_SET, nullptr);
        result.resize(cbSize);
        ULONG cbRead = 0;
        memStream->Read(result.data(), cbSize, &cbRead);
        result.resize(cbRead);
    }

    if (frame)   frame->Release();
    if (encoder) encoder->Release();
    if (wicStream) wicStream->Release();
    if (memStream) memStream->Release();
    if (wicBmp)  wicBmp->Release();
    return result;
}

// Base64-encode raw bytes using Windows Crypt32 API (no external deps).
static std::string Base64Encode(const BYTE* data, DWORD size) {
    if (!data || size == 0) return {};
    DWORD b64Len = 0;
    if (!CryptBinaryToStringA(data, size,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            nullptr, &b64Len))
        return {};
    std::string result(b64Len, '\0');
    if (!CryptBinaryToStringA(data, size,
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            &result[0], &b64Len))
        return {};
    // Strip trailing null terminator
    while (!result.empty() && result.back() == '\0')
        result.pop_back();
    return result;
}

// URL-encode a string per RFC 3986 — all non-alphanumeric chars except -_.~
// Base64 contains + / = which MUST be percent-encoded; the API auto-decodes on receipt.
static std::string UrlEncode(const std::string& src) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(src.size() * 3);
    for (unsigned char c : src) {
        if ((c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            result += (char)c;
        } else {
            result += '%';
            result += kHex[c >> 4];
            result += kHex[c & 0x0F];
        }
    }
    return result;
}

// Wide string -> UTF-8 (libcurl expects UTF-8 URLs and headers).
static std::string WideToUtf8(const wchar_t* src) {
    if (!src || !*src) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, src, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string result(len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, src, -1, &result[0], len, nullptr, nullptr);
    return result;
}

// UTF-8 -> wide string.
static std::wstring Utf8ToWide(const std::string& src) {
    if (src.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, src.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring result(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, src.c_str(), -1, &result[0], len);
    result.pop_back();  // drop the terminating null
    return result;
}

// libcurl write callback: append received bytes to the caller's std::string.
static size_t WriteResponseCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

// Perform an HTTPS POST via libcurl, return response body as std::string.
static bool WinHttpPost(const wchar_t* host, WORD port,
                         const wchar_t* path,
                         const std::string& postBody,
                         const wchar_t* contentType,
                         std::string& response) {
    response.clear();

    // curl_global_init must be called once before any curl_easy_* call.
    static bool s_curlInitialized = false;
    if (!s_curlInitialized) {
        curl_global_init(CURL_GLOBAL_ALL);
        s_curlInitialized = true;
    }

    // Build the URL: https://host[:port]/path (plain HTTP for non-443 ports).
    std::string url = (port == 443) ? "https://" : "http://";
    url += WideToUtf8(host);
    if (port != 443 && port != 80)
        url += ":" + std::to_string(port);
    url += WideToUtf8(path);

    CURL* curl = curl_easy_init();
    if (!curl) return false;

    std::string ctHeader = "Content-Type: " + WideToUtf8(contentType);
    struct curl_slist* headers = curl_slist_append(nullptr, ctHeader.c_str());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)postBody.size());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteResponseCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);

    // Preserve the previous lenient TLS policy (unknown/invalid certs ignored).
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    // Bound the request so the UI never blocks indefinitely.
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);

    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    return res == CURLE_OK && httpCode >= 200 && httpCode < 300;
}

// Parse a simple JSON string value for a given key.
// Returns the string value (without quotes) or empty on failure.
static std::string ExtractJsonString(const std::string& json, const std::string& key) {
    try {
        auto root = nlohmann::json::parse(json);
        if (root.is_object() && root.contains(key) && root[key].is_string()) {
            return root[key].get<std::string>();
        }
    }
    catch (...) {
    }
    return {};
}


static std::string GetBaiduAccessToken() {
   
    std::string jsonStr;
    if (!PrettyUtilsDb::Singleton().GetProperty("apikeys.baiduOCR", jsonStr))
    {
        return {};
    }

    std::string accessKeyId;
    std::string accessKeySecret;
    try
    {
        auto root = nlohmann::json::parse(jsonStr);
        accessKeyId = root.value("accessKeyId", "");
        accessKeySecret = root.value("accessKeySecret", "");
    }
    catch (...)
    {
        return {};
    }

    if (accessKeyId.empty() || accessKeySecret.empty())
    {
        return {};
    }

    // Build POST body: grant_type=client_credentials&client_id=AK&client_secret=SK
    std::string body = "grant_type=client_credentials&client_id=";
    body += accessKeyId;
    body += "&client_secret=";
    body += accessKeySecret;
    std::string response;
    if (!WinHttpPost(L"aip.baidubce.com", 443,
                     L"/oauth/2.0/token",
                     body,
                     L"application/x-www-form-urlencoded",
                     response))
        return {};

    return ExtractJsonString(response, "access_token");
}

// ─────────────────────────────────────────────
// OCR provider selection — Baidu or Google Cloud Vision
// ─────────────────────────────────────────────
enum class OcrProvider : int { Baidu, Google, None };

// Whether Baidu OCR credentials are present in the config DB.
static bool HasBaiduKeys() {
    std::string jsonStr;
    return PrettyUtilsDb::Singleton().GetProperty("apikeys.baiduOCR", jsonStr) &&
           !jsonStr.empty();
}

// Read the Google Cloud Vision API key from the config DB
// (property "apikeys.googleVision": {"apiKey":"AIza..."}).
static std::string GetGoogleApiKey() {
    std::string jsonStr;
    if (!PrettyUtilsDb::Singleton().GetProperty("apikeys.googleVision", jsonStr))
        return {};
    try {
        auto root = nlohmann::json::parse(jsonStr);
        return root.value("apiKey", "");
    }
    catch (...) {
        return {};
    }
}

// Pick the active OCR provider: an explicit "apikeys.ocrProvider" config wins;
// if it is unset or the chosen provider lacks credentials, fall back to the
// other configured provider (Baidu preferred when both are configured).
static OcrProvider GetOcrProvider() {
    std::string providerStr;
    //return OcrProvider::Google;
    if (PrettyUtilsDb::Singleton().GetProperty("apikeys.ocrProvider", providerStr)) {
        size_t b = providerStr.find_first_not_of(" \t\r\n");
        size_t e = providerStr.find_last_not_of(" \t\r\n");
        if (b != std::string::npos)
            providerStr = providerStr.substr(b, e - b + 1);
        else
            providerStr.clear();

        if (providerStr == "google")
            return !GetGoogleApiKey().empty()  ? OcrProvider::Google
                 : HasBaiduKeys()              ? OcrProvider::Baidu
                                               : OcrProvider::None;
        if (providerStr == "baidu")
            return HasBaiduKeys()              ? OcrProvider::Baidu
                 : !GetGoogleApiKey().empty()  ? OcrProvider::Google
                                               : OcrProvider::None;
    }

    if (HasBaiduKeys()) return OcrProvider::Baidu;
    if (!GetGoogleApiKey().empty()) return OcrProvider::Google;
    return OcrProvider::None;
}

// A single OCR word with its axis-aligned bounding box (shared by providers).
struct WordInfo {
    std::wstring text;
    int top;
    int left;
    int right;  // left + width
    int height;
};

// Reconstruct reading-order text from word boxes: group words into lines by
// vertical proximity, then rebuild indentation and inter-word spacing from the
// pixel offsets. Shared by the Baidu and Google response parsers.
static std::wstring BuildLayoutText(std::vector<WordInfo>& words) {
    std::wstring result;
    if (words.empty()) return result;

    // Find global minimum left for baseline indentation
    int globalMinLeft = words[0].left;
    for (const auto& w : words) {
        if (w.left < globalMinLeft) globalMinLeft = w.left;
    }

    // Estimate median line height for tolerance when grouping by top
    std::vector<int> heights;
    for (const auto& w : words) heights.push_back(w.height);
    std::sort(heights.begin(), heights.end());
    int medianHeight = heights[heights.size() / 2];
    int lineTolerance = medianHeight / 2;

    // Sort words by top first for line grouping
    std::sort(words.begin(), words.end(),
        [](const WordInfo& a, const WordInfo& b) { return a.top < b.top; });

    // Group words into lines based on top proximity
    std::vector<std::vector<WordInfo>> lines;
    for (const auto& w : words) {
        bool added = false;
        for (auto& line : lines) {
            if (std::abs(w.top - line[0].top) <= lineTolerance) {
                line.push_back(w);
                added = true;
                break;
            }
        }
        if (!added) {
            lines.push_back({w});
        }
    }

    // Sort each line left-to-right
    for (auto& line : lines) {
        std::sort(line.begin(), line.end(),
            [](const WordInfo& a, const WordInfo& b) { return a.left < b.left; });
    }

    // Space width estimate for converting pixel gaps to spaces (~8 px per space)
    const int kSpaceWidth = 10;

    // Build result with indentation
    for (size_t li = 0; li < lines.size(); li++) {
        const auto& line = lines[li];
        if (line.empty()) continue;

        // Leading indentation based on first word's left offset
        int indent = (line[0].left - globalMinLeft) / kSpaceWidth;
        if (indent < 0) indent = 0;

        std::wstring lineText(indent, L' ');

        // Add words with inter-word spacing based on pixel gaps
        for (size_t wi = 0; wi < line.size(); wi++) {
            if (wi > 0) {
                int gap = line[wi].left - line[wi - 1].right;
                int spaces = gap / kSpaceWidth;
                if (spaces < 1) spaces = 1;  // at least one space
                lineText += std::wstring(spaces, L' ');
            }
            lineText += line[wi].text;
        }

        if (li > 0) result += L"\r\n";
        result += lineText;
    }

    return result;
}

// Extract all "words" fields from a Baidu OCR response JSON.
static std::wstring ParseOcrWordsResult(const std::string& json) {
    std::wstring result;

    try {
        auto root = nlohmann::json::parse(json);

        if (!root.contains("words_result") || !root["words_result"].is_array())
            return result;

        std::vector<WordInfo> words;
        for (const auto& item : root["words_result"]) {
            if (!item.contains("words") || !item["words"].is_string()) continue;
            if (!item.contains("location")) continue;

            WordInfo wi;
            wi.text = Utf8ToWide(item["words"].get<std::string>());
            if (wi.text.empty()) continue;
            wi.top    = item["location"]["top"].get<int>();
            wi.left   = item["location"]["left"].get<int>();
            wi.right  = wi.left + item["location"]["width"].get<int>();
            wi.height = item["location"]["height"].get<int>();
            words.push_back(std::move(wi));
        }

        return BuildLayoutText(words);

    } catch (const std::exception& /*e*/) {
        //OutputDebugStringA(("ParseOcrWordsResult JSON error: " + std::string(e.what()) + "\n").c_str());
    } catch (...) {
        //OutputDebugStringA("ParseOcrWordsResult unknown JSON error\n");
    }

    return result;
}

// Parse a Google Cloud Vision TEXT_DETECTION response into layout-reconstructed text.
// textAnnotations[0] aggregates the whole detected text; the remaining entries are
// per-word annotations with boundingPoly vertices that feed the same layout builder
// used for Baidu words.
static std::wstring ParseGoogleVisionResult(const std::string& json) {
    std::wstring result;

    try {
        auto root = nlohmann::json::parse(json);

        if (!root.contains("responses") || !root["responses"].is_array() ||
            root["responses"].empty() || !root["responses"][0].is_object())
            return result;

        const auto& resp = root["responses"][0];

        std::vector<WordInfo> words;
        std::wstring fullText;

        if (resp.contains("textAnnotations") && resp["textAnnotations"].is_array() &&
            !resp["textAnnotations"].empty()) {
            const auto& anns = resp["textAnnotations"];

            // First entry aggregates the whole detected text.
            if (anns[0].is_object() && anns[0].contains("description") &&
                anns[0]["description"].is_string())
                fullText = Utf8ToWide(anns[0]["description"].get<std::string>());

            // Remaining entries are per-word annotations with bounding boxes.
            for (size_t i = 1; i < anns.size(); i++) {
                const auto& ann = anns[i];
                if (!ann.is_object() || !ann.contains("description") ||
                    !ann["description"].is_string())
                    continue;

                WordInfo wi;
                wi.text = Utf8ToWide(ann["description"].get<std::string>());
                if (wi.text.empty()) continue;

                // boundingPoly.vertices -> axis-aligned box (min/max of the corners).
                bool haveBox = false;
                if (ann.contains("boundingPoly") && ann["boundingPoly"].is_object() &&
                    ann["boundingPoly"].contains("vertices") &&
                    ann["boundingPoly"]["vertices"].is_array()) {
                    const auto& verts = ann["boundingPoly"]["vertices"];
                    int minX = 0, maxX = 0, minY = 0, maxY = 0;
                    bool anyVertex = false;
                    for (const auto& v : verts) {
                        if (!v.is_object() || !v.contains("x") || !v.contains("y"))
                            continue;
                        int x = v["x"].get<int>();
                        int y = v["y"].get<int>();
                        if (!anyVertex) {
                            minX = maxX = x;
                            minY = maxY = y;
                            anyVertex = true;
                        } else {
                            minX = std::min(minX, x);
                            maxX = std::max(maxX, x);
                            minY = std::min(minY, y);
                            maxY = std::max(maxY, y);
                        }
                    }
                    if (anyVertex) {
                        wi.left   = minX;
                        wi.right  = maxX;
                        wi.top    = minY;
                        wi.height = maxY - minY;
                        haveBox   = true;
                    }
                }
                if (!haveBox) continue;  // no usable box -> drop the word
                words.push_back(std::move(wi));
            }
        }

        // Prefer per-word layout (keeps indentation/spacing); otherwise fall back
        // to the structured full text with line breaks, then the aggregate text.
        if (!words.empty())
            return BuildLayoutText(words);

        if (resp.contains("fullTextAnnotation") && resp["fullTextAnnotation"].is_object() &&
            resp["fullTextAnnotation"].contains("text") &&
            resp["fullTextAnnotation"]["text"].is_string()) {
            std::wstring t = Utf8ToWide(resp["fullTextAnnotation"]["text"].get<std::string>());
            if (!t.empty()) return t;
        }
        return fullText;

    } catch (const std::exception& /*e*/) {
        //OutputDebugStringA(("ParseGoogleVisionResult JSON error: " + std::string(e.what()) + "\n").c_str());
    } catch (...) {
        //OutputDebugStringA("ParseGoogleVisionResult unknown JSON error\n");
    }

    return result;
}

// Baidu OCR: OAuth access token + form POST to the "accurate" endpoint.
static std::wstring DoOcrBaidu(const std::string& b64) {
    // 1. Get OAuth access token
    std::string accessToken = GetBaiduAccessToken();
    if (accessToken.empty()) {
        g_saveMsg = Tr(L"✕ OCR(百度) 获取访问令牌失败", L"✕ OCR (Baidu): could not get an access token");
        return {};
    }

    // 2. POST to Baidu OCR API
    std::wstring path = L"/rest/2.0/ocr/v1/accurate?access_token=" + Utf8ToWide(accessToken);

    std::string postBody = "image=" + UrlEncode(b64) +
                           "&language_type=CHN_ENG" +
                           "&detect_direction=true";

    std::string response;
    if (!WinHttpPost(L"aip.baidubce.com", 443,
                     path.c_str(),
                     postBody,
                     L"application/x-www-form-urlencoded",
                     response)) {
        g_saveMsg = Tr(L"✕ OCR(百度) 请求失败", L"✕ OCR (Baidu): request failed");
        return {};
    }

    // 3. Parse response: check for API errors first
    std::string errorMsg = ExtractJsonString(response, "error_msg");
    if (!errorMsg.empty()) {
        g_saveMsg = Tr(L"✕ OCR(百度) ", L"✕ OCR (Baidu): ") + Utf8ToWide(errorMsg);
        return {};
    }
    if (response.empty()) {
        g_saveMsg = Tr(L"✕ OCR(百度) 请求失败", L"✕ OCR (Baidu): request failed");
        return {};
    }

    // 4. Extract words from words_result array
    std::wstring ocrResult = ParseOcrWordsResult(response);
    if (ocrResult.empty()) {
        g_saveMsg = Tr(L"✕ OCR(百度) 未识别到文字", L"✕ OCR (Baidu): no text found");
        return {};
    }
    return ocrResult;
}

// Google OCR: Cloud Vision TEXT_DETECTION authenticated with an API key.
static std::wstring DoOcrGoogle(const std::string& b64) {
    std::string apiKey =  GetGoogleApiKey();
    if (apiKey.empty()) {
        g_saveMsg = Tr(L"✕ OCR(Google) 未配置 API Key", L"✕ OCR (Google): API key not configured");
        return {};
    }

    // Build the JSON request body.
    nlohmann::json body;
    body["requests"] = nlohmann::json::array();
    nlohmann::json req;
    req["image"]["content"] = b64;
    req["features"] = nlohmann::json::array();
    req["features"].push_back({{"type", "TEXT_DETECTION"}});
    body["requests"].push_back(req);
    std::string postBody = body.dump();

    // API key travels in the query string: /v1/images:annotate?key=...
    std::wstring path = L"/v1/images:annotate?key=" + Utf8ToWide(UrlEncode(apiKey));

    std::string response;
    if (!WinHttpPost(L"vision.googleapis.com", 443,
                     path.c_str(),
                     postBody,
                     L"application/json",
                     response)) {
        g_saveMsg = Tr(L"✕ OCR(Google) 请求失败", L"✕ OCR (Google): request failed");
        return {};
    }

    // Top-level error (auth/quota) or per-request error inside responses[0].
    std::string errMsg;
    try {
        auto root = nlohmann::json::parse(response);
        if (root.contains("error") && root["error"].is_object() &&
            root["error"].contains("message") && root["error"]["message"].is_string()) {
            errMsg = root["error"]["message"].get<std::string>();
        } else if (root.contains("responses") && root["responses"].is_array() &&
                   !root["responses"].empty() && root["responses"][0].is_object() &&
                   root["responses"][0].contains("error") &&
                   root["responses"][0]["error"].is_object() &&
                   root["responses"][0]["error"].contains("message") &&
                   root["responses"][0]["error"]["message"].is_string()) {
            errMsg = root["responses"][0]["error"]["message"].get<std::string>();
        }
    } catch (...) {
    }
    if (!errMsg.empty()) {
        g_saveMsg = Tr(L"✕ OCR(Google) ", L"✕ OCR (Google): ") + Utf8ToWide(errMsg);
        return {};
    }

    std::wstring ocrResult = ParseGoogleVisionResult(response);
    if (ocrResult.empty()) {
        g_saveMsg = Tr(L"✕ OCR(Google) 未识别到文字", L"✕ OCR (Google): no text found");
        return {};
    }
    return ocrResult;
}

// Main OCR function: capture annotated screenshot → OCR → clipboard + message
static bool DoOcr() {
    // 1. Get annotated HBITMAP
    HBITMAP hBmp = CreateAnnotatedHBitmap();
    if (!hBmp) return false;

    // 2. Encode to PNG bytes in memory
    std::vector<BYTE> pngBytes = GetPngBytes(hBmp);
    DeleteObject(hBmp);
    if (pngBytes.empty()) return false;

    // 3. Base64 encode
    std::string b64 = Base64Encode(pngBytes.data(), (DWORD)pngBytes.size());
    if (b64.empty()) return false;

    // 4. Run the configured OCR provider (Baidu or Google)
    std::wstring ocrResult;
    switch (GetOcrProvider()) {
    case OcrProvider::Google:
        ocrResult = DoOcrGoogle(b64);
        break;
    case OcrProvider::Baidu:
        ocrResult = DoOcrBaidu(b64);
        break;
    default:
        g_saveMsg = Tr(L"✕ OCR 未配置 API 密钥（百度或 Google）",
                       L"✕ OCR: no API key configured (Baidu or Google)");
        return false;
    }
    if (ocrResult.empty()) return false;  // g_saveMsg already set by the provider

    // 5. Copy to clipboard
    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        size_t cbSize = (ocrResult.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, cbSize);
        if (hMem) {
            void* pMem = GlobalLock(hMem);
            if (pMem) {
                memcpy(pMem, ocrResult.c_str(), cbSize);
                GlobalUnlock(hMem);
            }
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
        CloseClipboard();
    }

    // 6. Show result in message box
    /*MessageBoxW(nullptr, ocrResult.c_str(), Tr(L"OCR 识别结果", L"OCR result"),
                MB_OK | MB_ICONINFORMATION | MB_TOPMOST);*/

    return true;
}

// ─────────────────────────────────────────────
// IME Helpers
// ─────────────────────────────────────────────
// Move the IME composition window to the current text-anchor position and
// set the composition font to match the annotation style.
static void UpdateImePos(HWND hwnd) {
    HIMC himc = ImmGetContext(hwnd);
    if (!himc) return;

    float fontSize = fmax2(dp(12.f), kWidths[g_widthIdx]*5.f + dp(8.f));

    // Compute actual caret X: text anchor + measured width of committed text
    LONG caretX = (LONG)(g_cur.x1 + MeasureTextBufWidth());
    LONG caretY = (LONG)g_cur.y1;

    // Composition window: position at caret
    COMPOSITIONFORM cf = {};
    cf.dwStyle        = CFS_POINT;
    cf.ptCurrentPos.x = caretX;
    cf.ptCurrentPos.y = caretY;
    ImmSetCompositionWindow(himc, &cf);

    // Candidate window: just below the caret line
    CANDIDATEFORM cand = {};
    cand.dwIndex        = 0;
    cand.dwStyle        = CFS_CANDIDATEPOS;
    cand.ptCurrentPos.x = caretX;
    cand.ptCurrentPos.y = caretY + (LONG)fontSize;
    ImmSetCandidateWindow(himc, &cand);

    // Composition font (matches DrawAnnotD2D text rendering)
    LOGFONT lf = {};
    lf.lfHeight   = -(LONG)fontSize;
    lf.lfCharSet  = DEFAULT_CHARSET;
    lf.lfQuality  = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");
    ImmSetCompositionFont(himc, &lf);

    ImmReleaseContext(hwnd, himc);
}

// ─────────────────────────────────────────────
// Pencil cursor  (32×32 ARGB, hotspot at tip)
// ─────────────────────────────────────────────
static HCURSOR CreatePencilCursor()
{
    const int N = 32;
    UINT32 px[N * N] = {};   // ARGB, fully transparent initially

    auto put = [&](int x, int y, UINT32 c) {
        if ((unsigned)x < (unsigned)N && (unsigned)y < (unsigned)N)
            px[y * N + x] = c;
    };

    // Colors (ARGB: 0xAARRGGBB)
    const UINT32 BK = 0xFF1A1A1A;  // near-black outline
    const UINT32 YL = 0xFFEDC03A;  // pencil body (yellow)
    const UINT32 PK = 0xFFD97878;  // eraser (pink)
    const UINT32 SV = 0xFFAAAAAA;  // ferrule (silver)
    const UINT32 WD = 0xFFCC7733;  // wooden cone (brown)
    const UINT32 GP = 0xFF555555;  // graphite tip (dark grey)

    // Pencil axis: eraser at (23,2) → tip at (2,23), direction (−1,+1), 21 steps.
    // Cross-section (perpendicular) is in direction (+1,+1)/( −1,−1) with half-width hw.
    // Sections by axis step t:
    //   0-2   eraser     hw=2
    //   3-4   ferrule    hw=2
    //   5-17  body       hw=2
    //  18     cone       hw=2
    //  19     cone       hw=1
    //  20     cone       hw=0  (single pixel)
    //  21     graphite   hw=0

    struct Sec { int t0, t1; UINT32 c; int hw; };
    Sec secs[] = {
        { 0,  2, PK, 2 },
        { 3,  4, SV, 2 },
        { 5, 17, YL, 2 },
        {18, 18, WD, 2 },
        {19, 19, WD, 1 },
        {20, 20, WD, 0 },
        {21, 21, GP, 0 },
    };
    for (auto& s : secs)
        for (int t = s.t0; t <= s.t1; t++) {
            int cx = 23 - t, cy = 2 + t;
            for (int d = -s.hw; d <= s.hw; d++)
                put(cx + d, cy + d, s.c);
        }

    // Black outline: any transparent pixel adjacent to a filled pixel gets BK
    UINT32 tmp[N * N];
    memcpy(tmp, px, sizeof(px));
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++)
            if (!tmp[y*N+x])
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx=x+dx, ny=y+dy;
                        if ((unsigned)nx<(unsigned)N && (unsigned)ny<(unsigned)N
                            && tmp[ny*N+nx])
                        { px[y*N+x] = BK; goto next_px; }
                    }
            next_px:;

    // Create 32-bit ARGB DIB section
    BITMAPV5HEADER bh = {};
    bh.bV5Size        = sizeof(bh);
    bh.bV5Width       = N;
    bh.bV5Height      = -N;   // top-down
    bh.bV5Planes      = 1;
    bh.bV5BitCount    = 32;
    bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask     = 0x00FF0000;
    bh.bV5GreenMask   = 0x0000FF00;
    bh.bV5BlueMask    = 0x000000FF;
    bh.bV5AlphaMask   = 0xFF000000;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdc, (BITMAPINFO*)&bh,
                                    DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!hBmp) return nullptr;
    memcpy(bits, px, sizeof(px));

    // All-zero AND mask: let alpha channel in color bitmap handle transparency
    BYTE maskData[N * N / 8] = {};
    HBITMAP hMask = CreateBitmap(N, N, 1, 1, maskData);

    ICONINFO ii = {};
    ii.fIcon    = FALSE;
    ii.xHotspot = 2;    // graphite tip is at (2, 23)
    ii.yHotspot = 23;
    ii.hbmMask  = hMask;
    ii.hbmColor = hBmp;

    HCURSOR hCur = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(hBmp);
    DeleteObject(hMask);
    return hCur;
}

// ─────────────────────────────────────────────
// Line-angle constraint  (Ctrl held while drawing)
// Snaps the endpoint to the nearest 0°/45°/90° direction.
// ─────────────────────────────────────────────
static void ConstrainToCircle(float x1, float y1, float& x2, float& y2)
{
    float dx = x2 - x1, dy = y2 - y1;
    float d = fminf(fabsf(dx), fabsf(dy));
    x2 = x1 + (dx >= 0.f ? d : -d);
    y2 = y1 + (dy >= 0.f ? d : -d);
}

static void ConstrainLine45(float x1, float y1, float& x2, float& y2)
{
    float dx = x2 - x1, dy = y2 - y1;
    float ax = fabsf(dx), ay = fabsf(dy);
    // tan(22.5°) = √2 − 1 ≈ 0.4142  —  defines the snap-sector boundaries
    const float T = 0.4142f;
    if (ax < ay * T) {           // nearly vertical → snap to vertical
        x2 = x1;
    } else if (ay < ax * T) {   // nearly horizontal → snap to horizontal
        y2 = y1;
    } else {                     // 45° diagonal
        float d = fminf(ax, ay);
        x2 = x1 + (dx >= 0.f ? d : -d);
        y2 = y1 + (dy >= 0.f ? d : -d);
    }
}

static void OpenSavedFolder() {
    if (g_savePath.empty()) return;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHParseDisplayName(g_savePath.c_str(), nullptr, &pidl, 0, nullptr))) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
    }
}

// ─────────────────────────────────────────────
// Window Procedure
// ─────────────────────────────────────────────
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {

    // ── Setup ──────────────────────────────────
    case WM_CREATE:
        SetTimer(hwnd, kBlinkTimer, 530, nullptr);
        return 0;

    case WM_TIMER:
        if (wp==kBlinkTimer && g_textEdit) {
            g_caretVis = !g_caretVis;
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        if (wp==kSaveTimer) {
            KillTimer(hwnd, kSaveTimer);
            g_saveMsg.clear();
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        return 0;

    // ── Rendering ──────────────────────────────
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd,&ps);
        Render();
        EndPaint(hwnd,&ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;

    // ── Mouse: move ────────────────────────────
    case WM_MOUSEMOVE: {
        float mx=(float)GET_X_LPARAM(lp), my=(float)GET_Y_LPARAM(lp);
        if (g_state==State::Selecting && g_dragging) {
            g_sx1=mx; g_sy1=my;
            InvalidateRect(hwnd,nullptr,FALSE);
        } else if (g_resizing) {
            float dx = mx - g_resizeStartX;
            float dy = my - g_resizeStartY;
            switch (g_resizeHandle) {
            case HandleType::Left:
                g_sx0 = g_resizeStartSX0 + dx;
                break;
            case HandleType::Right:
                g_sx1 = g_resizeStartSX1 + dx;
                break;
            case HandleType::Top:
                g_sy0 = g_resizeStartSY0 + dy;
                break;
            case HandleType::Bottom:
                g_sy1 = g_resizeStartSY1 + dy;
                break;
            case HandleType::TopLeft:
                g_sx0 = g_resizeStartSX0 + dx;
                g_sy0 = g_resizeStartSY0 + dy;
                break;
            case HandleType::TopRight:
                g_sx1 = g_resizeStartSX1 + dx;
                g_sy0 = g_resizeStartSY0 + dy;
                break;
            case HandleType::BottomLeft:
                g_sx0 = g_resizeStartSX0 + dx;
                g_sy1 = g_resizeStartSY1 + dy;
                break;
            case HandleType::BottomRight:
                g_sx1 = g_resizeStartSX1 + dx;
                g_sy1 = g_resizeStartSY1 + dy;
                break;
            default:
                break;
            }
            InvalidateRect(hwnd,nullptr,FALSE);
        } else if (g_state==State::Annotating && g_drawing) {
            if (g_tool==Tool::Brush)
                g_cur.pts.push_back({mx,my});
            else {
                g_cur.x2=mx; g_cur.y2=my;
                if (g_tool==Tool::Line && (GetKeyState(VK_CONTROL)&0x8000))
                    ConstrainLine45(g_cur.x1, g_cur.y1, g_cur.x2, g_cur.y2);
                else if (g_tool==Tool::Ellipse && (GetKeyState(VK_CONTROL)&0x8000))
                    ConstrainToCircle(g_cur.x1, g_cur.y1, g_cur.x2, g_cur.y2);
            }
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        return 0;
    }

    // ── Mouse: left button down ────────────────
    case WM_LBUTTONDOWN: {
        float mx=(float)GET_X_LPARAM(lp), my=(float)GET_Y_LPARAM(lp);
        SetCapture(hwnd);

        if (g_state==State::Selecting) {
            g_textBuf.clear(); g_textEdit=false;
            g_sx0=g_sx1=mx; g_sy0=g_sy1=my;
            g_dragging=true; g_hasSel=false;
            return 0;
        }

        // ── Annotating state ──

        // Click on save toast → open folder in Explorer, dismiss toast
        if (!g_saveMsg.empty() && !g_savePath.empty()) {
            D2D1_RECT_F tr = CalcToastRect();
            if (mx >= tr.left && mx <= tr.right && my >= tr.top && my <= tr.bottom) {
                KillTimer(hwnd, kSaveTimer);
                g_saveMsg.clear();
                ReleaseCapture();
                OpenSavedFolder();
                return 0;
            }
        }

        D2D1_RECT_F sel = SelRectF();
        HandleType handleHit = HitTestHandle(mx, my, sel);
        if (handleHit != HandleType::None) {
            g_resizeHandle = handleHit;
            g_resizing = true;
            g_resizeStartX = mx;
            g_resizeStartY = my;
            g_resizeStartSX0 = g_sx0;
            g_resizeStartSY0 = g_sy0;
            g_resizeStartSX1 = g_sx1;
            g_resizeStartSY1 = g_sy1;
            return 0;
        }

        TbLayout tb = CalcToolbar();

        // If popup is open, hit-test it first
        if (g_popupOpen) {
            PopupLayout pop = CalcPopup(tb);
            int phit = HitTestPopup(pop, mx, my);
            if (phit >= 0) {
                // Select color or width; keep popup open for multi-selection
                if (phit < POP_WIDTH0)
                    g_colorIdx = phit;
                else
                    g_widthIdx = phit - POP_WIDTH0;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (phit == -2) {   // inside panel, not on any item
                ReleaseCapture(); return 0;
            }
            // Clicked outside popup → close it and fall through
            g_popupOpen = false;
        }

        int hit = HitTest(tb, mx, my);

        if (hit == -2) {  // inside toolbar, no button → ignore
            ReleaseCapture(); return 0;
        }

        // Outside toolbar → restart selection
        bool outside = mx<sel.left-2||mx>sel.right+2||
                       my<sel.top-2 ||my>sel.bottom+2;
        if (hit<0 && outside) {
            if (g_textEdit && !g_textBuf.empty()) {
                Annot ta=g_cur; ta.text=g_textBuf;
                g_annots.push_back(ta); g_redo.clear();
            }
            g_textBuf.clear(); g_textEdit=false;
            g_state=State::Selecting;
            g_annots.clear(); g_redo.clear(); g_hasSel=false;
            g_sx0=g_sx1=mx; g_sy0=g_sy1=my; g_dragging=true;
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }

        // Toolbar button hit
        if (hit >= 0) {
            // Commit any active text edit
            if (g_textEdit && !g_textBuf.empty()) {
                Annot ta=g_cur; ta.text=g_textBuf;
                g_annots.push_back(ta);
                g_redo.clear();
            }
            g_textBuf.clear(); g_textEdit=false;

            if (hit>=BTN_TOOL0 && hit<BTN_TOOL0+6) {
                g_tool=(Tool)(hit-BTN_TOOL0);
                g_popupOpen=false;
            }
            else if (hit==BTN_STROKE) {
                g_popupOpen = !g_popupOpen;
            }
            else if (hit==BTN_UNDO && !g_annots.empty()) {
                g_redo.push_back(g_annots.back());
                g_annots.pop_back();
                g_popupOpen=false;
            }
            else if (hit==BTN_REDO && !g_redo.empty()) {
                g_annots.push_back(g_redo.back());
                g_redo.pop_back();
                g_popupOpen=false;
            }
            else if (hit==BTN_COPY) {
                ReleaseCapture();
                CopyToClipboard(); PostQuitMessage(0); return 0;
            }
            else if (hit==BTN_SAVE) {
                ReleaseCapture();
                bool ok = SaveAsPng();
                g_saveMsg = ok ? Tr(L"✓ 已保存 — 单击打开文件夹", L"✓ Saved — click to open the folder")
                               : Tr(L"✕ 保存失败", L"✕ Save failed");
                SetTimer(hwnd, kSaveTimer, 2500, nullptr);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            else if (hit==BTN_OCR) {
                ReleaseCapture();
                bool ok = DoOcr();
                if (ok) {
                    g_saveMsg = Tr(L"✓ OCR 文字已复制到剪贴板", L"✓ OCR text copied to the clipboard");
                } else {
                    if (g_saveMsg.empty())
                        g_saveMsg = Tr(L"✕ OCR 识别失败", L"✕ OCR failed");
                }
                SetTimer(hwnd, kSaveTimer, 2500, nullptr);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            else if (hit==BTN_EXIT) {
                ReleaseCapture(); PostQuitMessage(0); return 0;
            }
            ReleaseCapture();
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }

        // Click inside selection canvas → close popup and begin drawing
        g_popupOpen = false;

        // Commit any current text edit at old position
        if (g_textEdit) {
            if (!g_textBuf.empty()) {
                Annot ta=g_cur; ta.text=g_textBuf;
                g_annots.push_back(ta);
                g_redo.clear();
            }
            g_textBuf.clear(); g_textEdit=false;
        }

        if (g_tool==Tool::Text) {
            g_cur={}; g_cur.type=Tool::Text;
            g_cur.x1=mx; g_cur.y1=my;
            g_cur.color=kPalette[g_colorIdx];
            g_cur.sw=kWidths[g_widthIdx];
            g_textBuf.clear(); g_textEdit=true; g_caretVis=true;
            UpdateImePos(hwnd);
            ReleaseCapture();
            InvalidateRect(hwnd,nullptr,FALSE);
        } else {
            g_cur={}; g_cur.type=g_tool;
            g_cur.x1=g_cur.x2=mx; g_cur.y1=g_cur.y2=my;
            g_cur.color=kPalette[g_colorIdx];
            g_cur.sw=kWidths[g_widthIdx];
            g_cur.filled = (g_tool == Tool::Rect && (GetKeyState(VK_CONTROL) & 0x8000));
            if (g_tool==Tool::Brush) g_cur.pts.push_back({mx,my});
            g_drawing=true;
        }
        return 0;
    }

    // ── Mouse: left button up ──────────────────
    case WM_LBUTTONUP: {
        float mx=(float)GET_X_LPARAM(lp), my=(float)GET_Y_LPARAM(lp);
        ReleaseCapture();

        if (g_resizing) {
            g_resizing = false;
            g_resizeHandle = HandleType::None;
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }

        if (g_state==State::Selecting && g_dragging) {
            g_sx1=mx; g_sy1=my; g_dragging=false;
            D2D1_RECT_F s=SelRectF();
            if ((s.right-s.left)>kMinSel && (s.bottom-s.top)>kMinSel) {
                g_hasSel=true; g_state=State::Annotating;
            }
            InvalidateRect(hwnd,nullptr,FALSE);
        } else if (g_state==State::Annotating && g_drawing) {
            if (g_tool==Tool::Brush) g_cur.pts.push_back({mx,my});
            else {
                g_cur.x2=mx; g_cur.y2=my;
                if (g_tool==Tool::Line && (GetKeyState(VK_CONTROL)&0x8000))
                    ConstrainLine45(g_cur.x1, g_cur.y1, g_cur.x2, g_cur.y2);
                else if (g_tool==Tool::Ellipse && (GetKeyState(VK_CONTROL)&0x8000))
                    ConstrainToCircle(g_cur.x1, g_cur.y1, g_cur.x2, g_cur.y2);
            }
            // Discard trivially small strokes
            bool trivial = fabs2(g_cur.x2-g_cur.x1)<2.f &&
                           fabs2(g_cur.y2-g_cur.y1)<2.f &&
                           g_cur.pts.size()<3;
            if (!trivial) {
                g_annots.push_back(g_cur);
                g_redo.clear();
            }
            g_cur={}; g_drawing=false;
            InvalidateRect(hwnd,nullptr,FALSE);
        }
        return 0;
    }

    // ── Mouse: double-click to confirm ─────────
    // Only trigger when the double-click lands inside the selection canvas.
    // Without this check, two rapid clicks on a toolbar button (undo, etc.)
    // produce a WM_LBUTTONDBLCLK that exits the app unintentionally.
    case WM_LBUTTONDBLCLK: {
        float mx=(float)GET_X_LPARAM(lp), my=(float)GET_Y_LPARAM(lp);
        if (g_state==State::Annotating && g_hasSel && !g_textEdit) {
            TbLayout tb = CalcToolbar();
            bool onPanel = (HitTest(tb, mx, my) != -1);
            if (!onPanel && g_popupOpen)
                onPanel = (HitTestPopup(CalcPopup(tb), mx, my) != -1);
            if (!onPanel) {
                CopyToClipboard(); PostQuitMessage(0);
            }
        }
        return 0;
    }

    // ── Mouse: right button cancels ────────────
    case WM_RBUTTONDOWN:
        g_popupOpen = false;
        if (g_drawing) {
            g_drawing=false; g_cur={};
        } else if (g_textEdit) {
            g_textBuf.clear(); g_textEdit=false;
        } else if (g_state==State::Annotating) {
            g_state=State::Selecting;
            g_annots.clear(); g_redo.clear(); g_hasSel=false;
        } else {
            PostQuitMessage(0); return 0;
        }
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;

    // ── Keyboard: character input ───────────────
    case WM_CHAR: {
        if (!g_textEdit) break;
        wchar_t ch = (wchar_t)wp;
        if (ch==0x08) {                     // Backspace
            if (!g_textBuf.empty()) g_textBuf.pop_back();
        } else if (ch==0x0D) {              // Enter → commit
            if (!g_textBuf.empty()) {
                Annot ta=g_cur; ta.text=g_textBuf;
                g_annots.push_back(ta);
                g_redo.clear();
            }
            g_textBuf.clear(); g_textEdit=false;
        } else if (ch>=0x20) {
            g_textBuf += ch;
        }
        g_caretVis=true;
        if (g_textEdit) UpdateImePos(hwnd);   // keep IME window at actual caret position
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }

    // ── Keyboard: hotkeys ──────────────────────
    case WM_KEYDOWN: {
        // Any key closes the popup
        g_popupOpen = false;

        switch (wp) {
        case VK_ESCAPE:
            if (g_textEdit) {
                g_textBuf.clear(); g_textEdit=false;
            } else if (g_drawing) {
                g_drawing=false; g_cur={};
            } else if (g_state==State::Annotating) {
                g_state=State::Selecting;
                g_annots.clear(); g_redo.clear(); g_hasSel=false;
            } else {
                PostQuitMessage(0); return 0;
            }
            InvalidateRect(hwnd,nullptr,FALSE);
            break;

        case VK_RETURN:
            if (!g_textEdit && g_state==State::Annotating && g_hasSel) {
                CopyToClipboard(); PostQuitMessage(0);
            }
            break;

        case 'Z':
            if ((GetKeyState(VK_CONTROL)&0x8000) && !g_textEdit) {
                if (!g_annots.empty()) {
                    g_redo.push_back(g_annots.back());
                    g_annots.pop_back();
                    InvalidateRect(hwnd,nullptr,FALSE);
                }
            }
            break;

        case 'Y':
            if ((GetKeyState(VK_CONTROL)&0x8000) && !g_textEdit) {
                if (!g_redo.empty()) {
                    g_annots.push_back(g_redo.back());
                    g_redo.pop_back();
                    InvalidateRect(hwnd,nullptr,FALSE);
                }
            }
            break;

        // Tool hotkeys (only when annotating and not typing)
        case 'R': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Rect;    break;
        case 'A': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Arrow;  break;
        case 'T': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Text;   break;
        case 'B': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Brush;  break;
        case 'L': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Line;   break;
        case 'O': if (!g_textEdit && g_state==State::Annotating) g_tool=Tool::Ellipse; break;
        }
        InvalidateRect(hwnd,nullptr,FALSE);
        return 0;
    }

    // ── IME: keep composition window at text anchor ────
    case WM_IME_STARTCOMPOSITION:
        if (g_textEdit) UpdateImePos(hwnd);
        return DefWindowProc(hwnd, msg, wp, lp);

    case WM_IME_COMPOSITION:
        if (g_textEdit && (lp & GCS_RESULTSTR)) {
            HIMC himc = ImmGetContext(hwnd);
            if (himc) {
                std::wstring result = ReadImeString(himc, GCS_RESULTSTR);
                if (!result.empty()) {
                    g_textBuf += result;
                    g_caretVis = true;
                    UpdateImePos(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                ImmReleaseContext(hwnd, himc);
            }
            return 0;
        }
        break;

    // ── Cursor shape ───────────────────────────
    case WM_SETCURSOR: {
        if (g_textEdit) {

            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            float mx = (float)pt.x, my = (float)pt.y;
            TbLayout tb = CalcToolbar();
            int ff = HitTest(tb, mx, my);
            if ( ff == -1)
            {
                SetCursor(LoadCursor(nullptr, IDC_IBEAM));
            }
            else
            {
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            }
        } else if (g_resizing) {
            LPWSTR cursorID = IDC_ARROW;
            switch (g_resizeHandle) {
            case HandleType::Left:
            case HandleType::Right:
                cursorID = IDC_SIZEWE;
                break;
            case HandleType::Top:
            case HandleType::Bottom:
                cursorID = IDC_SIZENS;
                break;
            case HandleType::TopLeft:
            case HandleType::BottomRight:
                cursorID = IDC_SIZENWSE;
                break;
            case HandleType::TopRight:
            case HandleType::BottomLeft:
                cursorID = IDC_SIZENESW;
                break;
            default:
                break;
            }
            SetCursor(LoadCursor(nullptr, cursorID));
        } else if (g_state == State::Annotating) {
            // Arrow cursor when hovering over toolbar or popup panel
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            float mx = (float)pt.x, my = (float)pt.y;
            TbLayout tb = CalcToolbar();
            bool onPanel = (HitTest(tb, mx, my) != -1);
            if (!onPanel && g_popupOpen)
                onPanel = (HitTestPopup(CalcPopup(tb), mx, my) != -1);
            if (onPanel) {
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            } else {
                D2D1_RECT_F sel = SelRectF();
                HandleType h = HitTestHandle(mx, my, sel);
                if (h != HandleType::None) {
                    LPWSTR cursorID = IDC_ARROW;
                    switch (h) {
                    case HandleType::Left:
                    case HandleType::Right:
                        cursorID = IDC_SIZEWE;
                        break;
                    case HandleType::Top:
                    case HandleType::Bottom:
                        cursorID = IDC_SIZENS;
                        break;
                    case HandleType::TopLeft:
                    case HandleType::BottomRight:
                        cursorID = IDC_SIZENWSE;
                        break;
                    case HandleType::TopRight:
                    case HandleType::BottomLeft:
                        cursorID = IDC_SIZENESW;
                        break;
                    default:
                        break;
                    }
                    SetCursor(LoadCursor(nullptr, cursorID));
                } else if (g_tool == Tool::Brush) {
                    SetCursor(g_hCursorPencil ? g_hCursorPencil : LoadCursor(nullptr, IDC_CROSS));
                } else {
                    SetCursor(LoadCursor(nullptr, IDC_CROSS));
                }
            }
        } else if (g_state == State::Selecting || g_drawing) {
            SetCursor(LoadCursor(nullptr, IDC_CROSS));
        } else {
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        }
        return TRUE;
    }

    // ── Cleanup ────────────────────────────────
    case WM_DESTROY:
        KillTimer(hwnd, kBlinkTimer);
        KillTimer(hwnd, kSaveTimer);
        DiscardDeviceResources();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

// ─────────────────────────────────────────────
// Entry Point
// ─────────────────────────────────────────────
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    g_hInst = hInst;

    // Single-instance mutex
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Global\\PrettyScreenShot_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(hMutex);
        return -1;
    }

    // DPI awareness — must be the very first UI call
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // COM for WIC
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    // Every string the overlay draws depends on it. After CoInitializeEx: the setting file
    // lives under the roaming AppData folder, resolved through the shell.
    InitUiLanguage();

    // Capture the screen BEFORE the overlay window is shown
    if (!CaptureMonitor()) {
        CloseHandle(hMutex);
        CoUninitialize(); return 1;
    }

    // Create D2D, DWrite, WIC factories (device-independent, long-lived)
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2dFac);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&g_dwFac));
    CoCreateInstance(CLSID_WICImagingFactory, nullptr,CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wicFac));

    // Determine overlay window placement (same monitor as capture)
    POINT cur; GetCursorPos(&cur);
    HMONITOR hMon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {}; mi.cbSize = sizeof(mi);
    GetMonitorInfo(hMon, &mi);
    RECT& mr = mi.rcMonitor;

    // Build custom cursors
    g_hCursorPencil = CreatePencilCursor();

    // Register window class (CS_DBLCLKS enables WM_LBUTTONDBLCLK)
    WNDCLASSEX wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(nullptr, IDC_CROSS);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = kWndClass;
    RegisterClassEx(&wc);

    // Create full-screen topmost popup — no borders, no title bar
    g_hwnd = CreateWindowEx(
        WS_EX_TOPMOST,
        kWndClass, L"",
        WS_POPUP,
        mr.left, mr.top,
        mr.right-mr.left, mr.bottom-mr.top,
        nullptr, nullptr, hInst, nullptr);

    if (!g_hwnd) { CloseHandle(hMutex); CoUninitialize(); return 1; }

    ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
    SetFocus(g_hwnd);

    // Message loop
    MSG msg = {};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    // Cleanup
    if (g_hwnd && IsWindow(g_hwnd)) DestroyWindow(g_hwnd);
    DiscardDeviceResources();
    SR(g_d2dFac); SR(g_dwFac); SR(g_wicFac);
    if (g_hBmp) { DeleteObject(g_hBmp); g_hBmp=nullptr; }
    if (g_hCursorPencil) { DestroyCursor(g_hCursorPencil); g_hCursorPencil=nullptr; }
    CoUninitialize();
    CloseHandle(hMutex);

    return (int)msg.wParam;
}
