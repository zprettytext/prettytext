#pragma  once
PRETTYTEXT_CLASS BOOL OpenFolderAndSelectFile(const TCHAR* lpszFilePath );  
// One entry of the encoding list offered by the save dialog. UTF-8 appears
// twice (with and without BOM) instead of getting a checkbox: the dialog cannot
// grey a control out while it is open, so every entry has to be a valid choice
// on its own.
struct SaveFileEncoding
{
  int          codePage = 0;
  std::wstring name;
  bool         hasBom = false;
};

// Encoding dropdown state for ShowSaveFileDialog(). An empty list leaves the
// dialog unchanged.
struct SaveFileEncodingChoice
{
  std::vector<SaveFileEncoding> encodings;
  std::wstring                  title;         // group label, e.g. "Encoding"
  int                           codePage = 0;  // in: preselected, out: chosen
  bool                          hasBom   = false;
};

PRETTYTEXT_CLASS std::wstring ShowSaveFileDialog(const std::wstring& path, const std::map<std::string, std::string>& fileTypes, HWND mainWin,
                                                 SaveFileEncodingChoice* encoding = nullptr);
PRETTYTEXT_CLASS std::vector<std::wstring> OpenSelectFileDlgAndSelectFile(const std::wstring& path, const std::map<std::string, std::string>& fileTypes, bool allowMultiSelect, HWND mainWin);
PRETTYTEXT_CLASS bool IsFileNameValid(const TCHAR* FileName);
PRETTYTEXT_CLASS void DoMessageLoop();
PRETTYTEXT_CLASS int  IsFileWriteTimeNewA(const char* szPath1,const char* szPath2);
PRETTYTEXT_CLASS BOOL ZwSelectFolder(std::wstring &path);
PRETTYTEXT_CLASS void BringToFront(HWND hwnd);
//PRETTYTEXT_CLASS BOOL GetFileContent(const wchar_t* path, ZwStringA& fileData); 
PRETTYTEXT_CLASS BOOL IsFileModify(const wchar_t* path, FILETIME& oldFileTime); 
PRETTYTEXT_CLASS BOOL GetFileUpdateTime(const wchar_t* path, FILETIME &oldFileTime);
PRETTYTEXT_CLASS void SetThreadName(DWORD dwThreadID, const char* threadName);
PRETTYTEXT_CLASS bool IsCtrlKeyPressed();
PRETTYTEXT_CLASS std::wstring GetAppDataFolderSubPath(const std::wstring& subPathName, bool createIsNotExist = false);
PRETTYTEXT_CLASS std::wstring GetAppDataFolderPath();
PRETTYTEXT_CLASS std::wstring GetExePath();
PRETTYTEXT_CLASS time_t FileTimeToUnixTime(const FILETIME& ft);
PRETTYTEXT_CLASS int64_t GetFileLastWriteTime(const std::wstring& fileName);
PRETTYTEXT_CLASS time_t NowToUnixTime();
PRETTYTEXT_CLASS int64_t GetFileLength(const std::wstring& filePath);
PRETTYTEXT_CLASS bool EnsureDirectoryExists(const std::wstring& filePath);
PRETTYTEXT_CLASS void GetFilesRecursive(const std::wstring& directory, std::vector<std::wstring>& files);
PRETTYTEXT_CLASS int CalculateMatchDegree(const std::string& text, const std::string& pattern);
PRETTYTEXT_CLASS std::vector<int> GetMatchIndices(const std::string& text, const std::string& pattern);