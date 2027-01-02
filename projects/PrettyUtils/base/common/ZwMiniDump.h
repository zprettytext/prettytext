#pragma once
#pragma comment(lib, "dbghelp.lib")

class PRETTYTEXT_CLASS ZwMiniDump
{
public:
  typedef std::function<void()> CleanupFunction;
  
  ZwMiniDump(const std::wstring &szAppName, bool useMiniDump);
  ~ZwMiniDump();
  void EnableDump();
  
  void SetRestartCleanupFunction(const CleanupFunction &cleanupFunc);

  // Runs the registered cleanup once and clears it. A restart uses this to
  // release process-wide resources (such as the single-instance lock) before
  // the fresh instance is started.
  static void RunRestartCleanup();

  // Development aid: keep the raw .dmp on disk instead of compressing it and
  // offering to upload, so a crash can be analyzed locally. Driven by the
  // "debug.keep_raw_dump" setting.
  static void SetKeepRawDump(bool keep);
private:
  static LONG ApplicationCrashHandler(EXCEPTION_POINTERS *pException);
  static std::wstring CreateDumpFile(LPCWSTR lpstrDumpFilePathName, EXCEPTION_POINTERS *pException);
  static CleanupFunction s_cleanupFunction;
  static bool s_keepRawDump;
};