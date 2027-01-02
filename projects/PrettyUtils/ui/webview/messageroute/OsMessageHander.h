#pragma once
#include "BaseMessageHander.h"
#include "PseudoConsole.h"

class OsMessageHander:public BaseRequestMessageHander
{
public:
  OsMessageHander();
  
  // Terminal helper functions
  void NotifyTerminalClosed(IWebViewInst* inst, const std::string& terminalId);
  void NotifyTerminalResized(IWebViewInst* inst, const std::string& terminalId, int rows, int cols);
  
  void OnUnifyWebViewInstanceDestroyed(const std::wstring& guid);
private:
  void OnJs2C_GetFileContent(const JsCallInfo& callInfo);
  void OnJs2C_OpenFilePath(const JsCallInfo& callInfo);
  void OnJs2C_OpenFile(const JsCallInfo& callInfo);
  void OnJs2C_GetSubFoldersInPath(const JsCallInfo& callInfo);
  void OnJs2C_GetPathFromSysPathSelectDlg(const JsCallInfo& callInfo);
  void OnJs2C_OpenUrlInSystemBrowser(const JsCallInfo& callInfo);
  void OnJs2C_CompileSlution(const JsCallInfo& callInfo);
  void OnJs2C_RunScript(const JsCallInfo& callInfo);
  void OnJs2C_GenerateTmpFolder(const JsCallInfo& callInfo);
  void OnJs2C_GetAllFilesWithExt(const JsCallInfo& callInfo);
  void OnJs2C_GetOccupyProcess(const JsCallInfo& callInfo);
  void OnJs2C_KillProcess(const JsCallInfo& callInfo);
  void OnJs2C_GetProcessPath(const JsCallInfo& callInfo);
  void OnJs2C_GetFileFromSysPathSelectDlg(const JsCallInfo& callInfo);
  
  // Terminal APIs
  void OnJs2C_CreateTerminal(const JsCallInfo& callInfo);
  void OnJs2C_WriteToTerminal(const JsCallInfo& callInfo);
  void OnJs2C_ResizeTerminal(const JsCallInfo& callInfo);
  void OnJs2C_CloseTerminal(const JsCallInfo& callInfo);
  void OnJs2C_setTerminalTitle(const JsCallInfo& callInfo);
};
