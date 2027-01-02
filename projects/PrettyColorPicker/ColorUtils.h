#pragma once
#include <windows.h>
#include <string>
#include <d2d1.h>

class ColorUtils {
public:
    // ── Existing display helpers (used by the magnifier overlay) ─────────────
    static std::wstring ColorToHex(COLORREF color);   // "#FF5733"
    static std::wstring ColorToRGB(COLORREF color);   // "RGB: 255, 87, 51"
    static D2D1::ColorF ColorRefToD2DColor(COLORREF color, float alpha = 1.0f);
    static void         GetRGBComponents(COLORREF color, BYTE& r, BYTE& g, BYTE& b);

    // ── Format panel copy strings ─────────────────────────────────────────────
    static std::wstring FmtHex(COLORREF color);       // #FF5733
    static std::wstring FmtRGB(COLORREF color);       // rgb(255, 87, 51)
    static std::wstring FmtRGBA(COLORREF color);      // rgba(255, 87, 51, 1.0)
    static std::wstring FmtHSL(COLORREF color);       // hsl(9, 100%, 60%)
    static std::wstring FmtHSV(COLORREF color);       // hsv(9, 80%, 100%)
    static std::wstring FmtINT(COLORREF color);       // 255, 87, 51
    static std::wstring Fmt0xHex(COLORREF color);     // 0xFF5733
};
