#pragma  once


struct PRETTYTEXT_CLASS ProcessWindowsInfo
{
  DWORD ProcessID;
  std::vector<HWND> Windows;

  ProcessWindowsInfo( )
  {
  }
};

class PRETTYTEXT_CLASS ZwPipeOpen
{
public:
  BOOL CreateChildProcess(BOOL bWaitExit, DWORD flags, const TCHAR *lpszTitle = NULL);
  BOOL CreateChildProcessReadPipe(ZwBuffer& bufferStdout,ZwBuffer& bufferStdError,DWORD &processExitCode);
  BOOL WaitProcessStatus(DWORD dwTimeOut);
  DWORD WriteToPipe(const char *buf, int len)
  {
      DWORD dwWritten;
      BOOL bSuccess = FALSE;
      bSuccess = WriteFile(_hChildStdInWrite, buf, len, &dwWritten, NULL);
      return dwWritten;
  } 

  void SetCommand(const TCHAR *lpszCmd)
  {
      if (lpszCmd) {
          wcscpy_s(_strCmd, lpszCmd);
      }
  }

  void EndWrite() 
  { 
   CloseHandle(_hChildStdOutWrite);
  } 
  void TerminateSubProcess()
  {   
    ::TerminateProcess(_hProcess,0);
    int err = GetLastError();
    printf("--**--%d \n",err);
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
    //(SetHandleInformation(_hChildStdOutRead, HANDLE_FLAG_INHERIT, 0) != 0);
    CreatePipe(&_hChildStdInRead, &_hChildStdInWrite, &saAttr, 8192); 
    //(SetHandleInformation(_hChildStdInWrite, HANDLE_FLAG_INHERIT, 0) != 0);
    CreatePipe(&_hChildStdErrRead, &_hChildStdErrWrite, &saAttr, 8192);
    //(SetHandleInformation(_hChildStdErrRead, HANDLE_FLAG_INHERIT, 0) != 0);
  }
  void DeInitPipe()
  {
    CloseHandle(_hChildStdInRead);
    CloseHandle(_hChildStdInWrite);
    CloseHandle(_hChildStdOutRead);
    CloseHandle(_hChildStdOutWrite);
    CloseHandle(_hChildStdErrRead);
    CloseHandle(_hChildStdErrWrite);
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
  ProcessWindowsInfo _winInfo;
  std::function<void(char *data, int len)> _cbStdout;
  std::function<void(char *data, int len)> _cbStderror;
};


class ZwAsynWinPipeOpen
{
public:
  ZwAsynWinPipeOpen()
   /* :_callthread(this,&ZwAsynWinPipeOpen::CallbackProc)
    ,_readdatathread(this,&ZwAsynWinPipeOpen::ReadDataProc)*/
  {
    //_pipeOpen.InitPipe();
    _lpszTitle = NULL;
  }
  ~ZwAsynWinPipeOpen()
  {
   
  }
  /* BOOL WaitProcessStatus(DWORD dwTimeOut)
   {
     return _pipeOpen.WaitProcessStatus(dwTimeOut);
   }*/
 /* void SetTargetIifo(TCHAR  *strCmd,HWND hWnd, int msgid)
  {
    _hNotifyWin = hWnd;
    _messageId  = msgid;  
     _tcscpy(_pipeOpen._strCmd,strCmd);
  }*/
  /*void StartSubProcess()
  {
      _callthread.Run();
      _readdatathread.Run();
  }*/

  int CallbackProc()
  {
    _pipeOpen.CreateChildProcess(TRUE,0,_lpszTitle);
    return 0;
  }
  
  void CreateProcess(DWORD flags)
  {
   _pipeOpen.CreateChildProcess(FALSE,flags,_lpszTitle);
  }


  //int ReadDataProc()
  //{
  //  char buffer[32*1024];
  //  int  len;
  //  while(1)
  //  {
  //    len = _pipeOpen.ReadFromPipe(buffer,32*1024);
  //    //if (len < 0) break;
  //   
  //    buffer[len] = 0;
  //    printf("--------------------len %d\n",len);
  //    SendMessage(_hNotifyWin,_messageId,(WPARAM)buffer,len);
  //  }
  //  SendMessage(_hNotifyWin,_messageId,0,0);
  //  return 0;
  //}
  /*void SendCtrlCodeInterrupt()
  {
    if (AttachConsole(_pipeOpen._curSearchProcessID)) 
    {
      SetConsoleCtrlHandler(NULL, TRUE);

      if (!GenerateConsoleCtrlEvent(CTRL_C_EVENT,0))
      {
        printf("GenerateConsoleCtrlEvent %d --- \n",GetLastError()) ;
        return;
      }

      FreeConsole();
      SetConsoleCtrlHandler(NULL, FALSE);

      return;
    }
    else
    {
      printf("GenerateConsoleCtrlEvent %d --- \n",GetLastError()) ;
    }
  }*/
public:
  ZwPipeOpen      _pipeOpen;
  //ZwThread0<int>  _callthread;
  //ZwThread0<int>  _readdatathread;
  const TCHAR      *_strCmd; 
  HWND            _hNotifyWin;
  int             _messageId;
  TCHAR*          _lpszTitle;
};