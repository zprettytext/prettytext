#include "stdafx.h"
#include <Tlhelp32.h>
#include <wincrypt.h>
#include <shlwapi.h>
#include <objbase.h>
#include <ShellAPI.h>
#include <iomanip>
#include <Wbemidl.h>
#include <comdef.h>
#include <processthreadsapi.h>
#include "ShObjIdl.h"
#include "wintools.h"
#include "PrettyUtils/base/common/ZwMiniDump.h"


void ClientRectToScreen(HWND hWnd,LPRECT lpRc)
{
  ::ClientToScreen(hWnd, (LPPOINT)&lpRc->left);
  ::ClientToScreen(hWnd, (LPPOINT)&lpRc->right);
}

bool IsFileExists(const std::wstring& path)
{
    DWORD attrs = GetFileAttributesW(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY));
}

BOOL IsExistProcess(CONST WCHAR* szProcessName)  
{  
  PROCESSENTRY32 processEntry32;   
  HANDLE toolHelp32Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,  0);  
  if (toolHelp32Snapshot != INVALID_HANDLE_VALUE)  
  {  
    processEntry32.dwSize = sizeof(processEntry32);  
    if (Process32First(toolHelp32Snapshot, &processEntry32))  
    {  
      do  
      {  
        if(wcscmp(szProcessName ,processEntry32.szExeFile) == 0)  
        {  
          return TRUE;  
        }  
      }while (Process32Next(toolHelp32Snapshot, &processEntry32));  
    }  
    CloseHandle(toolHelp32Snapshot);  
  }  

  return FALSE;  
}  


BOOL IsExistProcessById(int nProcessId)
{  
  PROCESSENTRY32 processEntry32;   
  HANDLE toolHelp32Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,  0);  
  if (toolHelp32Snapshot != INVALID_HANDLE_VALUE)  
  {  
    processEntry32.dwSize = sizeof(processEntry32);  
    if (Process32First(toolHelp32Snapshot, &processEntry32))  
    {  
      do  
      {  
        if(nProcessId ==processEntry32.th32ProcessID)   return TRUE;  
      }while (Process32Next(toolHelp32Snapshot, &processEntry32));  
    }  
    CloseHandle(toolHelp32Snapshot);  
  }  

  return FALSE;  
}

std::wstring GetProcessExePath(DWORD pid)
{
    std::wstring result;

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);

    if (!hProcess)
        return L"";

    WCHAR buffer[MAX_PATH];
    DWORD size = MAX_PATH;

    if (QueryFullProcessImageNameW(hProcess,
            0, // 0 = Win32 ·��
            buffer, &size)) {
        result.assign(buffer, size);
    }

    CloseHandle(hProcess);
    return result;
}

BOOL TerminateProcessById(int nProcessId)
{  
  BOOL bRet = FALSE;

  HANDLE hProcess = OpenProcess(PROCESS_TERMINATE|PROCESS_QUERY_INFORMATION | 
    PROCESS_CREATE_THREAD     |   // For CreateRemoteThread
    PROCESS_VM_OPERATION      |   // For VirtualAllocEx/VirtualFreeEx
    PROCESS_VM_WRITE,             // For WriteProcessMemory
    FALSE,nProcessId);

  if(hProcess != NULL)
  {
    bRet = TerminateProcess(hProcess, 0);
  }

  return bRet;  
}

void GenRandomString(char *s, const int len) 
{
  srand((unsigned) time(NULL));
  static const char alphanum[] =
    "0123456789"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz";

  for (int i = 0; i < len; ++i) {
    s[i] = alphanum[rand() % (sizeof(alphanum) - 1)];
  }

  s[len] = 0;
}


void ChangeCurDirToExe()  
{  
  WCHAR buffer[MAX_PATH];  
  
 
  //Sleep(20*1000);
  ::GetModuleFileName(NULL,buffer,MAX_PATH);  
  //wprintf(L"%s \n",buffer);
  ZwStringW path(buffer);

  //wprintf(L"%s %d\n",path.GetBuffer(),path.ReverseFind(L"\\"));
  path = path.substr(0,path.rfind(L"\\") + 1);  
  ::SetCurrentDirectory(path.GetBuffer());  
  //wprintf(L"%s\n",path.GetBuffer());
  //int error1 = GetLastError();
  //GetCurrentDirectoryA(1024,buffer);
  //printf("ChangeCurDirToExe %d %s \n",error1,buffer);

}

#define  DEBUG_OUT_PUT_POS  OutputDebugStringEx("fun:%s %s(%d)",__FUNCTION__,__FILE__,__LINE__);

void OutputDebugStringEx(const wchar_t *strOutputString, ...)  
{  
  va_list vlArgs = NULL;  
  va_start(vlArgs, strOutputString);  
  size_t nLen = _vscwprintf(strOutputString, vlArgs) + 1;  
  wchar_t *strBuffer = new wchar_t[nLen];  
  _vsnwprintf_s(strBuffer, nLen, nLen, strOutputString, vlArgs);  
  va_end(vlArgs);  
  OutputDebugStringW(strBuffer);  
  delete [] strBuffer;  
}  

void OutputDebugStringEx(const char *strOutputString, ...)  
{  
  va_list vlArgs = NULL;  
  va_start(vlArgs, strOutputString);  
  size_t nLen = _vscprintf(strOutputString, vlArgs) + 1;  
  char *strBuffer = new char[nLen];  
  _vsnprintf_s(strBuffer, nLen, nLen, strOutputString, vlArgs);  
  va_end(vlArgs);  
  OutputDebugStringA(strBuffer);  
  delete [] strBuffer;  
}  


HWND FindChildWindowRecursive(HWND hParent, LPSTR * szClass)
{
  HWND hWnd = FindWindowExA( hParent, NULL, *szClass, NULL);

  if(hWnd == NULL || *(szClass + 1) == NULL) 
    return hWnd;		

  return  FindChildWindowRecursive(hWnd, szClass + 1);
}

HWND FindChildWindowID( HWND hParent, LPSTR szClass, int ID )
{
  HWND hWnd = NULL;
  while( 1 )
  {
    hWnd = FindWindowExA( hParent, hWnd, szClass, NULL );
    if (hWnd == NULL){
      return NULL;
    }
    LONG_PTR tID = GetWindowLongX( hWnd, GWL_ID );
    if( tID == ID ){
      return hWnd;
    }
  }
  return NULL;
}


LONG_PTR SetWindowLongX( HWND hWnd, int nIndex, LONG_PTR dwNewLong )
{
  if( IsWindowUnicode( hWnd ) )
    return SetWindowLongPtrW( hWnd, nIndex, dwNewLong );
  else
    return SetWindowLongPtrA( hWnd, nIndex, dwNewLong );
}

LONG_PTR GetWindowLongX( HWND hWnd, int nIndex )
{
  if( IsWindowUnicode( hWnd ) )
    return GetWindowLongPtrW( hWnd, nIndex );
  else
    return GetWindowLongPtrA( hWnd, nIndex );
}

HANDLE InstallResourceFont(HINSTANCE hResInstance, LPCTSTR lpsFont, LPCTSTR lpsType)  
{  
  HANDLE hRet = NULL;
  HRSRC hRes = FindResource(hResInstance, lpsFont, lpsType);  
  if(hRes)   
  {  
    HGLOBAL hMem = LoadResource(hResInstance, hRes);  
    void *pData = LockResource(hMem);  
    DWORD dwLen = SizeofResource(hResInstance, hRes);  
    DWORD dwFonts = 0;  
    hRet = AddFontMemResourceEx(  
      pData,          // font resource  
      dwLen,          // number of bytes in font resource   
      NULL,           // Reserved. Must be 0.  
      &dwFonts);      // number of fonts installed  
  }

  return hRet;
}  

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam)
{
  DWORD processId = 0;
  GetWindowThreadProcessId(hwnd, &processId);

  if (processId == (DWORD)lParam) {
    // ��鴰���Ƿ�ɼ�
    if (IsWindowVisible(hwnd)) {
      *((HWND *)(&lParam)) = hwnd;
      return FALSE; // �ҵ������ڣ�ֹͣö��
    }
  }
  return TRUE; // ����ö��
}

HWND GetMainWindowHandle(DWORD processId)
{
  HWND hwnd     = NULL;
  LPARAM lParam = (LPARAM)processId;
  EnumWindows(EnumWindowsProc, lParam);
  return (HWND)lParam;
}

void RestartApplication()
{
  // Release the single-instance lock before starting the new process. Without
  // this the fresh instance would see the lock still held and exit as a
  // duplicate, leaving the application closed.
  ZwMiniDump::RunRestartCleanup();

  TCHAR szAppName[MAX_PATH]; ::GetModuleFileName(NULL, szAppName, MAX_PATH);
  ZwStringW strAppFullName; 
  strAppFullName.Format(_T("%s"), szAppName); 
  STARTUPINFO StartInfo; 
  PROCESS_INFORMATION procStruct;
  memset(&StartInfo, 0, sizeof(STARTUPINFO)); 
  StartInfo.cb = sizeof(STARTUPINFO); 
  ::CreateProcess(strAppFullName.GetBuffer(), NULL,
    NULL, NULL, FALSE, NORMAL_PRIORITY_CLASS, NULL, NULL, &StartInfo, &procStruct);

  Sleep(500); 

  HWND hNewMainWnd = NULL;
  for (int i = 0; i < 10 && !hNewMainWnd; ++i) {
    Sleep(200);
    hNewMainWnd = GetMainWindowHandle(procStruct.dwProcessId);
  }

  if (hNewMainWnd) {
    ShowWindow(hNewMainWnd, SW_SHOW);
    SetForegroundWindow(hNewMainWnd);
  }

  CloseHandle(procStruct.hProcess);
  CloseHandle(procStruct.hThread);
}

BOOL CreateDirTree( LPCTSTR lpPath )
{
  BOOL bRet = FALSE;
  if( NULL == lpPath || _tcslen(lpPath) ==0 )return bRet;
  if( ::PathFileExists(lpPath) || ::PathIsRoot(lpPath)) return bRet;
    

  TCHAR szParentpath[MAX_PATH] = _T("");
  ::lstrcpy( szParentpath, lpPath );

  ::PathRemoveBackslash( szParentpath );
  ::PathRemoveFileSpec( szParentpath );

  if(0 == _tcscmp(lpPath, szParentpath))
    return FALSE;

  assert(0 != _tcscmp(lpPath, szParentpath));
  if(CreateDirTree(szParentpath))
  {
    return ::CreateDirectory(lpPath, NULL);
  }
  else
  {
    return FALSE;
  }

  return TRUE;
}

BOOL ShowInTaskbar(HWND hWnd, BOOL bShow)
{
	HRESULT hr;
	ITaskbarList* pTaskbarList;
	hr = CoCreateInstance(CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER,
		IID_ITaskbarList, (void**)&pTaskbarList);

	if (SUCCEEDED(hr))
	{
		pTaskbarList->HrInit();
		if (bShow)
			pTaskbarList->AddTab(hWnd);
		else
			pTaskbarList->DeleteTab(hWnd);

		pTaskbarList->Release();
		return TRUE;
	}

	return FALSE;
}

BOOL DelDirectory(LPCTSTR lpszPath)
{
	BOOL bRet = FALSE;
	SHFILEOPSTRUCT FileOp;
	ZeroMemory((void*)&FileOp, sizeof(SHFILEOPSTRUCT));
	FileOp.fFlags = FOF_NOCONFIRMATION;
	FileOp.hNameMappings = NULL;
	FileOp.hwnd = NULL;
	FileOp.lpszProgressTitle = NULL;
	FileOp.pFrom = lpszPath;
	FileOp.pTo = NULL;
	FileOp.wFunc = FO_DELETE;
	bRet = SHFileOperation(&FileOp);
	return bRet;
}

int ComparePoint(const POINT &p1, const POINT &p2)
{
  int ret = p1.y - p2.y;

  if (ret == 0) {
    ret = p1.x - p2.x;
  }

  return ret;
}

int GetDigitS(unsigned int a)
{
  int ret = 0;
  static unsigned int mask[10] =
  {
    1,
    10,
    100,
    1000,
    10000,
    100000,
    1000000,
    10000000,
    100000000,
    1000000000
  };

  for (int i = 1; i < 10; i++)
  {
    if (a < mask[i])
    {
      ret = i;
      break;
    }
  }

  return ret;
}

void InitLogging(const std::string& appName)
{
  std::wstring path = GetAppDataFolderSubPath(L"log") ;
  path += L"\\";
  path += ZW_UTF2W(appName);

  auto now = std::chrono::system_clock::now();
  auto now_as_time_t = std::chrono::system_clock::to_time_t(now);
  std::tm* now_tm = std::localtime(&now_as_time_t);
  char buffer[80];
  strftime(buffer, sizeof(buffer), "_%Y%m%d-%H-%M-%S_", now_tm);
  path += ZW_UTF2W(buffer);
  path += std::to_wstring(GetCurrentProcessId());
  

  path +=  L".log";

  logging::LoggingSettings settings;
  settings.logging_dest = logging::LOG_TO_ALL; 
  settings.log_file_path = path.c_str(); 
  settings.delete_old = logging::DELETE_OLD_LOG_FILE; 
  logging::InitLogging(settings);
  logging::SetMinLogLevel(0);
  logging::SetLogItems(true /* Process ID */, true /* Thread ID */,
    true /* Timestamp */, false /* Tick count */); 
}

int GetDecWide(int nValue)
{
  int ret = 0;

  while (nValue)
  {
    nValue /= 10;
    ret++;
  }

  return ret;
}

bool GetFileStamp(const std::wstring &path, FILETIME& lastWrite)
{
  HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  if (hFile == INVALID_HANDLE_VALUE) {
    return false;
  }

  BY_HANDLE_FILE_INFORMATION info;
  if (!GetFileInformationByHandle(hFile, &info)) {
    CloseHandle(hFile);
    return false;
  }

  lastWrite = info.ftLastWriteTime;

  CloseHandle(hFile);
  return true;
}


std::string ComputeFileMD5(const std::wstring &filePath)
{
  HCRYPTPROV hProv        = 0;
  HCRYPTHASH hHash        = 0;
  HANDLE hFile            = INVALID_HANDLE_VALUE;
  const DWORD BUFFER_SIZE = 8192;
  BYTE buffer[BUFFER_SIZE];
  DWORD bytesRead = 0;
  BYTE hash[16]   = {0}; 
  DWORD hashLen = sizeof(hash);

  std::string result;

  hFile = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
    FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hFile == INVALID_HANDLE_VALUE)
    return "";

  if (!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT))
    goto cleanup;

  if (!CryptCreateHash(hProv, CALG_MD5, 0, 0, &hHash))
    goto cleanup;

  while (ReadFile(hFile, buffer, BUFFER_SIZE, &bytesRead, nullptr) && bytesRead > 0) {
    if (!CryptHashData(hHash, buffer, bytesRead, 0))
      goto cleanup;
  }
  
  if (!CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0))
    goto cleanup;

  {
    std::ostringstream oss;
    for (int i = 0; i < 16; ++i)
      oss << std::hex << std::setw(2) << std::setfill('0') << (int)hash[i];
    result = oss.str();
  }

cleanup:
  if (hHash)
    CryptDestroyHash(hHash);
  if (hProv)
    CryptReleaseContext(hProv, 0);
  if (hFile != INVALID_HANDLE_VALUE)
    CloseHandle(hFile);
  return result;
}

std::wstring HResultToErrText(HRESULT hr)
{
  LPWSTR buffer = nullptr;
  DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
  DWORD langId = MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT);
  DWORD size = FormatMessageW(flags, nullptr, hr, langId, (LPWSTR)&buffer, 0, nullptr);
  std::wstring message;

  if (size && buffer) {
    message = buffer;
    LocalFree(buffer);
  }
  else {
    message = L"Unknown error code: 0x" + std::to_wstring(hr);
  }
  return message;
}

bool IsPublicInstall()
{
#ifndef FINAL_RELEASE
    return false;
#else
    return true;
#endif
#if 0
  static int installType = -1;
  if (installType >= 0)
  {
    return installType == 0;
  }

  HKEY hKey;
  std::string value;
  char buffer[256];
  DWORD bufferSize = sizeof(buffer);
  
  if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\PrettyText", 0,
        KEY_READ, &hKey)
      == ERROR_SUCCESS) {
    if (RegQueryValueExA(hKey, "InstallType", nullptr, nullptr, (LPBYTE)buffer, &bufferSize) == ERROR_SUCCESS) {
      if (std::string(buffer) == "Zoom")
      {
        installType = 1;
      }
      else
      {
         installType == 0;
      }
    }
    RegCloseKey(hKey);
  }
  return installType == 0;
#endif
}

std::string GetInstallPackType()
{
  HKEY hKey = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\Windows\\CurrentVersion\\PrettyText", 0, KEY_READ,
                    &hKey) != ERROR_SUCCESS) {
    return "Full";
  }

  wchar_t buffer[64] = {};
  DWORD bufferSize = sizeof(buffer);
  DWORD type = 0;
  std::string result = "Full";
  if (RegQueryValueExW(hKey, L"PackType", nullptr, &type, reinterpret_cast<LPBYTE>(buffer),
                       &bufferSize) == ERROR_SUCCESS) {
    if (wcscmp(buffer, L"Min") == 0) {
      result = "Min";
    }
  }
  RegCloseKey(hKey);
  return result;
}

int UTF16FromUnichar(int uni, wchar_t dst[])
{
  int extra = (uni > 0xFFFF);

  if (dst) {
    if (extra) {
      dst[0] = ((0xD800 - 64) + (uni >> 10));
      dst[1] = (0xDC00 | (uni & 0x3FF));
    }
    else {
      dst[0] = uni;
    }
  }
  return 1 + extra;
}

uint64_t GetCurrentProcessRunTimeMs()
{
    FILETIME ftCreate{}, ftExit{}, ftKernel{}, ftUser{};

    if (!GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel, &ftUser)) {
        return 0; // ����ʧ��
    }

    ULONGLONG createTime = (static_cast<ULONGLONG>(ftCreate.dwHighDateTime) << 32) | ftCreate.dwLowDateTime;

    FILETIME ftNow{};
    GetSystemTimeAsFileTime(&ftNow);

    ULONGLONG now = (static_cast<ULONGLONG>(ftNow.dwHighDateTime) << 32) | ftNow.dwLowDateTime;

    // FILETIME ��λ�� 100ns
    constexpr ULONGLONG HUNDRED_NS_PER_MS = 10'000;

    return (now - createTime) / HUNDRED_NS_PER_MS;
}


std::string GetHardwareSerialNumber()
{
    // MachineGuid is created when Windows is installed and is unique to that
    // installation. Reading it is a single registry lookup - far cheaper than the
    // previous WMI Win32_BaseBoard query, and it needs no COM on the caller.
    // RRF_SUBKEY_WOW6464KEY makes a 32-bit build read the 64-bit view, where the
    // value actually lives.
    char  machineGuid[64] = {};
    DWORD size            = sizeof(machineGuid);
    DWORD type            = 0;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, &type, machineGuid, &size) !=
        ERROR_SUCCESS) {
        return std::string();
    }
    return machineGuid;
}




void SetThreadName(const std::wstring &name)
{
  SetThreadDescription(GetCurrentThread(), name.c_str());
  //const DWORD MS_VC_EXCEPTION = 0x406D1388;
//#pragma pack(push, 8)
//  typedef struct tagTHREADNAME_INFO
//  {
//    DWORD dwType;     // Must be 0x1000.
//    LPCSTR szName;    // Pointer to name (in user addr space).
//    DWORD dwThreadID; // Thread ID (-1 means current thread).
//    DWORD dwFlags;    // Reserved for future use, must be zero.
//  } THREADNAME_INFO;
//#pragma pack(pop)
//
//
//
//  THREADNAME_INFO info;
//  info.dwType     = 0x1000;
//  info.szName     = name.c_str();
//  info.dwThreadID = GetCurrentThreadId();
//  info.dwFlags    = 0;
//
//  __try {
//    RaiseException(MS_VC_EXCEPTION, 0, sizeof(info) / sizeof(ULONG_PTR), (ULONG_PTR *)&info);
//  }
//  __except (EXCEPTION_EXECUTE_HANDLER) {
//  }
}

//void InitDarkMode()
//{
//  using  fnRtlGetNtVersionNumbers = void(WINAPI *)(LPDWORD major, LPDWORD minor, LPDWORD build);
//  // 1809 17763
//  using fnShouldAppsUseDarkMode            = bool(WINAPI *)();                      // ordinal 132
//  using fnAllowDarkModeForWindow           = bool(WINAPI *)(HWND hWnd, bool allow); // ordinal 133
//  using fnAllowDarkModeForApp              = bool(WINAPI *)(bool allow); // ordinal 135, removed since 18334
//  using fnFlushMenuThemes                  = void(WINAPI *)();           // ordinal 136
//  using fnRefreshImmersiveColorPolicyState = void(WINAPI *)();           // ordinal 104
//  using fnIsDarkModeAllowedForWindow       = bool(WINAPI *)(HWND hWnd);  // ordinal 137
//  using fnGetIsImmersiveColorUsingHighContrast = bool(WINAPI *)(IMMERSIVE_HC_CACHE_MODE mode); // ordinal 106
//  using fnOpenNcThemeData = HTHEME(WINAPI *)(HWND hWnd, LPCWSTR pszClassList);                 // ordinal 49
//  // Insider 18290
//  using fnShouldSystemUseDarkMode = bool(WINAPI *)(); // ordinal 138
//  // Insider 18334
//  using fnSetPreferredAppMode =
//    PreferredAppMode(WINAPI *)(PreferredAppMode appMode);             // ordinal 135, since 18334
//  using fnIsDarkModeAllowedForApp                 = bool(WINAPI *)(); // ordinal 139
//
//  fnRtlGetNtVersionNumbers RtlGetNtVersionNumbers = reinterpret_cast<fnRtlGetNtVersionNumbers>(
//    GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetNtVersionNumbers"));
//  if (RtlGetNtVersionNumbers) {
//    DWORD major, minor;
//    RtlGetNtVersionNumbers(&major, &minor, &g_buildNumber);
//    g_buildNumber &= ~0xF0000000;
//    if (major == 10 && minor == 0 && 17763 <= g_buildNumber &&
//        g_buildNumber <= 18363) // Windows 10 1809 10.0.17763 - 1909 10.0.18363
//    {
//      HMODULE hUxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
//      if (hUxtheme) {
//        _OpenNcThemeData = reinterpret_cast<fnOpenNcThemeData>(GetProcAddress(hUxtheme, MAKEINTRESOURCEA(49)));
//        _RefreshImmersiveColorPolicyState = reinterpret_cast<fnRefreshImmersiveColorPolicyState>(
//          GetProcAddress(hUxtheme, MAKEINTRESOURCEA(104)));
//        _GetIsImmersiveColorUsingHighContrast = reinterpret_cast<fnGetIsImmersiveColorUsingHighContrast>(
//          GetProcAddress(hUxtheme, MAKEINTRESOURCEA(106)));
//        _ShouldAppsUseDarkMode =
//          reinterpret_cast<fnShouldAppsUseDarkMode>(GetProcAddress(hUxtheme, MAKEINTRESOURCEA(132)));
//        _AllowDarkModeForWindow =
//          reinterpret_cast<fnAllowDarkModeForWindow>(GetProcAddress(hUxtheme, MAKEINTRESOURCEA(133)));
//
//        auto ord135 = GetProcAddress(hUxtheme, MAKEINTRESOURCEA(135));
//        if (g_buildNumber < 18334)
//          _AllowDarkModeForApp = reinterpret_cast<fnAllowDarkModeForApp>(ord135);
//        else
//          _SetPreferredAppMode = reinterpret_cast<fnSetPreferredAppMode>(ord135);
//
//        //_FlushMenuThemes = reinterpret_cast<fnFlushMenuThemes>(GetProcAddress(hUxtheme, MAKEINTRESOURCEA(136)));
//        _IsDarkModeAllowedForWindow =
//          reinterpret_cast<fnIsDarkModeAllowedForWindow>(GetProcAddress(hUxtheme, MAKEINTRESOURCEA(137)));
//
//        if (_OpenNcThemeData && _RefreshImmersiveColorPolicyState && _ShouldAppsUseDarkMode &&
//            _AllowDarkModeForWindow && (_AllowDarkModeForApp || _SetPreferredAppMode) &&
//            //_FlushMenuThemes &&
//            _IsDarkModeAllowedForWindow) {
//          g_darkModeSupported = true;
//
//          AllowDarkModeForApp(true);
//          _RefreshImmersiveColorPolicyState();
//
//          g_darkModeEnabled = _ShouldAppsUseDarkMode() && !IsHighContrast();
//
//          FixDarkScrollBar();
//        }
//      }
//    }
//  }
//}
//
//BOOL IsFontInstalled(const wchar_t *fontName)
//{
//  if (fontName)
//  {
//
//  }
//}