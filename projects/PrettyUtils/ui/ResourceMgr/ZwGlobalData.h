#pragma  once
#include "PrettyUtils/base/algorithm/ZwAnyOutStack.h"
enum ZwGlobalConfigType {
  ZwGlobalConfigType_ScrollbarWidth,
  ZwGlobalConfigType_ScrollbarBackColor,
  ZwGlobalConfigType_ScrollbarThumbWidth,
  ZwGlobalConfigType_ScrollbarThumbColor,
  ZwGlobalConfigType_ScrollbarThumbMouseOverColor,
  ZwGlobalConfigType_ScrollbarThumbMouseDownColor,
  ZwGlobalConfigType_ScrollButtonWidth,
  ZwGlobalConfigType_ScrollbarButtonColor,
  ZwGlobalConfigType_ScrollbarButtonMouseOverColor,
  ZwGlobalConfigType_ScrollbarButtonMouseDownColor,
  ZwGlobalConfigType_IconFolder,
  ZwGlobalConfigType_IconFile,
}; 

class PRETTYTEXT_CLASS ZwGlobalData
{
public:
  ZwGlobalData();
  int GetIntConfig(int key);
  int GetDpiAdjustConfig(int key, HWND window);
  std::string GetStringConfig(int key);
  ZwResourceContainer &GetAppResourceContainer() { return _appResources; }
  ZwAnyOutStack<HANDLE> &GetVisualStack() { return _visualStack; }
  bool GetIsAppActive() const { return _isAppActive; }
  void SetIsAppActive(bool val);
  bool GetIsMachineSleep() const { return _isMachineSleep; }
  void SetIsMachineSleep(bool val) { _isMachineSleep = val; }
  int64_t GetAppActiveKeelTime() { return GetTickCount64() - _lastActiveTick; }
  bool IsShowPopWindow() const { return _isShowPopWindow; }
  void IsShowPopWindow(bool val) { _isShowPopWindow = val; }
  uint32_t  GetUIThreadId() { return _uiTheardId; }

  bool GetIsNeedRestart() const { return _isNeedRestart; }
  void SetIsNeedRestart(bool val) { _isNeedRestart = val; }

  void SetExitClosure(const std::function<void(void)> &exitClosure);
  void RunExitClosure();
  void SetRequestExitClosure(const std::function<void(void)> &requestExitClosure);
  bool RequestExit();
  bool IsRunningAsMSIX() { return _isRunningAsMSIX ;}
  std::stack<int64_t>& GetMsgLooplStack() { return _messageStack; }

  private:
  std::map<int, int>         _intConfigMap;
  std::map<int, std::string> _stringConfigMap;
  ZwResourceContainer        _appResources;
  int64_t                    _lastActiveTick = 0;
  std::stack<int64_t>         _messageStack;
  ZwAnyOutStack<HANDLE>      _visualStack;
  bool                       _isAppActive    = true;
  bool                       _isMachineSleep = false;
  bool                       _isShowPopWindow = false;
  bool                       _isNeedRestart   = false;
  bool                       _isRunningAsMSIX = false;
  uint32_t                   _uiTheardId = 0;
  std::function<void(void)>  _exitClosure;
  std::function<void(void)>  _requestExitClosure;
};