#pragma once

class PRETTYTEXT_CLASS ZwDpiMgr
{
public:
  ZwDpiMgr();
  ~ZwDpiMgr();
public:
	static UINT GetSystemDPI();
	static UINT GetMonitorDPI(HMONITOR hMonitor);
	static UINT GetMainMonitorDPI();
	//static UINT GetDPIFromRegistry();
	bool IsAdaptDPI();
	bool SetAdaptDPI();
	//void SetScaleByCurrentSysDpi();
	/*void SetScaleByWindow(HWND window);*/
	int GetScale();
	int GetCurrentDpi();
	void SetScale(UINT uDPI);
	int ScaleInt(int iValue);
	void ScaleSize(SIZE &size);
	void ScaleSize(ZwSize &size);
	void ScalePoint(POINT &point);
	void ScalePoint(ZwPoint &point);
	void ScaleRect(RECT &rect);
	void ScaleRect(ZwRect &rect);
private:
	int		m_nScaleFactor = 100;
	bool	m_bAdaptDPI;
};