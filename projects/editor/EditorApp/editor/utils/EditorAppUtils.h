#pragma  once
#include <vector>
namespace editor_app {
  typedef struct _tagGitBranchInfo
  {
    ZwStringW repoPath;
    ZwStringW headPath;
    std::vector<ZwStringW> srcPaths; // 一个分支可对应多个目录
    ZwStringA branchName;
    ZwStringW formatBranchName;
    FILETIME  writeTime;
    int64_t   lastRemoteSyncTime = 0;
    int64_t localSyncTime      = 0;
    int64_t branchSyncTime      = 0;
    int64_t lastAccessTime      = 0;
    int ahead = 0;
    int behind = 0;
    bool hasLocalModify = false;
    bool inSyncRemote = false;
    bool inSyncLocal  = false;
  }GitBranchInfo;

  void  PrintBuffer(wchar_t* pBuffer, int len, int maxPrintLen = INT_MAX);
  int   BitToIndex(int val);
  BOOL  IsWhiteChar(wchar_t val);
  void  SwapPiont(POINT& p1, POINT& p2);
  BOOL  IsPointEqual(POINT& p1, POINT& p2);
  int   GetWCharWidth(wchar_t* pStr, int len);
  void  OrderPiontSmallToBig(POINT& p1, POINT& p2);
  int   IsPlainText(unsigned char* pData, int len, const TCHAR* lpszPath);
  int   IsBinFile(unsigned char* pData, int len, const TCHAR* lpszPath);
  int   IsBinFileByExt(const TCHAR* lpszPath, int pathLen);
  int   CheckSupportFile(const TCHAR* lpszPath);
  void  ClearNote(char* lpszFile, char* lpszOutFile);
  int   GetInputCodePage();
  void  ComboRegion(const ZwPoint& src, const ZwPoint& src2,
    ZwPoint& dest1, ZwPoint& dest2, BOOL insert);
  unsigned GetCtrlKeyState();
  int  GenLineFormat(int len, char* lineFormat, char* linePad);
  void InsertAdjustLineCol(const POINT& p1, const POINT& p2, ZwPoint& outPt);
  BOOL DeleteAdjustLineCol(const POINT& p1, const POINT& p2, ZwPoint& outPt);
  std::string GetGitBranchName(const std::wstring& gitHeadFile);
  bool GetGitRepoFromPath(const ZwStringW& srcPath, std::unique_ptr<GitBranchInfo>&branchInfo);
  bool GetGitRepoFromPathCached(const ZwStringW& srcPath, std::unique_ptr<GitBranchInfo>&branchInfo);
  color FromColor(uint32_t color);
  std::wstring GetNoNameFilePath(const wchar_t* szExt);
  bool IsEditorTmpFilePath(const std::wstring& path);
  bool IsNoNameFilePath(const std::wstring& path);
}