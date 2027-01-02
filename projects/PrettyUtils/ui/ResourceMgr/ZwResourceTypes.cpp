#include "stdafx.h"
#include "ZwResourceTypes.h"

 ZwResourceTypeGDIFont::~ZwResourceTypeGDIFont() 
 {
   for (auto &it:_fontFaces)
   {
     SAFE_DELETE(it.second);
   }
 }

ZwResourceTypeFontFace* ZwResourceTypeGDIFont::GetFontFace(int fontSize,int scale, ZwFontResourceStyle style)
{
  int dpi = MulDiv(scale, 96, 100);
  int fontHeight = MulDiv(fontSize, dpi, 72);
  auto it        = _fontFaces.find(fontHeight + style);
  if (it != _fontFaces.end()) {
    return it->second;
  }

  LOGFONT lf = {0};
  ::GetObject(::GetStockObject(DEFAULT_GUI_FONT), sizeof(LOGFONT), &lf);

  lf.lfHeight = -fontHeight;
  lf.lfWeight = FW_NORMAL;
  if (style & ZWFONT_RESOURCE_STYLE_BOLD)
    lf.lfWeight = FW_BOLD;

  if (style & ZWFONT_RESOURCE_STYLE_UNDERLINE)
    lf.lfUnderline = TRUE;
  if (style & ZWFONT_RESOURCE_STYLE_ITAC)
    lf.lfItalic = TRUE;
  
  lf.lfCharSet = DEFAULT_CHARSET;
  _tcscpy(lf.lfFaceName, _fontName.c_str());

  ZwResourceTypeFontFace* p = nothrow_new ZwResourceTypeFontFace(::CreateFontIndirect(&lf));
  _fontFaces.insert(std::make_pair(fontHeight + style, p));
  return p;
}

ZwResourceTypeFontFace::ZwResourceTypeFontFace(HFONT font)
{
  _font.reset(font);
  TEXTMETRIC tm;
  HDC hDC = GetDC(nullptr);
  ::SelectObject(hDC, font);
  if (GetTextMetricsW(hDC, &tm)) {
    _fontHeightPix     = char(tm.tmHeight + tm.tmExternalLeading);
    _fontLineHeightPix = char(tm.tmHeight + tm.tmDescent);
    _fontWidthPix      = char(tm.tmAveCharWidth);
  }

  ReleaseDC(nullptr, hDC);
}
