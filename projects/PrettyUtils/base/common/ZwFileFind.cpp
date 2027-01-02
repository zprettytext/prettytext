#include "stdafx.h"
#include "ZwFileFind.h"
#include <shlwapi.h>

bool operator<(p_path_info a, p_path_info b)
{
    return a.path.compare(b.path) < 0;
}



BOOL ZwFileFind::IsNeedSearchDir(WIN32_FIND_DATA& file)
{
    BOOL bSearch = FALSE;
    do
    {
        if (wcscmp(file.cFileName, L".") == 0) break;
        if (wcscmp(file.cFileName, L"..") == 0) break;

        if (_statusSearch.GetStatus(FILE_FIND_STATUS_IGNORE_SVNGITHG))
        {
            if (wcscmp(file.cFileName, L".git") == 0)
                break;
            else if (wcscmp(file.cFileName, L".svn") == 0)
                break;
            else if (wcscmp(file.cFileName, L".hg") == 0)
                break;
            else if (wcscmp(file.cFileName, L"node_modules") == 0)
            {
                break;
            }
        }

        bSearch = TRUE;
    } while (0);

    return bSearch;
}

void ZwFileFind::DoFind(BOOL bRecursion)
{
    HANDLE finder;
    WIN32_FIND_DATA file;

    std::wstring path;
    _resultNumber = 0;

    do {
        path = _dirs.top();
        _dirs.pop();

        if (path[path.size() - 1] != L'\\')  path += L"\\";


        std::wstring mask = path + L"*";
        if (INVALID_HANDLE_VALUE != (finder = FindFirstFileEx(mask.c_str(), FindExInfoStandard, &file, FindExSearchNameMatch, NULL, 0)))
        {
            do
            {
                if (!(file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    if (_fileTypeFilter.CheckFileType(file.cFileName))
                    {
                        BOOL bMatch = TRUE;
                        if (_statusSearch.GetStatus(FILE_FIND_STATUS_FILENAME_FILTER))
                        {
                            if (_statusSearch.GetStatus(FILE_FIND_STATUS_WILDCARDMODE))
                            {
                                if (0 != rk_fnmatch(_mask.c_str(), file.cFileName, 0)) bMatch = FALSE;
                            }
                            else
                            {
                                if (StrStrI(file.cFileName, _mask.c_str()) == NULL)   bMatch = FALSE;
                            }
                        }

                        if (bMatch)
                        {
                            _resultNumber++;
                            _findCallback(path, &file, _resultNumber);
                        }
                    }
                }
                else
                {
                    if (_statusSearch.GetStatus(FILE_FIND_STATUS_RETURN_DIR))
                    {
                        _resultNumber++;
                        _findCallback(path, &file, _resultNumber);
                    }

                    if (bRecursion && IsNeedSearchDir(file)) {
                        _dirs.push(path + file.cFileName);
                    }
                }

            } while (!_statusSearch.GetStatus(FILE_FIND_STATUS_EXIT) && FindNextFile(finder, &file));
            FindClose(finder);
        }

    } while (!_statusSearch.GetStatus(FILE_FIND_STATUS_EXIT) && !_dirs.empty());

    while (!_dirs.empty()) _dirs.pop();
}

void ZwFileFind::DoFindEx(BOOL bRecursion)
{
    HANDLE finder;
    WIN32_FIND_DATA file;

    p_path_info path;
    _resultNumber = 0;

    do {
        path = _exDirs.top();
        _exDirs.pop();
        if (path.path[path.path.size() - 1] != L'\\')  path.path += L"\\";


        std::wstring mask = path.path + L"*";
        if (INVALID_HANDLE_VALUE != (finder = FindFirstFileEx(mask.c_str(), FindExInfoStandard, &file, FindExSearchNameMatch, NULL, 0)))
        {
            do {
                if (!(file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    if ((file.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)
                        && _statusSearch.GetStatus(FILE_FIND_STATUS_IGNORE_HIDEN))
                    {
                        continue;
                    }

                    if (_fileTypeFilter.CheckFileType(file.cFileName)) {
                        BOOL bMatch = TRUE;
                        if (_statusSearch.GetStatus(FILE_FIND_STATUS_FILENAME_FILTER)) {
                            if (_statusSearch.GetStatus(FILE_FIND_STATUS_WILDCARDMODE)) {
                                if (0 != rk_fnmatch(_mask.c_str(), file.cFileName, 0))
                                    bMatch = FALSE;
                            }
                            else {
                                if (StrStrI(file.cFileName, _mask.c_str()) == NULL)
                                    bMatch = FALSE;
                            }
                        }

                        if (bMatch) {
                            _resultNumber++;
                            _findCallbackEx(path, &file);
                        }
                    }
                }
                else {
                    p_path_info pathInfo;
                    bool isNeedSearchDir = IsNeedSearchDir(file);
                    if (isNeedSearchDir) {
                        if (_statusSearch.GetStatus(FILE_FIND_STATUS_RETURN_DIR)) {
                            _resultNumber++;
                            pathInfo.pData = (void*)_findCallbackEx(path, &file);
                        }

                        if (bRecursion) {
                            pathInfo.path = path.path + file.cFileName;
                            _exDirs.push(pathInfo);
                        }
                    }
                }
            } while (!_statusSearch.GetStatus(FILE_FIND_STATUS_EXIT) && FindNextFile(finder, &file));
            FindClose(finder);
        }

    } while (!_statusSearch.GetStatus(FILE_FIND_STATUS_EXIT) && !_exDirs.empty());

    while (!_exDirs.empty()) _exDirs.pop();
}

void ZwFileFind::AddDirEx(const wchar_t* lpszDir, void* pData)
{
    p_path_info pathInfo;
    pathInfo.path = lpszDir;
    pathInfo.pData = pData;
    _exDirs.push(pathInfo);
}
void ZwFileFind::AddDir(const wchar_t* lpszDir)
{
    _dirs.push(lpszDir);
}
void ZwFileFind::SetFileNameFilter(const wchar_t* lpszDir)
{
    if (lpszDir == NULL || wcslen(lpszDir) == 0) return;

    if (wcsstr(lpszDir, L"*") || wcsstr(lpszDir, L"?"))
    {
        _statusSearch.SetStatus(FILE_FIND_STATUS_WILDCARDMODE);
    }
    _mask = lpszDir;

    _statusSearch.SetStatus(FILE_FIND_STATUS_FILENAME_FILTER);
}
void ZwFileFind::SetExitFlag(BOOL bExit)
{
    _statusSearch.SetStatus(FILE_FIND_STATUS_EXIT);
}

