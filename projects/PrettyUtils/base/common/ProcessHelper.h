#pragma  once
#include <vector>
#include <functional>

class PRETTYTEXT_CLASS ProcessHelper
{
public:
  BOOL CreateChildProcessReadPipe(DWORD timeout, const std::function<void(char* data, int len)>& cbOnStdout
    , const std::function<void(char* data, int len)>& cbOnStderr);

  std::string CreateChildProcessGetStdOut(std::string& errorText, DWORD showWindow = INFINITE);
  int CreateChildProcessGetStdOutAndStdError(std::string& strOutText, std::string& strErrText, DWORD showWindow = INFINITE);
  void SendKillSignalToProcess();
  BOOL CreateChildProcess(bool bWaitExit, bool showWindow = false, int timeout = INFINITE);
  void SetCommand(const TCHAR* lpszCmd)
  {
      if (lpszCmd) {
          wcscpy_s(_strCmd, lpszCmd);
      }
  }

  void TerminateProcess()
  {   
    if (_hProcess)
    {
      ::TerminateProcess(_hProcess, -1);
    }
  }
  DWORD ReadFromPipe(char *buf,int len) 
  { 
    DWORD dwRead = 0; 
    BOOL bSuccess = FALSE;
    bSuccess = ReadFile(_hChildStdOutRead, buf, len, &dwRead, NULL);
    return dwRead;
  } 
  void InitPipe()
  {
    SECURITY_ATTRIBUTES saAttr; 
    saAttr.nLength = sizeof(SECURITY_ATTRIBUTES); 
    saAttr.bInheritHandle = TRUE; 
    saAttr.lpSecurityDescriptor = NULL; 

    CreatePipe(&_hChildStdOutRead, &_hChildStdOutWrite, &saAttr, 8192); 
    CreatePipe(&_hChildStdInRead, &_hChildStdInWrite, &saAttr, 8192); 
    CreatePipe(&_hChildStdErrRead, &_hChildStdErrWrite, &saAttr, 8192);
  }
  void DeInitPipe()
  {
    CloseHandle(_hChildStdInWrite);
    CloseHandle(_hChildStdOutRead);
    CloseHandle(_hChildStdErrRead);
    //CloseHandle(_hChildStdOutWrite);
    //CloseHandle(_hChildStdInRead);
    //CloseHandle(_hChildStdErrWrite);
  }

public:
  HANDLE _hChildStdInRead = nullptr;
  HANDLE _hChildStdInWrite = nullptr;
  HANDLE _hChildStdOutRead = nullptr;
  HANDLE _hChildStdOutWrite = nullptr;
  HANDLE _hChildStdErrRead = nullptr;
  HANDLE _hChildStdErrWrite = nullptr;
  int    _processId = 0;
  HANDLE _hProcess          = nullptr;
  TCHAR	 _strCmd[4096];
  std::function<void(char *data, int len)> _cbStdout;
  std::function<void(char *data, int len)> _cbStderror;
  DWORD  _exitCode = 0;
};