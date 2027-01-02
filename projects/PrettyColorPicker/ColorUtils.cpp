#include "ColorUtils.h"
#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>

// ── Internal helpers ──────────────────────────────────────────────────────────

static void RGBtoHSL(BYTE r, BYTE g, BYTE b, int& hDeg, int& sPct, int& lPct) {
    float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
    float cmax = (std::max)({rf, gf, bf});
    float cmin = (std::min)({rf, gf, bf});
    float delta = cmax - cmin;

    float L = (cmax + cmin) / 2.0f;
    float S = (delta < 1e-6f) ? 0.0f
            : delta / (1.0f - fabsf(2.0f * L - 1.0f));

    float H = 0.0f;
    if (delta > 1e-6f) {
        if (cmax == rf)       H = 60.0f * fmodf((gf - bf) / delta, 6.0f);
        else if (cmax == gf)  H = 60.0f * ((bf - rf) / delta + 2.0f);
        else                  H = 60.0f * ((rf - gf) / delta + 4.0f);
    }
    if (H < 0.0f) H += 360.0f;

    hDeg = (int)roundf(H);
    sPct = (int)roundf(S * 100.0f);
    lPct = (int)roundf(L * 100.0f);
}

static void RGBtoHSV(BYTE r, BYTE g, BYTE b, int& hDeg, int& sPct, int& vPct) {
    float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
    float cmax = (std::max)({rf, gf, bf});
    float cmin = (std::min)({rf, gf, bf});
    float delta = cmax - cmin;

    vPct = (int)roundf(cmax * 100.0f);
    sPct = (cmax < 1e-6f) ? 0 : (int)roundf(delta / cmax * 100.0f);

    float H = 0.0f;
    if (delta > 1e-6f) {
        if (cmax == rf)       H = 60.0f * fmodf((gf - bf) / delta, 6.0f);
        else if (cmax == gf)  H = 60.0f * ((bf - rf) / delta + 2.0f);
        else                  H = 60.0f * ((rf - gf) / delta + 4.0f);
    }
    if (H < 0.0f) H += 360.0f;
    hDeg = (int)roundf(H);
}

// ── Existing helpers ──────────────────────────────────────────────────────────

std::wstring ColorUtils::ColorToHex(COLORREF color) {
    std::wstringstream ss;
    ss << L"#" << std::uppercase << std::hex << std::setfill(L'0')
       << std::setw(2) << (int)GetRValue(color)
       << std::setw(2) << (int)GetGValue(color)
       << std::setw(2) << (int)GetBValue(color);
    return ss.str();
}

std::wstring ColorUtils::ColorToRGB(COLORREF color) {
    std::wstringstream ss;
    ss << L"RGB: " << (int)GetRValue(color)
       << L", "   << (int)GetGValue(color)
       << L", "   << (int)GetBValue(color);
    return ss.str();
}

D2D1::ColorF ColorUtils::ColorRefToD2DColor(COLORREF color, float alpha) {
    return D2D1::ColorF(GetRValue(color)/255.f, GetGValue(color)/255.f,
                        GetBValue(color)/255.f, alpha);
}

void ColorUtils::GetRGBComponents(COLORREF color, BYTE& r, BYTE& g, BYTE& b) {
    r = GetRValue(color); g = GetGValue(color); b = GetBValue(color);
}

// ── Format panel strings ──────────────────────────────────────────────────────

std::wstring ColorUtils::FmtHex(COLORREF color) {
    return ColorToHex(color);   // reuse: "#FF5733"
}

std::wstring ColorUtils::FmtRGB(COLORREF color) {
    std::wstringstream ss;
    ss << L"rgb(" << (int)GetRValue(color)
       << L", "   << (int)GetGValue(color)
       << L", "   << (int)GetBValue(color) << L")";
    return ss.str();
}

std::wstring ColorUtils::FmtRGBA(COLORREF color) {
    std::wstringstream ss;
    ss << L"rgba(" << (int)GetRValue(color)
       << L", "    << (int)GetGValue(color)
       << L", "    << (int)GetBValue(color)
       << L", 1.0)";
    return ss.str();
}

std::wstring ColorUtils::FmtHSL(COLORREF color) {
    int h, s, l;
    RGBtoHSL(GetRValue(color), GetGValue(color), GetBValue(color), h, s, l);
    std::wstringstream ss;
    ss << L"hsl(" << h << L", " << s << L"%, " << l << L"%)";
    return ss.str();
}

std::wstring ColorUtils::FmtHSV(COLORREF color) {
    int h, s, v;
    RGBtoHSV(GetRValue(color), GetGValue(color), GetBValue(color), h, s, v);
    std::wstringstream ss;
    ss << L"hsv(" << h << L", " << s << L"%, " << v << L"%)";
    return ss.str();
}

std::wstring ColorUtils::FmtINT(COLORREF color) {
    std::wstringstream ss;
    ss << (int)GetRValue(color) << L", "
       << (int)GetGValue(color) << L", "
       << (int)GetBValue(color);
    return ss.str();
}

std::wstring ColorUtils::Fmt0xHex(COLORREF color) {
    std::wstringstream ss;
    ss << L"0x" << std::uppercase << std::hex << std::setfill(L'0')
       << std::setw(2) << (int)GetRValue(color)
       << std::setw(2) << (int)GetGValue(color)
       << std::setw(2) << (int)GetBValue(color);
    return ss.str();
}
