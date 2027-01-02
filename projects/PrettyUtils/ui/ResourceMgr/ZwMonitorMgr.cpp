#include "stdafx.h"
#include "ZwMonitorMgr.h"
#include <ShellScalingApi.h>

const wchar_t*  Prop_Monitor = LR"(ZwProp_Monitor)";
ZwMonitorMgr::ZwMonitorMgr()
{
}

ZwMonitorMgr::~ZwMonitorMgr() 
{
  for (auto &it : _monitors) {
    SAFE_DELETE(it.second);
  }
}

int ZwMonitorMgr::GetScaleFactor(HWND window)
{
  auto p = ZwGetMonitorInfo(window);
  if (nullptr != p) {
    return p->GetScaleFactor();
  }

  return 100;
}

ZwMonitor *ZwMonitorMgr::ZwGetMonitorInfo(HWND window)
{
  if (nullptr == window) {
    return nullptr;
  }

  HMONITOR hMonitor = (HMONITOR)::GetProp(window, Prop_Monitor);
  if (nullptr == hMonitor) {
    hMonitor = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
    if (nullptr != hMonitor) {
      ::SetProp(window, Prop_Monitor, hMonitor);
    }
  }

  if (nullptr != hMonitor) {
    auto it2 = _monitors.find(hMonitor);
    if (it2 != _monitors.end()) {
      return it2->second;
    } else {
      ZwMonitor *p = new ZwMonitor;
      if (nullptr != p) {
        MONITORINFOEX mi;
        mi.cbSize = sizeof(mi);
        ::GetMonitorInfo(hMonitor, &mi);
        p->SetMonitorInfo(mi);
        UINT dpix = 96, dpiy = 96;
        if (SUCCEEDED(::GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpix, &dpiy))) {
          p->SetScaleFactor(dpiy * 100 / 96);
        }
        _monitors.insert(std::make_pair(hMonitor, p));
        return p;
      }
    }
  }
  return nullptr;
}

bool ZwMonitorMgr::IsWindowAllInScreen(HWND window,const RECT &rc)
{
  auto p = ZwGetMonitorInfo(window);
  if (nullptr != p) {
    const MONITORINFOEX *mi = p->GetMonitorInfo();
    if (nullptr != mi)
    {
      ZwRect monitor = mi->rcWork;
      ZwRect rcWin = rc;
      if (rcWin.IsRectEmpty())
      {
        GetWindowRect(window, &rcWin);
      }
      return monitor.PtInRect(*(LPPOINT)(&rcWin.left)) && monitor.PtInRect(*(LPPOINT)(&rcWin.right));
    }
  }

  return false;
}


static BOOL CALLBACK EnumDesktopWinProc(HWND hwnd, LPARAM lParam)
{
  HMONITOR hMonitor = (HMONITOR)::GetProp(hwnd, Prop_Monitor);
  if (nullptr != hMonitor) {
    ::SetProp(hwnd, Prop_Monitor, (HMONITOR)lParam);
    SendMessage(hwnd, ZwBaseWndMsg_DpiChange, 0, 0);
  }
  return TRUE;
}

void ZwMonitorMgr::OnDpiChange(HWND topLevelWindow,int newDPI) 
{
  HMONITOR hMonitor = MonitorFromWindow(topLevelWindow, MONITOR_DEFAULTTONULL);
  if (nullptr != hMonitor) {
   ::SetProp(topLevelWindow, Prop_Monitor, hMonitor);
   EnumChildWindows(topLevelWindow, EnumDesktopWinProc, (LPARAM)hMonitor);
  }

  
}
