#include "pch.h"
#include <fstream>

HMODULE g_resModule = nullptr;

bool PrettyRes_GetRes(int resId, const std::wstring resType, void*& resBuffer, int& resSize)
{
  if (nullptr == g_resModule)
  {
    return false;
  }

  HRSRC hRes = FindResource(g_resModule, MAKEINTRESOURCE(resId), resType.c_str());
  if (hRes == NULL)
  {
    return false;
  }

  HGLOBAL hGlobal = LoadResource(g_resModule, hRes);
  if (hGlobal == NULL)
  {
    return false;
  }
  resBuffer = LockResource(hGlobal);
  resSize = SizeofResource(g_resModule, hRes);

  return true;
}

bool ExtractRes_ExtractRes(int resId, const std::wstring resType,const std::wstring &savePath)
{
  int resSize   = 0;
  void *resData = nullptr;
  if (!PrettyRes_GetRes(resId, resType, resData, resSize))
    return false;

  std::ofstream outFile(savePath, std::ios::binary);
  if (!outFile)
    return false;

  outFile.write(static_cast<const char *>(resData), resSize);
  outFile.close();

  return true;
}

bool PrettyRes_InstallFont(int fontResId)
{
  int resSize = 0;
  void* resData = nullptr;
  if (PrettyRes_GetRes(fontResId, _T("TTF"), resData, resSize))
  {
    DWORD dwFonts = 0;
    AddFontMemResourceEx(
      resData,          // font resource  
      resSize,          // number of bytes in font resource   
      NULL,           // Reserved. Must be 0.  
      &dwFonts);      // number of fonts installed  

    return dwFonts > 0;
  }
  return false;
}