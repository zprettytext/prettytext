#include "stdafx.h"
#include "ZwThemeMgr.h"

ZwThemeMgr::ZwThemeMgr(){/*_dllHelp(L"uxtheme.dll")*/
  //load normal
}

ZwThemeMgr::~ZwThemeMgr()
{
}

HBRUSH ZwThemeMgr::GetThemeResourceGdiBrush(ZwThemeResourceType type) 
{
  HBRUSH ret = nullptr;
  ret = GetGdiBrush(type);
  if (nullptr != ret) {
    return ret;
  }
  
  switch (type)
  {
  case ZwThemeResourceType_GdiClientBackgroundBrush:
    ret = AddGdiBrush(type,RGB(0xff, 0xff, 0xff));
    break;

  case ZwThemeResourceType_GdiHighlightBrush:
    ret = AddGdiBrush(type, RGB(0xc7, 0xed, 0xcc));
    break;

   case ZwThemeResourceType_GdISrollBarBackBrush:
    ret = AddGdiBrush(type, ZwBaseGetGlobalData()->GetIntConfig(ZwGlobalConfigType_ScrollbarBackColor));
    break;

   case ZwThemeResourceType_GdiNCBackHighlightBrush:
    ret = AddGdiBrush(type, RGB(0xe0, 0xee, 0xe0));
    break;

  
  case ZwThemeResourceType_GdiScrollbarBrush:
     ret = AddGdiBrush(type, RGB(200, 200, 200));
     break;

  case ZwThemeResourceType_GdiScrollbarMouseOverBrush:
    ret = AddGdiBrush(type, RGB(158, 158, 158));
    break;

  case ZwThemeResourceType_GdiScrollbarMouseDownBrush:
    ret = AddGdiBrush(type, RGB(100, 100, 100));
    break;

  default:
    break;
  }

  return ret;
}

ZwResourceTypeFontFace* ZwThemeMgr::GetThemeResourceGdiFont(ZwThemeResourceType type,int scale)
{
  switch (type) {
  case ZwThemeResourceType_GdiSmallFont:
    return GetGdiFontFace(ZwThemeResourceType_GdiSmallFont,L"Segoe UI",ZwThemeFontSize_Small, scale);

  case ZwThemeResourceType_GdiNomalFont:
    return GetGdiFontFace(ZwThemeResourceType_GdiNomalFont,L"Segoe UI",ZwThemeFontSize_Nomal, scale);

  case ZwThemeResourceType_GdiBigFont:
     return GetGdiFontFace(ZwThemeResourceType_GdiBigFont,L"Segoe UI",ZwThemeFontSize_Big, scale);

  case ZwThemeResourceType_GdiIcoFont:
    return GetGdiFontFace(ZwThemeResourceType_GdiIcoFont,L"iconfont",ZwThemeFontSize_IcoFont, scale);

  case ZwThemeResourceType_GdiIcoFont_MoreBig:
    return GetGdiFontFace(ZwThemeResourceType_GdiIcoFont_MoreBig,L"iconfont",ZwThemeFontSize_IcoFont+3, scale);
    break;
  default: break;
  }

  return nullptr;
}

void ZwThemeMgr::Init(bool useDarkMod) 
{
  if (useDarkMod)
  {
   /* _darkModeHelp.reset(new ZwDarkModeHelp);
    if (nullptr != _darkModeHelp)
    {
      _darkModeHelp->InitDarkMode();
    }*/
  }
}

void ZwThemeMgr::EnableDarkModeForNoChildWindow(HWND hWnd)
{
  /*if (nullptr != _darkModeHelp) {
    _darkModeHelp->AllowDarkModeForWindow(hWnd, true);
  }*/
}

ZwResourceTypeFontFace *ZwThemeMgr::GetGdiFontFace(int id, const std::wstring &name,int fontSize, int scale)
{
  ZwResourceTypeFontFace* ret = nullptr;
  auto font = GetGdiFont(id);
  if (nullptr == font) {
    font = AddGdiFont(name, id);
  }
  if (nullptr != font) {
    ret = font->GetFontFace(fontSize, scale,ZWFONT_RESOURCE_STYLE_DEFAULT);
  }
  return ret;
}

