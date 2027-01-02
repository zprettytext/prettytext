#pragma once


class PRETTYTEXT_CLASS ZwResourceContainer
{
public:
  ~ZwResourceContainer();
  void *GetResource(int id);

  static std::string GetStringResourceId(int resourceId);
  bool AddNullResource(int id);
  HGDIOBJ AddGdiResource(int id, HGDIOBJ gdiObject);
  ZwResourceTypeGDIFont* AddGdiFont(const std::wstring& fontName,int id);
  ZwResourceTypeGDIFont* GetGdiFont(int id) { return (ZwResourceTypeGDIFont*)GetResource(id); }
  HBRUSH AddGdiBrush(int id, unsigned color);
  bool AddGdiplusBitmapResource(int id, Gdiplus::Bitmap* bitmap);

  Gdiplus::Bitmap* GetGdiplusBitmap(int id){ return (Gdiplus::Bitmap *)GetResource(id);}
  HBRUSH GetGdiBrush(int id) { return (HBRUSH)GetResource(id); }
private:
  void* AddResource(int id, ZwResourceType *resource,bool checkNull = true);

private:
  std::map<int, ZwResourceType*> _resouces;
};

