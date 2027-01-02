#include "stdafx.h"
#include "ZwPipeOpen.h"

BOOL __stdcall EnumProcessWindowsProc( HWND hwnd, LPARAM lParam )
{
  ProcessWindowsInfo *Info = reinterpret_cast<ProcessWindowsInfo*>( lParam );
  DWORD WindowProcessID;

  GetWindowThreadProcessId( hwnd, &WindowProcessID );
  char buffer[256];
  GetWindowTextA(hwnd,buffer,256);
  printf("%d--%s\n",WindowProcessID,buffer);
  if( WindowProcessID == Info->ProcessID )
    Info->Windows.push_back( hwnd );

  return true;
}


BOOL ZwPipeOpen::WaitProcessStatus(DWORD dwTimeOut)
{
  return WAIT_OBJECT_0 == WaitForSingleObject(_hProcess, dwTimeOut );
}

BOOL ZwPipeOpen::CreateChildProcess(BOOL bWaitExit,DWORD flags,const TCHAR *lpszTitle)
{ 
  PROCESS_INFORMATION piProcInfo; 
  STARTUPINFO siStartInfo;
  BOOL bSuccess = FALSE; 


 
  ZeroMemory( &piProcInfo, sizeof(PROCESS_INFORMATION));
  ZeroMemory( &siStartInfo, sizeof(STARTUPINFO));

 
  siStartInfo.lpTitle = const_cast<LPTSTR>(lpszTitle);
  siStartInfo.cb = sizeof(STARTUPINFO); 
  //siStartInfo.lpDesktop = L"WinSta0\\Default";
  siStartInfo.dwFillAttribute = 7;
  //siStartInfo.hStdError = _hChildStdOutWrite;
  /*siStartInfo.hStdOutput = _hChildStdOutWrite;
  siStartInfo.hStdError  = _hChildStdOutWrite;
  siStartInfo.hStdInput = _hChildStdInRead;*/

 
  siStartInfo.dwFlags |= STARTF_USESHOWWINDOW;//STARTF_USESTDHANDLES  *//*|STARTF_USESHOWWINDOW;
  siStartInfo.wShowWindow = SW_HIDE;


  bSuccess = CreateProcess(NULL, 
    _strCmd,        // command line 
    0,//LocalSecurity(),          // process security attributes 
    0,//LocalSecurity(),          // primary thread security attributes 
    0,          // handles are inherited 
    flags|CREATE_UNICODE_ENVIRONMENT,        //CREATE_NEW_PROCESS_GROUP/*|CREATE_NEW_CONSOLE*/  ,             // creation flags 
    NULL,          // use parent's environment 
    NULL,          // use parent's current directory 
    &siStartInfo,  // STARTUPINFO pointer 
    &piProcInfo);  // receives PROCESS_INFORMATION 


  if (bSuccess != NULL)
  {
    //printf("CreateProcess successfull %d\n" ,piProcInfo.dwProcessId);
    //ResumeThread(piProcInfo.hThread);
    _processId = piProcInfo.dwProcessId;//GetProcessId(piProcInfo.hProcess);
    _hProcess = piProcInfo.hProcess;
    //printf("%d--------------\n",_curSearchProcessID);
    //int fff= TerminateProcess(piProcInfo.hProcess,0);


  /* Sleep(1000);

    _winInfo.ProcessID = _curSearchProcessID;

    EnumWindows((WNDENUMPROC)EnumProcessWindowsProc,reinterpret_cast<LPARAM>( &_winInfo ));*/


    if (bWaitExit)
    {
      WaitForSingleObject(piProcInfo.hProcess, INFINITE );
      _processId = 0;
    }
    else
    {
      CloseHandle(piProcInfo.hProcess);
      CloseHandle(piProcInfo.hThread);
    }
  }

  return bSuccess;
}

BOOL ZwPipeOpen::CreateChildProcessReadPipe(ZwBuffer& bufferStdout,ZwBuffer& bufferStdError,
  DWORD &processExitCode)
{ 
  PROCESS_INFORMATION piProcInfo; 
  STARTUPINFO siStartInfo;
  BOOL bSuccess = FALSE; 

  ZeroMemory( &piProcInfo, sizeof(PROCESS_INFORMATION));
  ZeroMemory( &siStartInfo, sizeof(STARTUPINFO));
  InitPipe();
 
  siStartInfo.lpTitle         = NULL;
  siStartInfo.cb              = sizeof(STARTUPINFO);
  siStartInfo.dwFillAttribute = 7;
  siStartInfo.hStdError       = _hChildStdErrWrite;
  siStartInfo.hStdOutput      = _hChildStdOutWrite;
  siStartInfo.hStdInput       = _hChildStdInRead;

 
  siStartInfo.dwFlags |= STARTF_USESHOWWINDOW|STARTF_USESTDHANDLES;/*STARTF_USESTDHANDLES*//*|STARTF_USESHOWWINDOW*/;
  siStartInfo.wShowWindow = SW_HIDE;
  bool dddd               = false;

  bSuccess = CreateProcessW(NULL, _strCmd, 0, 0, TRUE, CREATE_NEW_PROCESS_GROUP/*|CREATE_NO_WINDOW*/, 
    NULL, NULL, &siStartInfo, &piProcInfo);  

  if (bSuccess != NULL) {
      ResumeThread(piProcInfo.hThread);
      _processId         = piProcInfo.dwProcessId;
      _hProcess = piProcInfo.hProcess;

   /*   CloseHandle(_hChildStdErrWrite);
      CloseHandle(_hChildStdOutWrite);
      CloseHandle(_hChildStdInRead); */

      HANDLE handleArray[3];
      handleArray[0] = _hProcess;
      handleArray[1] = _hChildStdOutRead;
      handleArray[2] = _hChildStdErrRead;
      char buf[8192];

      BOOL  needExit = FALSE;
      DWORD dwRead;
      while (!needExit)
      {
          DWORD ret = WaitForMultipleObjects(3, handleArray, FALSE, INFINITE);
          switch (ret) {
          case WAIT_OBJECT_0: 
            while (TRUE) {
                  if (!PeekNamedPipe(_hChildStdOutRead, buf, 8192, &dwRead, 0, 0) || dwRead <= 0)
                      break;

                  ReadFile(_hChildStdOutRead, buf, 8192, &dwRead, NULL);
                  bufferStdout.write_ptr(buf, dwRead);
              }

              while (TRUE) {
                  if (!PeekNamedPipe(_hChildStdErrRead, buf, 8192, &dwRead, 0, 0) || dwRead <= 0)
                      break;

                  ReadFile(_hChildStdErrRead, buf, 8192, &dwRead, NULL);
                  bufferStdError.write_ptr(buf, dwRead);
              }

            needExit = TRUE;
            break;
          case WAIT_OBJECT_0 + 1: 
              PeekNamedPipe(_hChildStdOutRead, buf, 8192, &dwRead, 0, 0);
              if (dwRead) {
                  ReadFile(_hChildStdOutRead, buf, 8192, &dwRead, NULL);
                  bufferStdout.write_ptr(buf,dwRead);
              }
              /*if (!dddd)
              {
                Sleep(1000);
                AttachConsole(piProcInfo.dwProcessId);
                SetConsoleCtrlHandler(NULL, true);
                
                GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, piProcInfo.dwProcessId);
                GenerateConsoleCtrlEvent(CTRL_CLOSE_EVENT, piProcInfo.dwProcessId);
                
                GenerateConsoleCtrlEvent(CTRL_C_EVENT, piProcInfo.dwProcessId);
                FreeConsole();
                dddd = true;
              }*/
              
              break;

          case WAIT_OBJECT_0 + 2:
              PeekNamedPipe(_hChildStdErrRead, buf, 8192, &dwRead, 0, 0);
              if (dwRead) {
                  ReadFile(_hChildStdErrRead, buf, 8192, &dwRead, NULL);
                  bufferStdError.write_ptr(buf,dwRead);
              }
              break;
          case WAIT_TIMEOUT: 
            needExit = TRUE;
            break;
          default:  
            break;
          }
      }

      GetExitCodeProcess(piProcInfo.hProcess, &processExitCode);
      CloseHandle(piProcInfo.hProcess);
      CloseHandle(piProcInfo.hThread);
      DeInitPipe();
  }

  return bSuccess;
}