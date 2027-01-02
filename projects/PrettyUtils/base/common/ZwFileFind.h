#pragma  once
#include <queue>



enum FILE_FIND_MESSAGE
{  
  FILE_STATUS_FILEFIND_START      = 1<<0
  ,FILE_STATUS_FILEFIND_END       = 1<<1
  ,FILE_STATUS_CONTENTFIND_SRART  = 1<<3
  ,FILE_STATUS_CONTENTFIND_END    = 1<<4
  ,FILE_STATUS_CONTENTFIND_FILE   = 1<<5
}; 

enum FILE_FIND_STATUS
{  
  FILE_FIND_STATUS_EXIT =             1<<0,
  FILE_FIND_STATUS_WILDCARDMODE =     1<<1,
  FILE_FIND_STATUS_FILETYPE_FILTER =  1<<2,
  FILE_FIND_STATUS_FILENAME_FILTER =  1<<3,
  FILE_FIND_STATUS_IGNORE_SVNGITHG =  1<<4,
  FILE_FIND_STATUS_RETURN_DIR =       1<<5,
  FILE_FIND_STATUS_IGNORE_HIDEN =     1<<6,
}; 

class PRETTYTEXT_CLASS ZwFileTypeFiler
{

public:
  void Reset()
  {
    _valid = FALSE;
    memset(_arrayFilter, 0, sizeof(_arrayFilter));
  }

  BOOL SetFileTypeFilter(const wchar_t* szText)
  {
    Reset();
    std::wstring text(szText);
    if (text.empty() || wcsstr(szText, L"*.*") != NULL) return FALSE;
    int len = (int)wcslen(szText);
    int index = 0;
    int k = 1;
    for (int i = 0; i < len; i++)
    {
      if (szText[i] == L'*') continue;

      if (szText[i] != L';')
      {
        _arrayFilter[index][k++] = szText[i];
      }
      else
      {
        _arrayFilter[index][0] = k - 1;
        _arrayFilter[index++][k] = 0;
        k = 1;
      }
    }
    if (k > 0)
    {
      _arrayFilter[index][0] = k - 1;
      _arrayFilter[index++][k] = 0;
    }
    _valid = index > 0;
    return _valid;
  }

  BOOL CheckFileType(const wchar_t* fileName)
  {
    BOOL bSearch = FALSE;

    if (_valid)
    {
      int len = (int)wcslen(fileName);
      int is_find = 0;
      int temp = 0;

      for (int i = 0; _arrayFilter[i][0] != 0; i++)
      {
        is_find = 1;
        temp = _arrayFilter[i][0];
        for (int j = temp; j > 0; j--)
        {
          if (fast_toupper(fileName[len - j]) != fast_toupper(_arrayFilter[i][temp - j + 1]))
          {
            is_find = 0;
            break;
          }
        }
        if (is_find == 1)
        {
          bSearch = TRUE;
          break;
        }
      }
    }
    else
    {
      bSearch = TRUE;
    }

    return bSearch;

  }

private:
  BOOL    _valid = FALSE;
  TCHAR   _arrayFilter[32][16] = {0};
};


typedef struct tagPathInfo{
  std::wstring path;
  void *pData = nullptr;
}p_path_info;
bool operator<(p_path_info a, p_path_info b);
class PRETTYTEXT_CLASS ZwFileFind
{
public:
  ZwFileFind()
  {

  }

  void Reset()
  {
    _statusSearch.Reset();
    _fileTypeFilter.Reset();
  }

  BOOL IsNeedSearchDir(WIN32_FIND_DATA &file);
  void DoFind(BOOL bRecursion = TRUE);
  void DoFindEx(BOOL bRecursion = TRUE);
  void AddDir(const wchar_t *lpszDir);
  void AddDirEx(const wchar_t *lpszDir,void* pData);
  void SetFileNameFilter(const wchar_t *lpszDir);
  void SetExitFlag(BOOL bExit);
public:
   std::priority_queue<std::wstring, std::vector<std::wstring>,std::greater<std::wstring> > _dirs;
   std::priority_queue<p_path_info> _exDirs;
   std::wstring  _mask;
   std::function<intptr_t(std::wstring&, WIN32_FIND_DATA*, int)> _findCallback;
   std::function<intptr_t(p_path_info&, WIN32_FIND_DATA*)> _findCallbackEx;
   DWORD   _resultNumber = 0;
   ZwStatus _statusSearch;
   ZwFileTypeFiler _fileTypeFilter;
};
