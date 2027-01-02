#include "stdafx.h"
//#include "PrettyUtils\ui\hook\ZwCBTHook.h"
//#include "PrettyUtils\ui\control\hookscroll\ZwHookScrollBar.h"

ResMgr *ResMgr::GetInstance()
{
  //return base::Singleton<ZwDpiMgr>::get();
  static ResMgr baseModule;
  return &baseModule;
}

//ZwCBTHook *ResMgr::GetCBTHook() 
//{
//  if (!isInit_)
//  {
//    return nullptr;
//  }
//  if (nullptr == _cbtHook)
//  {
//    _cbtHook.reset(nothrow_new ZwCBTHook);
//  }
//
//  return _cbtHook.get();
//}

ZwGlobalData *ResMgr::GetGlobalData()
{
  if (nullptr == _globalConfig) {
    _globalConfig.reset(nothrow_new ZwGlobalData);
  }

  return _globalConfig.get();
}

ZwThemeMgr *ResMgr::GetThemeMgr() 
{
  if (!isInit_) {
    return nullptr;
  }
  if (nullptr == _themeMgr) {
    _themeMgr.reset(nothrow_new ZwThemeMgr);
  }

  return _themeMgr.get();
}



ZwDpiMgr *ResMgr::GetDpiMgr()
{
  if (!isInit_) {
    return nullptr;
  }
  if (nullptr == _dpiMgr) {
    _dpiMgr.reset(nothrow_new ZwDpiMgr);
  }

  return _dpiMgr.get();
}

ZwMonitorMgr *ResMgr::GetMonitorMgr() 
{
  if (!isInit_) {
    return nullptr;
  }
  if (nullptr == _monitorMgr) {
    _monitorMgr.reset(nothrow_new ZwMonitorMgr);
  }

  return _monitorMgr.get();
}

ZwThemeDrawMgr *ResMgr::GetThemeDrawMgr()
{
  if (!isInit_) {
    return nullptr;
  }
  //if (nullptr == _themeDrawMgr) {
  //  //_themeDrawMgr.reset(nothrow_new ZwThemeDrawMgr);
  //}

  //return _themeDrawMgr.get();
  return nullptr;
}

DllResMgr* ResMgr::GetDllResMgr()
{
  if (nullptr == _dllResMgr) {
    _dllResMgr.reset(nothrow_new DllResMgr);
  }

  return _dllResMgr.get();
}

ResMgr::ResMgr()
{

}

 ResMgr::~ResMgr() {}

void ResMgr::Init(const ZwBaseInitConfig &paras) 
{
  isInit_ = true;
  if (paras.initFlags&ZwBaseModuleInit_Flags_SetupCBTHook)
  {
    /*v();
    InstallScrollbarHook();*/
  }
}

void ResMgr::UnInit() 
{
  //_cbtHook.reset();
  _globalConfig.reset();
  isInit_ = false;
}
