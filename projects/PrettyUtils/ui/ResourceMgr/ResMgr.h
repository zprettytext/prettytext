#pragma once

enum  ZwBaseModuleInit_Flags {
  ZwBaseModuleInit_Flags_SetupCBTHook = 1,
}; 
enum ZwButtonState {
  ZwButtonState_Nomal   = 0,
  ZwButtonState_MouseOver,
  ZwButtonState_MouseDown, //ZwButtonState_MouseOver and Mouse click down
  ZwButtonState_Disable,
};
enum class ZwRenderType {
  ZwRenderType_GDI = 1,
  ZwRenderType_Direct2D 
}; 

enum class ZwDirection {
  ZwDirection_UNKNOW,
  ZwDirection_UP,
  ZwDirection_DOWN,
  ZwDirection_LEFT,
  ZwDirection_RIGHT,
}; 

enum ZwBaseWndMsg {
  ZwBaseWndMsg_Start = WM_USER + 8000,
  ZwBaseWndMsg_DelayUpdateRegion, //no use
  ZwBaseWndMsg_DpiChange,
}; 


struct ZwBaseInitConfig
{
  ZwBaseInitConfig(int _initFlags):initFlags(_initFlags){}
  int initFlags = 0;
  ZwRenderType  renderType = ZwRenderType::ZwRenderType_GDI;
};

#define BSI() ResMgr::GetInstance()
//class ZwCBTHook;
class ZwGlobalData;
class ZwThemeMgr;
class ZwDpiMgr;
class ZwMonitorMgr;
class ZwRenderMgr;
class ZwThemeDrawMgr;
class IZwRender;
class DllResMgr;

class PRETTYTEXT_CLASS ResMgr
{
  ZWNO_COPYABLE(ResMgr);
public:
  static ResMgr* GetInstance();
  //ZwCBTHook* GetCBTHook();
  ZwGlobalData *GetGlobalData();
  ZwThemeMgr *GetThemeMgr();
  ZwDpiMgr *GetDpiMgr();
  ZwMonitorMgr *GetMonitorMgr();
  ZwThemeDrawMgr* GetThemeDrawMgr();
  DllResMgr* GetDllResMgr();
  ResMgr();
  ~ResMgr();

  void Init(const ZwBaseInitConfig &paras);
  void UnInit();

private:
  bool isInit_ = false;
  //std::unique_ptr<ZwCBTHook> _cbtHook;
  std::unique_ptr<ZwGlobalData> _globalConfig;
  std::unique_ptr<ZwThemeMgr> _themeMgr;
  std::unique_ptr<ZwDpiMgr> _dpiMgr;
  std::unique_ptr<ZwMonitorMgr> _monitorMgr;
  std::unique_ptr<DllResMgr> _dllResMgr;
  //std::unique_ptr<ZwThemeDrawMgr> _themeDrawMgr;
};

inline ZwGlobalData *ZwBaseGetGlobalData(){return BSI()->GetGlobalData();}
inline ZwThemeMgr *ZwBaseGetThemeMgr(){return BSI()->GetThemeMgr();}
inline ZwDpiMgr *ZwBaseGetDpiMgr(){return BSI()->GetDpiMgr();}
inline ZwMonitorMgr *ZwBaseGetMonitorMgr(){return BSI()->GetMonitorMgr();}
inline DllResMgr* GetDllResMgr() { return BSI()->GetDllResMgr(); }
inline ZwThemeDrawMgr *ZwBaseThemeDrawMgr(){return BSI()->GetThemeDrawMgr();}
