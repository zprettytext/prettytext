#pragma once
#include <GdiPlus.h>
#include "wil/resource.h"

enum ZwFontResourceStyle {
  ZWFONT_RESOURCE_STYLE_DEFAULT   = 0,
  ZWFONT_RESOURCE_STYLE_BOLD      = 1 << 0,
  ZWFONT_RESOURCE_STYLE_UNDERLINE = 1 << 1,
  ZWFONT_RESOURCE_STYLE_ITAC      = 1 << 2
}; 

enum ZwFontResourceType {
  ZwFontResourceType_Default = 0,
  ZwFontResourceType_GDI,
  ZwFontResourceType_GDI_Brush,
  ZwFontResourceType_GDI_Font,
  ZwFontResourceType_GdiplusBitmap,
}; 

enum ZwFontResourceAttri {
  ZwFontResourceAttri_Default    = 0,
  ZwFontResourceAttri_DPI_Depend = 1 << 0,
}; 

class PRETTYTEXT_CLASS ZwResourceType
{
public:
  virtual ~ZwResourceType() {}
  virtual void* GetResource() = 0;

  int GetType() { return _type; }
protected:
  int _attri = 0;
  int _type  = 0;
};

class PRETTYTEXT_CLASS ZwResourceTypeGDI:public ZwResourceType
{
public:
  ZwResourceTypeGDI()
  {
    _attri |= ZwFontResourceAttri_DPI_Depend;
  }

  ZwResourceTypeGDI(HGDIOBJ gdiObj) 
  { 
    _gdiObject.reset(gdiObj);
    _type = ZwFontResourceType_GDI;
    _attri |= ZwFontResourceAttri_DPI_Depend;
  }

  bool CreateSolidBrush(unsigned color)
  {
    _gdiObject.reset((HGDIOBJ)::CreateSolidBrush(color));
    _type = ZwFontResourceType_GDI_Brush;
    return _gdiObject.is_valid();
  }
  
  void *GetResource() override { return _gdiObject.get(); }

private:
  wil::unique_hgdiobj _gdiObject;
};

class PRETTYTEXT_CLASS ZwResourceTypeFontFace
{
public:
  ZwResourceTypeFontFace(HFONT font);
  int GetFontHeight() { return _fontHeightPix; }
  int GetFontWidth() { return _fontWidthPix; }
  int GetFontLineHeight() { return _fontHeightPix; }
  operator HFONT() const { return _font.get(); }
private:
  wil::unique_hfont _font;
  char _fontHeightPix     = 0;
  char _fontWidthPix      = 0;
  char _fontLineHeightPix = 0;
};

class PRETTYTEXT_CLASS ZwResourceTypeGDIFont : public ZwResourceType
{
public:
  ZwResourceTypeGDIFont(const std::wstring &fontName)
  {
    _fontName = fontName;
    _type = ZwFontResourceType_GDI_Font;
  }
  ~ZwResourceTypeGDIFont();

  ZwResourceTypeFontFace* GetFontFace(int fontSize,int dpi, ZwFontResourceStyle style);
  void *GetResource() override { return this; }

private:
  std::wstring _fontName;
  std::map<int, ZwResourceTypeFontFace*> _fontFaces;
};

class PRETTYTEXT_CLASS ZwResourceTypeGdiplusBitmap : public ZwResourceType
{
public:
  ZwResourceTypeGdiplusBitmap() = default;
   ~ZwResourceTypeGdiplusBitmap()
   {
     SAFE_DELETE(_bitmap);
   }
  ZwResourceTypeGdiplusBitmap(Gdiplus::Bitmap* bitmap) {_type = ZwFontResourceType_GdiplusBitmap; _bitmap = bitmap; }
  void *GetResource() override { return _bitmap; }

private:
  Gdiplus::Bitmap* _bitmap = nullptr;
};


