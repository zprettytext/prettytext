#pragma  once

class PRETTYTEXT_CLASS ZwMonitor
{
public:
  int  GetScaleFactor() const { return _scaleFactor; }
  void SetScaleFactor(int val) { _scaleFactor = val; }
  const MONITORINFOEX* GetMonitorInfo() const { return &_monitorInfo; }
  void SetMonitorInfo(const MONITORINFOEX &val) { _monitorInfo = val; }
private:
  int _scaleFactor = 100;
  MONITORINFOEX _monitorInfo = {};
};


class PRETTYTEXT_CLASS ZwMonitorMgr
{
public:
  ZwMonitorMgr();
  ~ZwMonitorMgr();
  int GetScaleFactor(HWND window);
  bool IsWindowAllInScreen(HWND window,const RECT &rc);
  void OnDpiChange(HWND topLevelWindow, int newDPI);
private:
  ZwMonitor* ZwGetMonitorInfo(HWND window);
  std::map<HMONITOR, ZwMonitor*> _monitors;
};