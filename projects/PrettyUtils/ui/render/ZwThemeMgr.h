#pragma once
enum ZwThemeFontSize {
  ZwThemeFontSize_Small = 8,
  ZwThemeFontSize_Nomal = 10,
  ZwThemeFontSize_Big   = 12,
  ZwThemeFontSize_IcoFont=12,
}; 

enum ZwThemeResourceType {
  ZwThemeResourceType_GdiSmallFont,
  ZwThemeResourceType_GdiNomalFont,
  ZwThemeResourceType_GdiBigFont,
  ZwThemeResourceType_GdiIcoFont,
  ZwThemeResourceType_GdiIcoFont_MoreBig,
  ZwThemeResourceType_GdiClientBackgroundBrush,
  ZwThemeResourceType_GdiHighlightBrush,

  ZwThemeResourceType_GdiScrollbarBrush,
  ZwThemeResourceType_GdiScrollbarMouseOverBrush,
  ZwThemeResourceType_GdiScrollbarMouseDownBrush,

  ZwThemeResourceType_GdISrollBarBackBrush,
  ZwThemeResourceType_GdiNCBackHighlightBrush,
  ZwThemeResourceType_GdiNCButtonDownBrush,
  ZwThemeResourceType_Max = 65536
}; 

class PRETTYTEXT_CLASS ZwThemeMgr:public ZwResourceContainer
{
public:
  ZwThemeMgr();
  ~ZwThemeMgr();

public:
  HBRUSH GetThemeResourceGdiBrush(ZwThemeResourceType type);
  ZwResourceTypeFontFace*   GetThemeResourceGdiFont(ZwThemeResourceType type,int scale);

  void Init(bool useDarkMod);
  void EnableDarkModeForNoChildWindow(HWND hWnd);

private:
  ZwResourceTypeFontFace* GetGdiFontFace(int id, const std::wstring& name, int fontSize, int scale);
private:
  //ZwDllHelper _dllHelp;
  //std::unique_ptr<ZwDarkModeHelp> _darkModeHelp;
};