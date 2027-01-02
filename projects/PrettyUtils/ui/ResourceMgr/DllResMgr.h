#pragma once

class PRETTYTEXT_CLASS DllResMgr
{
public:
  DllResMgr();
  ~DllResMgr();
  bool GetRes(int resId, const std::wstring resType, PrettyBuffer& buffer);
private:
  void LoadResDll();
private:
  HMODULE _resModule = nullptr;
};