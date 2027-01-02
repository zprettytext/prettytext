#include "stdafx.h"
#include "DllResMgr.h"

DllResMgr::DllResMgr()
{

}

DllResMgr::~DllResMgr()
{
  if (_resModule)
  {
     FreeLibrary(_resModule);
  }
  _resModule = nullptr;
}

void DllResMgr::LoadResDll()
{
  std::wstring strFile = GetExePath();
  strFile += L"PrettyRes.dll";
  _resModule = LoadLibrary(strFile.c_str());
}

bool DllResMgr::GetRes(int resId, const std::wstring resType, PrettyBuffer &buffer)
{
  if (nullptr == _resModule)
  {
    return false;
  }

  HRSRC hRes = FindResource(_resModule, MAKEINTRESOURCE(resId), resType.c_str());
  if (hRes == NULL)
  {
    return false;
  }

  HGLOBAL hGlobal = LoadResource(_resModule, hRes);
  if (hGlobal == NULL)
  {
    return false;
  }

  buffer.SetBuffer(LockResource(hGlobal), SizeofResource(_resModule, hRes));
  return true;
}