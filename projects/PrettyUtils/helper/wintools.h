
PRETTYTEXT_CLASS void ClientRectToScreen(HWND hWnd,LPRECT lpRc);
PRETTYTEXT_CLASS WCHAR *AutoGetFunllPath(HANDLE VolumeHandle,WCHAR *MountPointSlash,ULONG64 FileNumber);
PRETTYTEXT_CLASS BOOL IsExistProcess(CONST WCHAR* szProcessName);
PRETTYTEXT_CLASS BOOL IsExistProcessById(int nProcessId);
PRETTYTEXT_CLASS std::wstring GetProcessExePath(DWORD pid);
PRETTYTEXT_CLASS BOOL TerminateProcessById(int nProcessId);
PRETTYTEXT_CLASS void GenRandomString(char *s, const int len);
PRETTYTEXT_CLASS void ChangeCurDirToExe();
//#define  DEBUG_OUT_PUT_POS  OutputDebugStringEx("fun:%s %s(%d)",__FUNCTION__,__FILE__,__LINE__);
PRETTYTEXT_CLASS void OutputDebugStringEx(const wchar_t *strOutputString, ...);
PRETTYTEXT_CLASS void OutputDebugStringEx(const char *strOutputString, ...);
PRETTYTEXT_CLASS HWND FindChildWindowRecursive(HWND hParent, LPSTR * szClass);
PRETTYTEXT_CLASS HWND FindChildWindowID( HWND hParent, LPSTR szClass, int ID );
PRETTYTEXT_CLASS LONG_PTR SetWindowLongX( HWND hWnd, int nIndex, LONG_PTR dwNewLong );
PRETTYTEXT_CLASS LONG_PTR GetWindowLongX( HWND hWnd, int nIndex );
PRETTYTEXT_CLASS HANDLE InstallResourceFont(HINSTANCE hResInstance, LPCTSTR lpsFont, LPCTSTR lpsType);
PRETTYTEXT_CLASS void RestartApplication();
PRETTYTEXT_CLASS BOOL ShowInTaskbar(HWND hWnd, BOOL bShow);
PRETTYTEXT_CLASS BOOL DelDirectory(LPCTSTR lpszPath);
PRETTYTEXT_CLASS int ComparePoint(const POINT &p1, const POINT &p2);
PRETTYTEXT_CLASS int GetDecWide(int nValue);
PRETTYTEXT_CLASS bool GetFileStamp(const std::wstring& path, FILETIME& lastWrite);
PRETTYTEXT_CLASS std::string ComputeFileMD5(const std::wstring& filePath);
PRETTYTEXT_CLASS int GetDigitS(unsigned int a);
PRETTYTEXT_CLASS void InitLogging(const std::string &appName);
PRETTYTEXT_CLASS std::wstring HResultToErrText(HRESULT hr);
PRETTYTEXT_CLASS int UTF16FromUnichar(int uni, wchar_t dst[]);
PRETTYTEXT_CLASS uint64_t GetCurrentProcessRunTimeMs();
PRETTYTEXT_CLASS void SetThreadName(const std::wstring& name);
PRETTYTEXT_CLASS bool IsPublicInstall();
// Installer package type written by the NSIS installer ("Min" or "Full").
// Falls back to "Full" when the registry value is missing.
PRETTYTEXT_CLASS std::string GetInstallPackType();
PRETTYTEXT_CLASS bool IsFileExists(const std::wstring& path);
// Unique id for this device: the Windows install's MachineGuid (a single
// registry read), not a hardware serial.
PRETTYTEXT_CLASS std::string GetHardwareSerialNumber();
