#include "stdafx.h"
#include "ProcessHelper.h"
#define  BUFFER_LEN  65536

BOOL ProcessHelper::CreateChildProcessReadPipe(DWORD timeoutV, const std::function<void(char* data, int len)>& cbOnStdout
  , const std::function<void(char* data, int len)>& cbOnStderr)
{
  PROCESS_INFORMATION piProcInfo;
  STARTUPINFO siStartInfo;
  BOOL bSuccess = FALSE;
  _exitCode = 0;

  ZeroMemory(&piProcInfo, sizeof(PROCESS_INFORMATION));
  ZeroMemory(&siStartInfo, sizeof(STARTUPINFO));
  InitPipe();

  siStartInfo.lpTitle = NULL;
  siStartInfo.cb = sizeof(STARTUPINFO);
  siStartInfo.dwFillAttribute = 7;
  siStartInfo.hStdError = _hChildStdErrWrite;
  siStartInfo.hStdOutput = _hChildStdOutWrite;
  siStartInfo.hStdInput = _hChildStdInRead;



  siStartInfo.dwFlags |= STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;/*STARTF_USESTDHANDLES*//*|STARTF_USESHOWWINDOW*/;
  siStartInfo.wShowWindow = SW_HIDE;

  bSuccess = CreateProcessW(NULL, _strCmd, 0, 0, TRUE, CREATE_NEW_PROCESS_GROUP/*|CREATE_NO_WINDOW*/,
    NULL, NULL, &siStartInfo, &piProcInfo);

  if (bSuccess) {
    ResumeThread(piProcInfo.hThread);
    _processId = piProcInfo.dwProcessId;
    _hProcess = piProcInfo.hProcess;

    std::vector<HANDLE> handleArray = { _hProcess};
   
    char buf[8192];

    DWORD dwRead;

    CloseHandle(_hChildStdErrWrite);
    CloseHandle(_hChildStdOutWrite);
    CloseHandle(_hChildStdInRead);

    INT64 timeout = timeoutV;
    int64_t waitTime = timeout;
    int handleCount = 3;
    bool needBreak = false;
    bool bChildStdOutRead = true;
    bool bChildStdErrRead = true;
    while (TRUE)
    {
      INT64 start = GetTickCount64();
      DWORD ret = WaitForMultipleObjects(handleArray.size(), handleArray.data(), FALSE, 30);

      if (ret == WAIT_OBJECT_0) {
        needBreak = true;
      }
      else if (ret == WAIT_TIMEOUT) {

      }
      else if (ret == WAIT_FAILED) {
        break;
      }
      if (bChildStdOutRead)
      {
        for (;;) {
          DWORD bytes_avail = 0;
          BOOL ok = ::PeekNamedPipe(_hChildStdOutRead, NULL, 0, NULL, &bytes_avail, NULL);
          if (!ok) {
            if (GetLastError() == 109)
            {
              bChildStdOutRead = false;
            }
          }
          if (bytes_avail <= 0) {
            break;
          }
          if (bytes_avail > 8192)
          {
            bytes_avail = 8192;
          }
          if (ReadFile(_hChildStdOutRead, buf, bytes_avail, &dwRead, NULL) && cbOnStdout && dwRead > 0)
          {
            cbOnStdout(buf, dwRead);
          }
          else if (GetLastError() == 109)
          {
            bChildStdOutRead = false;
            break;
          }
        }
      }

      if (bChildStdErrRead)
      {
        for (;;) {
          DWORD bytes_avail = 0;
          BOOL ok = ::PeekNamedPipe(_hChildStdErrRead, NULL, 0, NULL, &bytes_avail, NULL);
          if (!ok) {
            if (GetLastError() == 109)
            {
              bChildStdErrRead = false;
            }
          }
          if (bytes_avail <= 0) {
            break;
          }
          if (bytes_avail > 8192)
          {
            bytes_avail = 8192;
          }
          if (ReadFile(_hChildStdErrRead, buf, bytes_avail, &dwRead, NULL) && cbOnStderr && dwRead > 0)
          {
            cbOnStderr(buf, dwRead);
          }
          else if (GetLastError() == 109)
          {
            bChildStdErrRead = false;
            break;
          }
        }
      }

      if (needBreak)
      {
        break;
      }

      timeout -= GetTickCount64() - start;
      if (timeout <= 0)
      {
        TerminateProcess();
        break;
      }
      waitTime = timeout;
    }

    GetExitCodeProcess(piProcInfo.hProcess, &_exitCode);
    CloseHandle(piProcInfo.hProcess);
    CloseHandle(piProcInfo.hThread);
    DeInitPipe();
  }

  return bSuccess;
}


std::string ProcessHelper::CreateChildProcessGetStdOut(std::string &outText, DWORD showWindow)
{
  std::string ret;
  std::string errorText;
  CreateChildProcessReadPipe(showWindow, [&ret](char* data, int len) {
    ret += std::string(data, len);
    }, [&outText](char* data, int len) {
    outText += std::string(data, len);
  });

  return ret;
}

int ProcessHelper::CreateChildProcessGetStdOutAndStdError(std::string& strOutText, std::string& strErrText,DWORD showWindow)
{
  std::string ret;
  std::string errorText;
  CreateChildProcessReadPipe(showWindow,[&strOutText](char* data, int len) {
    strOutText += std::string(data, len);
    }, [&strErrText](char* data, int len) {
      strErrText += std::string(data, len);
    });

  return _exitCode;
}


void ProcessHelper::SendKillSignalToProcess()
{
  AttachConsole(_processId);
  SetConsoleCtrlHandler(NULL, true);

  GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, _processId);
  GenerateConsoleCtrlEvent(CTRL_CLOSE_EVENT, _processId);
  GenerateConsoleCtrlEvent(CTRL_C_EVENT, _processId);
  FreeConsole();
}

BOOL ProcessHelper::CreateChildProcess(bool bWaitExit, bool showWindow,int timeout)
{
  PROCESS_INFORMATION piProcInfo;
  STARTUPINFO siStartInfo;
  BOOL bSuccess = FALSE;

  _exitCode = 1;

  ZeroMemory(&piProcInfo, sizeof(PROCESS_INFORMATION));
  ZeroMemory(&siStartInfo, sizeof(STARTUPINFO));

  siStartInfo.cb = sizeof(STARTUPINFO);
  siStartInfo.dwFillAttribute = 7;

  if (!showWindow)
  {
    siStartInfo.dwFlags |= STARTF_USESHOWWINDOW;
    siStartInfo.wShowWindow = SW_HIDE;
  }

  bSuccess = CreateProcess(NULL,
    _strCmd,      
    0,
    0,
    0,        
    0,        
    NULL,          
    NULL,         
    &siStartInfo,  
   &piProcInfo); 

  if (bSuccess)
  {
    _processId = piProcInfo.dwProcessId;
    _hProcess = piProcInfo.hProcess;
    if (bWaitExit)
    {
      if (WAIT_TIMEOUT != WaitForSingleObject(piProcInfo.hProcess, timeout))
      {
        GetExitCodeProcess(piProcInfo.hProcess, &_exitCode);
      }
      else
      {
        TerminateProcess();
        _exitCode = -1;
      }
    }
    else
    {
      CloseHandle(piProcInfo.hProcess);
      CloseHandle(piProcInfo.hThread);
    }
  }
 

  return bSuccess;
}