#include "stdafx.h"
#include "ZwMiniDump.h"
#include <zstd.h>
#include <Shlobj.h>
#include <DbgHelp.h>
#include "PrettyUtils/PrettyVersion.h"



static std::wstring sAppName;
static bool _useMiniDump = true;
ZwMiniDump::CleanupFunction ZwMiniDump::s_cleanupFunction = nullptr;
bool ZwMiniDump::s_keepRawDump = false;
ZwMiniDump::ZwMiniDump(const std::wstring &appName, bool useMiniDump)
{
  sAppName = appName;
  _useMiniDump = useMiniDump;
}

ZwMiniDump::~ZwMiniDump()
{}

void ZwMiniDump::EnableDump()
{
  SetUnhandledExceptionFilter((LPTOP_LEVEL_EXCEPTION_FILTER) ApplicationCrashHandler);
}

void ZwMiniDump::SetRestartCleanupFunction(const CleanupFunction &cleanupFunc)
{
  s_cleanupFunction = cleanupFunc;
}

void ZwMiniDump::RunRestartCleanup()
{
  if (s_cleanupFunction)
  {
    s_cleanupFunction();
    s_cleanupFunction = nullptr;
  }
}

void ZwMiniDump::SetKeepRawDump(bool keep)
{
  s_keepRawDump = keep;
}

LONG ZwMiniDump::ApplicationCrashHandler(EXCEPTION_POINTERS* pException)
{
  if (IsDebuggerPresent()) {
    return EXCEPTION_CONTINUE_SEARCH;
  }

  ZwStringW szDumpFile;
  std::wstring filePath = GetAppDataFolderSubPath(L"dump");

 
  SYSTEMTIME st;
  GetLocalTime(&st);
  szDumpFile.Format(_T("%s\\%s_%s_%04d%02d%02d_%02d%02d%02d.dmp"), filePath.c_str(), sAppName.c_str(), _T(BIN_VERSION), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);


  // Create dump file
  auto outDumpPath =  CreateDumpFile(szDumpFile.c_str(), pException);
  if (outDumpPath.empty())
  {
    return EXCEPTION_CONTINUE_SEARCH;
  }

  // Development mode keeps the raw dump for local analysis: never prompt, which
  // would delete the file on "No".
  if (!s_keepRawDump) {
    ZwStringW szMsg;
    szMsg.Format(
      _T("%s has crashed.\n\nWould you like to upload the crash dump file to help us improve the software?"),
      sAppName.c_str());

    int userChoice = MessageBox(NULL, szMsg.c_str(), _T("Application Crash"), MB_ICONERROR | MB_YESNO | MB_DEFBUTTON1);

    if (userChoice != IDYES) {
      DeleteFile(outDumpPath.c_str());
    }
  }
  RunRestartCleanup();

  if (GetCurrentProcessRunTimeMs() > 10*1000)
  {
      RestartApplication();
  }
  
  return EXCEPTION_EXECUTE_HANDLER;
}

//void ZwMiniDump::CreateDumpFile(LPCWSTR strPath, EXCEPTION_POINTERS *pException)
//{
//  
//	HANDLE hDumpFile = CreateFile(strPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
//
//	MINIDUMP_EXCEPTION_INFORMATION dumpInfo;
//	dumpInfo.ExceptionPointers = pException;
//	dumpInfo.ThreadId = GetCurrentThreadId();
//	dumpInfo.ClientPointers = TRUE;
//
//	MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hDumpFile, (MINIDUMP_TYPE)(MiniDumpWithFullMemory|MiniDumpWithDataSegs), &dumpInfo, NULL, NULL);
//	CloseHandle(hDumpFile);
//}

std::wstring ZwMiniDump::CreateDumpFile(LPCWSTR strPath, EXCEPTION_POINTERS *pException)
{
  HANDLE hDumpFile = CreateFileW(strPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (hDumpFile == INVALID_HANDLE_VALUE)
    return {};

  MINIDUMP_EXCEPTION_INFORMATION dumpInfo;
  dumpInfo.ExceptionPointers = pException;
  dumpInfo.ThreadId          = GetCurrentThreadId();
  dumpInfo.ClientPointers    = TRUE;

  /*if (!_useMiniDump)
  {
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hDumpFile,
      (MINIDUMP_TYPE)(MiniDumpWithFullMemory | MiniDumpWithDataSegs), &dumpInfo, NULL, NULL);
  }
  else*/
  {
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hDumpFile,
      (MINIDUMP_TYPE)(MiniDumpWithDataSegs |
                      MiniDumpWithHandleData |
                      MiniDumpWithThreadInfo |
                      MiniDumpWithUnloadedModules |
                      MiniDumpWithIndirectlyReferencedMemory |
                      MiniDumpWithFullMemoryInfo |
                      MiniDumpWithAvxXStateContext),
      &dumpInfo, NULL, NULL);
  }
 
  CloseHandle(hDumpFile);

  // Keep the raw minidump (no zstd) so it can be opened directly in a debugger.
  if (s_keepRawDump) {
    return strPath;
  }

  std::ifstream inFile(strPath, std::ios::binary | std::ios::ate);
  if (!inFile)
    return {};

  std::streamsize inSize = inFile.tellg();
  inFile.seekg(0, std::ios::beg);
  std::vector<char> inBuffer(inSize);
  if (!inFile.read(inBuffer.data(), inSize))
    return {};
  inFile.close();


  size_t maxCompressedSize = ZSTD_compressBound(inSize);
  std::vector<char> outBuffer(maxCompressedSize);

  size_t compressedSize = ZSTD_compress(outBuffer.data(), maxCompressedSize, inBuffer.data(), inSize,
    ZSTD_btultra2); 
  if (ZSTD_isError(compressedSize))
    return {};

  std::wstring zstPath(strPath);
  zstPath += L".zst";

  std::ofstream outFile(zstPath, std::ios::binary);
  outFile.write(outBuffer.data(), compressedSize);
  outFile.close();

  DeleteFileW(strPath);
  return zstPath;
}