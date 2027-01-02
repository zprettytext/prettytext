#include "stdafx.h"
#include "ZwResourceContainer.h"
#include "PrettyUtils\base\string\digit2str.h"


 ZwResourceContainer::~ZwResourceContainer()
 {
   for (auto it:_resouces)
   {
     SAFE_DELETE(it.second);
   }
   _resouces.clear();
 }

void *ZwResourceContainer::GetResource(int id)
{
  auto it = _resouces.find(id);
  if (it != _resouces.end() && nullptr != it->second)
  {
    return it->second->GetResource();
  }

  return nullptr;
}

//void *ZwResourceContainer::GetResource(int id) 
//{
//  ZwStringA key(ZW_W2UTF(resourceId));
//  return GetResource(key);
//}

std::string ZwResourceContainer::GetStringResourceId(int resourceId) 
{
  ZwStringA resourceIdA;
  resourceIdA.Resize(6);
  fast_int32_to_str(resourceId, resourceIdA.Data(), 6);
  return resourceIdA;
}

void* ZwResourceContainer::AddResource(int id, ZwResourceType *resource,bool checkNull)
{
  if (checkNull && nullptr == resource)
  {
    return nullptr;
  }

  auto it = _resouces.find(id);
  if (it != _resouces.end()) {
    return nullptr;
  }
  _resouces.insert(std::make_pair(id, resource));
  return resource->GetResource();
}

bool ZwResourceContainer::AddNullResource(int id)
{
  return nullptr == AddResource(id,nullptr,false);
}


HGDIOBJ ZwResourceContainer::AddGdiResource(int id, HGDIOBJ gdiObject)
{
   return (HGDIOBJ)AddResource(id, nothrow_new ZwResourceTypeGDI(gdiObject));
}

ZwResourceTypeGDIFont* ZwResourceContainer::AddGdiFont(const std::wstring& fontName,int id)
{
  auto p = nothrow_new ZwResourceTypeGDIFont(fontName);
  if (nullptr != p)
  {
    return (ZwResourceTypeGDIFont*)AddResource(id, p);
  }
  return nullptr;
}

HBRUSH ZwResourceContainer::AddGdiBrush(int id, unsigned color)
{
  auto p = nothrow_new ZwResourceTypeGDI;
  if (nullptr != p && p->CreateSolidBrush(color)) {
    return (HBRUSH)AddResource(id, p);
  }
  return nullptr;
}

bool ZwResourceContainer::AddGdiplusBitmapResource(int id, Gdiplus::Bitmap *bitmap)
{
  return nullptr != AddResource(id, nothrow_new ZwResourceTypeGdiplusBitmap(bitmap));
}

//int ZwResourceContainer::GetFontLineHeight(const std::string &resourceId) 
//{
//  auto it = _resouces.find(resourceId);
//  if (it != _resouces.end() && nullptr != it->second) {
//    if (it->second->GetType() == ZwFontResourceType_GDI_Font) {
//      ZwResourceTypeGDI *p = dynamic_cast<ZwResourceTypeGDI *>(it->second);
//      if (nullptr != p) {
//        return p->GetFontLineHeight();
//      }
//    }
//  }
//
//  return 0;
//}
//
//int ZwResourceContainer::GetFontWidth(const std::string &resourceId)
//{
//  auto it = _resouces.find(resourceId);
//  if (it != _resouces.end() && nullptr != it->second) {
//    if (it->second->GetType() == ZwFontResourceType_GDI_Font) {
//      ZwResourceTypeGDI *p = dynamic_cast<ZwResourceTypeGDI *>(it->second);
//      if (nullptr != p) {
//        return p->GetFontWidth();
//      }
//    }
//  }
//
//  return 0;
//}
//
//int ZwResourceContainer::GetFontHeight(const std::string &resourceId)
//{
//  auto it = _resouces.find(resourceId);
//  if (it != _resouces.end() && nullptr != it->second) {
//    if (it->second->GetType() == ZwFontResourceType_GDI_Font) {
//      ZwResourceTypeGDI *p = dynamic_cast<ZwResourceTypeGDI *>(it->second);
//      if (nullptr != p) {
//        return p->GetFontHeight();
//      }
//    }
//  }
//
//  return 0;
//}

