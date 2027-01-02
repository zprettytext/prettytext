#include "stdafx.h"
#include <appmodel.h>
#include "ZwGlobalData.h"

ZwGlobalData::ZwGlobalData()
{
  _intConfigMap = {
    {ZwGlobalConfigType_ScrollbarWidth, 16},
    {ZwGlobalConfigType_ScrollbarBackColor, RGB(235, 235,235)},
    {ZwGlobalConfigType_ScrollbarThumbWidth, 12},
    {ZwGlobalConfigType_ScrollbarThumbColor, 12},
    {ZwGlobalConfigType_ScrollbarThumbMouseOverColor, 16},
    {ZwGlobalConfigType_ScrollbarThumbMouseDownColor, 16},

    {ZwGlobalConfigType_ScrollButtonWidth, 16},
    {ZwGlobalConfigType_ScrollbarButtonColor, 16},
    {ZwGlobalConfigType_ScrollbarButtonMouseOverColor, 16},
    {ZwGlobalConfigType_ScrollbarButtonMouseDownColor, RGB(0, 0, 0)},
    {ZwGlobalConfigType_IconFolder, RGB(252, 187, 66)},
    {ZwGlobalConfigType_IconFile, RGB(120, 186, 255)},
  };
  _uiTheardId = GetCurrentThreadId();

  UINT32 length = 0;
  _isRunningAsMSIX =  GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE; 
}

int ZwGlobalData::GetIntConfig(int key) 
{
  auto it = _intConfigMap.find(key);
  if (it != _intConfigMap.end())
  {
    return it->second;
  }
  return 0;
}

int ZwGlobalData::GetDpiAdjustConfig(int key,HWND window)
{
  auto it = _intConfigMap.find(key);
  if (it != _intConfigMap.end()) {
    return MulDiv(it->second, ZwBaseGetMonitorMgr()->GetScaleFactor(window), 100);
  }
  return 0;
}

std::string ZwGlobalData::GetStringConfig(int key) 
{
  auto it = _stringConfigMap.find(key);
  if (it != _stringConfigMap.end()) {
    return it->second;
  }
  return std::string();
}

void ZwGlobalData::SetIsAppActive(bool val)
{
  _isAppActive = val;
  if (_isAppActive)
  {
    _lastActiveTick = GetTickCount64();
  }
}

void ZwGlobalData::SetExitClosure(const std::function<void(void)> &exitClosure) 
{
  _exitClosure = exitClosure;
}

void ZwGlobalData::RunExitClosure()
{
  if (_exitClosure)
  {
    _exitClosure();
  }
}

void ZwGlobalData::SetRequestExitClosure(const std::function<void(void)> &requestExitClosure)
{
  _requestExitClosure = requestExitClosure;
}

bool ZwGlobalData::RequestExit()
{
  if (!_requestExitClosure)
  {
    return false;
  }
  _requestExitClosure();
  return true;
}


