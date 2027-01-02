#include "stdafx.h"
#include "ZwDpiMgr.h"
#include <shellscalingapi.h>
#include <versionhelpers.h>

ZwDpiMgr::ZwDpiMgr()
{
	m_nScaleFactor = 100;
	m_bAdaptDPI = false;
}

 ZwDpiMgr::~ZwDpiMgr()
 {
 }

UINT ZwDpiMgr::GetSystemDPI()
{
	UINT dpi = 96;
	if (IsWindows8OrGreater()) {
		dpi = GetDpiForSystem();
	}
	else {
		HDC desktopDc = GetDC(NULL);
		dpi = (UINT)GetDeviceCaps(desktopDc, LOGPIXELSX);
		ReleaseDC(0, desktopDc);
	}

	return dpi;
}

UINT ZwDpiMgr::GetMonitorDPI(HMONITOR hMonitor)
{
	UINT dpix = 96, dpiy = 96;
	if (IsWindows8OrGreater()) {
		if (S_OK != GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpix, &dpiy)) {
			dpix = 96;
		}
	}
	else {
		HDC desktopDc = GetDC(NULL);
		dpix = (UINT)GetDeviceCaps(desktopDc, LOGPIXELSX);
		ReleaseDC(0, desktopDc);
	}

	return dpix;
}

UINT ZwDpiMgr::GetMainMonitorDPI()
{
	POINT pt = { 1, 1 };
	HMONITOR hMonitor;
	hMonitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);

	return GetMonitorDPI(hMonitor);
}

//UINT ZwDpiMgr::GetDPIFromRegistry()
//{
//	int dpi_value = 96;
//	HKEY hKEY;
//	long ret = 0;
//	ret = ::RegOpenKeyEx(HKEY_CURRENT_USER, L"CONTROL PANEL\\DESKTOP\\WINDOWMETRICS", 0, KEY_ALL_ACCESS, &hKEY);
//	if (ret != ERROR_SUCCESS)
//	{
//		::RegCloseKey(hKEY);
//	}
//	else
//	{
//		DWORD data_size = 4;
//		int data;
//		DWORD type = REG_DWORD;
//		ret = ::RegQueryValueEx(hKEY, L"AppliedDPI", NULL, &type, (LPBYTE)&data, &data_size);
//		if (ret != ERROR_SUCCESS)
//		{
//			::RegCloseKey(hKEY);
//		}
//		else
//		{
//			if (data > 0)
//			{
//				dpi_value = data;
//			}
//			::RegCloseKey(hKEY);
//		}
//	}
//
//	return dpi_value;
//}

bool ZwDpiMgr::IsAdaptDPI()
{
  /*if (m_bAdaptDPI)
    return true;
  if(IsWindowsVistaOrGreater()) {
    PROCESS_DPI_AWARENESS awareness = PROCESS_DPI_UNAWARE;
    bool bAware = false;
    const DWORD pid                 = getParentProcessId();
    if (pid) {
      HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);


    if (GetProcessDpiAwareness(awareness)) {
      m_bAdaptDPI = awareness != PROCESS_DPI_UNAWARE;
    }
    else if (IsProcessDPIAwareWrapper(bAware)) {
      m_bAdaptDPI = bAware;
    }
    else{
      m_bAdaptDPI = false;
    }
  }*/
  return m_bAdaptDPI;
}

bool ZwDpiMgr::SetAdaptDPI()
{
	if (m_bAdaptDPI)
		return true;
	
	m_bAdaptDPI = false;
	if(IsWindowsVistaOrGreater()) {
		if (S_OK == SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE)) {
			m_bAdaptDPI = true;
		}
	}

	return m_bAdaptDPI;
}

//void ZwDpiMgr::SetScaleByCurrentSysDpi()
//{
//  HDC hdc    = GetDC(nullptr);
//  int DpiX   = GetDeviceCaps(hdc, LOGPIXELSX);
//  SetScale(DpiX);
//  ReleaseDC(nullptr, hdc);
//
//}

//void ZwDpiMgr::SetScaleByWindow(HWND window)
//{
//  int DpiX   = GetDpiForWindow(window);
//  SetScale(DpiX);
//}

int ZwDpiMgr::GetScale()
{
	return m_nScaleFactor;
}

int ZwDpiMgr::GetCurrentDpi()
{
  return MulDiv(m_nScaleFactor, 96, 100);
}

void ZwDpiMgr::SetScale(UINT uDPI)
{
  /*if (m_bAdaptDPI)*/ {
    m_nScaleFactor = MulDiv(uDPI, 100, 96);
  }
}

int ZwDpiMgr::ScaleInt(int iValue)
{
	if (m_nScaleFactor == 100)
		return iValue;

	return MulDiv(iValue, m_nScaleFactor, 100);
}

void ZwDpiMgr::ScaleSize(SIZE &size)
{
	if (m_nScaleFactor == 100)
		return;

	size.cx = MulDiv(size.cx, m_nScaleFactor, 100);
	size.cy = MulDiv(size.cy, m_nScaleFactor, 100);
}

void ZwDpiMgr::ScaleSize(ZwSize &size)
{
	if (m_nScaleFactor == 100)
		return;

	size.cx = MulDiv(size.cx, m_nScaleFactor, 100);
	size.cy = MulDiv(size.cy, m_nScaleFactor, 100);
}

void ZwDpiMgr::ScalePoint(POINT &point)
{
	if (m_nScaleFactor == 100)
		return;

	point.x = MulDiv(point.x, m_nScaleFactor, 100);
	point.y = MulDiv(point.y, m_nScaleFactor, 100);
}


void ZwDpiMgr::ScalePoint(ZwPoint &point)
{
	if (m_nScaleFactor == 100)
		return;

	point.x = MulDiv(point.x, m_nScaleFactor, 100);
	point.y = MulDiv(point.y, m_nScaleFactor, 100);
}

void ZwDpiMgr::ScaleRect(RECT &rect)
{
	if (m_nScaleFactor == 100)
		return;

	int width = MulDiv(rect.right - rect.left, m_nScaleFactor, 100);
	int height = MulDiv(rect.bottom - rect.top, m_nScaleFactor, 100);
	rect.left = MulDiv(rect.left, m_nScaleFactor, 100);
	rect.top = MulDiv(rect.top, m_nScaleFactor, 100);
	rect.right = rect.left + width;
	rect.bottom = rect.top + height;
}

void ZwDpiMgr::ScaleRect(ZwRect &rect)
{
	if (m_nScaleFactor == 100)
		return;

	int width = MulDiv(rect.right - rect.left, m_nScaleFactor, 100);
	int height = MulDiv(rect.bottom - rect.top, m_nScaleFactor, 100);
	rect.left = MulDiv(rect.left, m_nScaleFactor, 100);
	rect.top = MulDiv(rect.top, m_nScaleFactor, 100);
	rect.right = rect.left + width;
	rect.bottom = rect.top + height;
}