#include "stdafx.h"
#include "EditorAppUtils.h"
#include <wil/Resource.h>
#include <map>
namespace editor_app {
    using namespace std;
    void SwapPiont(POINT& p1, POINT& p2)
    {
        POINT tmp = p1;
        p1 = p2;
        p2 = tmp;
    }

    void OrderPiontSmallToBig(POINT& p1, POINT& p2)
    {
        if (ComparePoint(p1, p2) > 0)
        {
            SwapPiont(p1, p2);
        }
    }

    BOOL  IsPointEqual(POINT& p1, POINT& p2)
    {
        return p1.x == p2.x && p1.y == p2.y;
    }
    void PrintBuffer(wchar_t* pBuffer, int len, int maxPrintLen)
    {
        if (len > 0)
        {
            int print_len = len;
            if (print_len > maxPrintLen) print_len = maxPrintLen;


            wchar_t* pTemp = (wchar_t*)malloc((print_len + 1) * sizeof(wchar_t));
            memcpy(pTemp, pBuffer, print_len * sizeof(wchar_t));
            pTemp[print_len] = 0;
            _tprintf(L"%s\n", pTemp);
        }
    }
    int   BitToIndex(int val)
    {
        int nRet = 0;
        while (val != 0)
        {
            nRet++;
            val >>= 1;
        }
        return nRet;
    }

    BOOL IsWhiteChar(wchar_t val)
    {
        return val == L' ' || val == L'\t';
    }

    int GetWCharWidth(wchar_t* pStr, int len)
    {
        int ret = 0;

        for (int i = 0; i < len; i++)
        {
            ret += 1;
            if (pStr[i] >= 256)  ret += 1;
        }
        return ret;
    }


    typedef struct _tagFileTypeDetectInfo {
        char  feature_data[32];
        TCHAR ext[8];
        int   len;
    } p_file_type_detect_info;

    typedef struct _tagFileExtDetectInfo {
        TCHAR ext[8];
        int   len;
    } p_file_ext_detect_info;


    int IsPlainText(unsigned char* pData, int len, const TCHAR* lpszPath)
    {
        int ret = 1;


        if (len > 8192)  len = 8192;

        static p_file_type_detect_info file_info[] =
        {
          {"\xFF\xD8\xFF\xE1",L".jpg",4}, //jpg
          {"\x89\x50\x4E\x47",L".png",4}, //png
          {"\x47\x49\x46\x38",L".gif",4}, //gif
          {"\x49\x49\x2A\x00",L".jpg",4},
          {"\x42\x4D",L"bmp",2},         //bmp
          {"\x25\x50\x44\x46\x2D\x31\x2E",L".pdf",7}, //pdf
          {"\x1F\x8B\x08",L"gz",3}, //gz
          {"\x00\x03\x00\x07\x00",L".sbr",5}, //sbr
          {"\x21\x3c\x61\x72\x63\x68",L".lib",6}, //lib
        };

        for (int i = 0; i < sizeof(file_info) / (sizeof(p_file_type_detect_info)); i++)
        {
            if (memcmp(file_info[i].feature_data, pData, file_info[i].len) == 0)
            {
                if (StrStrIW(lpszPath, file_info[i].ext) != NULL)
                {
                    ret = -1;
                    break;
                }
            }
        }

        if (ret > 0)
        {
            int* pInt = NULL;
            for (int i = 0; i < len; i++)
            {
                if (pData[i] != 0) continue;
                pInt = (int*)(pData + i);
                if (*pInt == 0)
                {
                    ret = -1;
                    break;
                }
            }
        }

        //for (int i = 0; i < len; i++)
        //{ 
        //  //if ((pData[i] <= 6) || (pData[i] >= 14 && pData[i] <= 31))  
        //  if (pData[i]< 32 && pData[i] != 9 && pData[i]!= 10 && pData[i] != 13 /*&& pData[i] != 0*/) 
        //  {
        //    ret = -1;  
        //    break;
        //  }
        //}  

        return ret;
    }



    int IsBinFile(unsigned char* pData, int len, const TCHAR* lpszPath)
    {
        int ret = FALSE;


        if (len > 8192)  len = 8192;

        static p_file_type_detect_info file_info[] =
        {
          {"\xFF\xD8\xFF\xE1",L".jpg",4}, //jpg
          {"\x89\x50\x4E\x47",L".png",4}, //png
          {"\x47\x49\x46\x38",L".gif",4}, //gif
          {"\x49\x49\x2A\x00",L".jpg",4},
          {"\x42\x4D",L"bmp",2},         //bmp
          {"\x25\x50\x44\x46\x2D\x31\x2E",L".pdf",7}, //pdf
          {"\x1F\x8B\x08",L"gz",3}, //gz
          {"\x00\x03\x00\x07\x00",L".sbr",5}, //sbr
          {"\x21\x3c\x61\x72\x63\x68",L".lib",6}, //lib
        };

        for (int i = 0; i < sizeof(file_info) / (sizeof(p_file_type_detect_info)); i++)
        {
            if (memcmp(file_info[i].feature_data, pData, file_info[i].len) == 0)
            {
                if (StrStrIW(lpszPath, file_info[i].ext) != NULL)
                {
                    ret = TRUE;
                    break;
                }
            }
        }

        if (!ret)
        {
            for (int i = 0; i < len - 1; i++)
            {
                if (pData[i] == 0 && pData[i + 1] == 0)
                {
                    ret = TRUE;
                    break;
                }
            }
        }


        return ret;
    }


    int IsBinFileByExt(const TCHAR* lpszPath, int pathLen)
    {
        int ret = FALSE;

        static p_file_ext_detect_info file_info[] =
        {
          {L".jpg",4},
          {L".png",4},
          {L".gif",4},
          {L".jpg",4},
          {L".bmp",4},
          {L".pdf",4},
          {L".gz",3},
          {L".sbr",4},
          {L".lib",4},
          {L".obj",4},
          {L".ncb",4},
          {L".pdb",4},
          {L".sbr",4},
          {L".db",3},
          {L".ipch",5},
          {L".mp3",4},
          {L".mp4",4},
        };

        for (int i = 0; i < sizeof(file_info) / (sizeof(p_file_ext_detect_info)); i++)
        {
            if (StrStrIW(lpszPath + pathLen - file_info[i].len, file_info[i].ext) != NULL)
            {
                ret = TRUE;
                break;
            }

        }

        return FALSE;
    }

    int CheckSupportFile(const TCHAR* lpszPath)
    {
        int bRet = 0;

        WIN32_FILE_ATTRIBUTE_DATA lpinf;
        ;

        /* ZwStringA str(lpszPath);
         ZwFile file;
         char buffer[4096];
         int len =  file.getcontent(str.GetBuffer(),buffer,4096);*/

        if (!GetFileAttributesEx(lpszPath, GetFileExInfoStandard, &lpinf))
        {
            /*if (IsPlainText((unsigned char*)buffer,len,lpszPath) < 0)
            {
              ZwTlsSetLastError(ZWERR_NOSUPPORT_FILETYPE);
              bRet = ZWERR_NOSUPPORT_FILETYPE;
            }
          }
          else
          {*/
            ZwTlsSetLastError(ZWERR_PATH_NON_EXIST);
            bRet = ZWERR_PATH_NON_EXIST;
        }

        return bRet;
    }


    void ClearNote(char* lpszFile, char* lpszOutFile)
    {
        ifstream infile(lpszFile, ios::in);
        ofstream outfile;

        string Text = "";
        string Line = "";

        int Flag = 0;
        int index = 0;
        int pos1, pos2;


        if (!infile.is_open())
        {
            cout << "open file Error" << endl;
            return;
        }
        while (getline(infile, Line))
        {
            Text.append(Line);
            Text.append("\n");
        }
        //cout<<Text;  
        index = 0;
        while (Text[index])
        {
            if (Text[index] == '"')
            {
                index++;
                while (Text[index])
                {
                    if (Text[index] == '"' && index > 0 && Text[index - 1] != '\\')
                        break;
                    index++;
                }
            }

            if (Text[index] == '/' && Text[index + 1] == '*')
            {
                pos1 = index;
                pos2 = (int)Text.find("*/", pos1);
                Text.erase(pos1, pos2 - pos1 + 2);
            }

            if (Text[index] == '/' && Text[index + 1] == '/')
            {
                pos1 = index;
                pos2 = (int)Text.find('\n', pos1);
                Text.erase(pos1, pos2 - pos1);
            }
            index++;

        }
        //cout<<"==================after delete note==================="<<endl;  
        /**/   // cout<<Text; 

        outfile.open(lpszOutFile, ios::out | ios::trunc);

        if (!outfile.is_open())
        {
            cout << "open file Error" << endl;
            return;
        }
        outfile << Text;
    }

    int GetInputCodePage()
    {
        HKL inputLocale = ::GetKeyboardLayout(0);
        LANGID inputLang = LOWORD(inputLocale);
        char sCodePage[10];
        int res = ::GetLocaleInfoA(MAKELCID(inputLang, SORT_DEFAULT),
            LOCALE_IDEFAULTANSICODEPAGE, sCodePage, sizeof(sCodePage));
        if (!res)
            return 0;
        return atoi(sCodePage);
    }

    void ComboRegion(const ZwPoint& newSmall, const ZwPoint& newBig,
        ZwPoint& orgSmall, ZwPoint& orgBig, BOOL insert)
    {
        ZwPoint outSmall;
        ZwPoint outBig;

        if (insert)
        {
            //new < org
            if (ComparePoint(newSmall, orgSmall) < 0) {
                outSmall = newSmall;
                outBig.y = orgBig.y + newBig.y - newSmall.y;
                if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
                    outBig.x = orgBig.x + newBig.x - newSmall.x;
                }
                else {
                    outBig.x = orgBig.x;
                }
            }
            else if (ComparePoint(orgBig, newSmall) < 0) {
                //new > org
                outSmall = orgSmall;
                outBig = newBig;
            }
            else
            {
                //new in org
                outSmall = orgSmall;
                outBig.y = orgBig.y + newBig.y - newSmall.y;
                if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
                    outBig.x = orgBig.x + newBig.x - newSmall.x;
                }
                else {
                    outBig.x = orgBig.x;
                }
            }
        }
        else
        {
            // new < org
            if (ComparePoint(newSmall, orgSmall) < 0) {
                outSmall = newSmall;
                outBig.y = orgBig.y - (newBig.y - newSmall.y);
                if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
                    outBig.x = orgBig.x - (newBig.x - newSmall.x);
                }
                else {
                    outBig.x = orgBig.x;
                }
            }
            else if (ComparePoint(orgBig, newSmall) < 0) {
                // new > org
                outSmall = orgSmall;
                outBig = newSmall;
            }
            else {
                // new in org
                outSmall = orgSmall;
                outBig.y = orgBig.y - (newBig.y - newSmall.y);
                if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
                    outBig.x = orgBig.x - (newBig.x - newSmall.x);
                }
                else {
                    outBig.x = orgBig.x;
                }
            }
        }

        orgSmall = outSmall;
        orgBig = outBig;
    }

    unsigned GetCtrlKeyState()
    {
        unsigned ret = 0;

        if (::GetKeyState(VK_CONTROL) & 0x8000)
            ret |= CTRLKEY_STATE_CTRL;
        if (::GetKeyState(VK_SHIFT) & 0x8000)
            ret |= CTRLKEY_STATE_SHIFT;
        if (::GetKeyState(VK_MENU) & 0x8000)
            ret |= CTRLKEY_STATE_ALT;

        return ret;
    }

    int GenLineFormat(int len, char* lineFormat, char* linePad)
    {
        int linesLen = 0;
        int dlen = GetDecWide(len);
        sprintf_s(lineFormat, 32, "  %%0%dd:", dlen);
        if (linePad)
        {
            linesLen = dlen + 3;
            for (int i = 0; i < linesLen; i++) {
                linePad[i] = '\x20';
            }
            linePad[linesLen] = 0;
        }
        return linesLen;
    }

    int CALLBACK metafileproc(HDC, HANDLETABLE*, const ENHMETARECORD* record,
        int, LPARAM logfont)
    {
        if (record->iType == EMR_EXTCREATEFONTINDIRECTW)
        {
            auto ptr = (const EMREXTCREATEFONTINDIRECTW*)record;
            wcscpy_s((wchar_t*)logfont, 32, ptr->elfw.elfLogFont.lfFaceName);
        }
        return 1;
    }

    //bool GetFallbackFont(HDC hDC, const wchar_t *str, HFONT cufFont, wchar_t *outPutFont)
    //{
    //  auto metafile_hdc = CreateEnhMetaFile(NULL, NULL, NULL, NULL);
    //  SelectObject(metafile_hdc, cufFont);
    //
    //  SCRIPT_STRING_ANALYSIS ssa;
    //  ScriptStringAnalyse(metafile_hdc, str, (int)wcslen(str), 0, -1,
    //    SSA_METAFILE | SSA_FALLBACK | SSA_GLYPHS | SSA_LINK,
    //    0, NULL, NULL, NULL, NULL, NULL, &ssa);
    //  ScriptStringOut(ssa, 0, 0, 0, NULL, 0, 0, FALSE);
    //  ScriptStringFree(&ssa);
    //
    //  outPutFont[0] = 0;
    //  auto hmetafile = CloseEnhMetaFile(metafile_hdc);
    //  EnumEnhMetaFile(0, hmetafile, metafileproc, outPutFont, NULL);
    //  DeleteEnhMetaFile(hmetafile);
    //
    //
    //  CComPtr<IMultiLanguage>  imultilang;
    //  CComPtr<IMLangFontLink>  ifont;
    //  CComPtr<IMLangCodePages> icodepages;
    //  do
    //  {
    //    if (FAILED(imultilang.CoCreateInstance(CLSID_CMultiLanguage))) break;
    //    if (FAILED(imultilang->QueryInterface(&ifont)))  break;
    //    if (FAILED(imultilang->QueryInterface(&icodepages)))  break;
    //
    //
    //    DWORD codepages_dst[32] = { 0 };
    //    LONG codepages_count = 32;
    //
    //    DWORD codepages = 0;
    //    if (FAILED(icodepages->GetStrCodePages(str, (int)wcslen(str),
    //      0, codepages_dst, &codepages_count)))
    //      break;
    //
    //    codepages = codepages_dst[0];
    //
    //    HFONT hfont_dst;
    //    if (FAILED(ifont->MapFont(hDC, codepages, cufFont, &hfont_dst)))
    //      break;
    //
    //    SelectObject(hDC, hfont_dst);
    //    GetTextFace(hDC, 64, outPutFont);
    //
    //    if (ifont && hfont_dst)
    //      ifont->ReleaseFont(hfont_dst);
    //
    //  } while (0);
    //
    //
    //  return  outPutFont[0] != 0;
    //}

    void InsertAdjustLineCol(const POINT& p1, const POINT& p2, ZwPoint& outPt)
    {
        if (p1.y == p2.y)
        {
            if (outPt.x > p1.x)
            {
                outPt.x += p2.x - p1.x;
            }
        }
        else if (ComparePoint(outPt, p1) > 0)
        {
            if (p1.y == outPt.y)
            {
                outPt.y += p2.y - p1.y;
                outPt.x += p2.x - p1.x;
            }
            else
            {
                outPt.y += p2.y - p1.y;
            }
        }
    }

    BOOL DeleteAdjustLineCol(const POINT& p1, const POINT& p2, ZwPoint& outPt)
    {
        BOOL ret = FALSE;
        if (p1.y == p2.y)
        {
            if (outPt.x > p2.x)
            {
                outPt.x -= p2.x - p1.x;
            }
            else if (outPt.x >= p1.x)
            {
                return FALSE;
            }
        }
        else
        {
            if (ComparePoint(outPt, p2) > 0)
            {
                if (p1.y == outPt.y)
                {
                    outPt.y += p2.y - p1.y;
                    outPt.x += p2.x - p2.x;
                }
                else
                {
                    outPt.y += p2.y - p1.y;
                }
            }
            else if (ComparePoint(outPt, p1) > 0)
            {
                return FALSE;
            }
        }

        return TRUE;
    }





    std::string GetGitBranchName(const std::wstring& gitHeadFile)
    {
        ZwStringA file;
        if (file.ReadFile(gitHeadFile))
        {
            const std::string headRef = file.StdString();
            const std::string branchPrefix = "ref: refs/heads/";
            if (headRef.rfind(branchPrefix, 0) == 0)
            {
                ZwStringA branch = file.substr(branchPrefix.size());
                branch.TrimRight();
                return branch.StdString();
            }
            auto pos = headRef.find_last_of('/');
            if (pos != std::string::npos) {
                ZwStringA branch = file.substr(pos + 1);
                branch.TrimRight();
                return branch.StdString();
            }
        }
        return "";
    }

    bool GetGitRepoFromPath(const ZwStringW& srcPath, std::unique_ptr<GitBranchInfo>& branchInfo)
    {
        bool ret = false;
        ZwStringW path = srcPath;
        while (TRUE)
        {
            ZwStringW gitHeadFile = path + L"\\.git\\HEAD";
            ZwStringA fileData;
            auto branchName = GetGitBranchName(gitHeadFile);
            if (!branchName.empty())
            {
                branchInfo.reset(new GitBranchInfo);
                branchInfo->srcPaths.push_back(srcPath);
                branchInfo->repoPath = path;
                branchInfo->branchName = branchName;
                branchInfo->branchSyncTime = GetTickCount64();
                branchInfo->headPath = gitHeadFile;
                branchInfo->formatBranchName = L"[" + ZW_UTF2W(branchName) + L"]";
                GetFileUpdateTime(gitHeadFile.c_str(), branchInfo->writeTime);
                ret = true;
                break;
            }
            else if (fileData.ReadFile(path + L"\\.git"))
            {
                size_t pos = fileData.find("gitdir: ");
                if (pos != std::string::npos) {
                    ZwStringW gitDir = ZW_UTF2W(fileData.substr(pos + strlen("gitdir: ")));
                    gitDir.Trim();
                    const std::wstring& gitDirText = gitDir.StdString();
                    const bool isAbsolute = (gitDirText.length() >= 2 && gitDirText[1] == L':') ||
                                            (gitDirText.length() >= 2 && gitDirText[0] == L'\\' && gitDirText[1] == L'\\');
                    const ZwStringW combined = isAbsolute ? gitDir : (path + L"\\" + gitDir);
                    wchar_t fullPath[MAX_PATH * 2] = {};
                    DWORD fullLen = ::GetFullPathNameW(combined.c_str(), ARRAYSIZE(fullPath), fullPath, nullptr);
                    if (fullLen > 0 && fullLen < ARRAYSIZE(fullPath))
                    {
                        gitHeadFile = fullPath;
                    }
                    else
                    {
                        gitHeadFile = combined;
                    }
                    gitHeadFile += L"\\HEAD";
                }

                branchName = GetGitBranchName(gitHeadFile);
                if (!branchName.empty())
                {
                    branchInfo.reset(new GitBranchInfo);
                    branchInfo->srcPaths.push_back(srcPath);
                    branchInfo->repoPath = path;
                    branchInfo->branchName = branchName;
                    branchInfo->branchSyncTime = GetTickCount64();
                    branchInfo->headPath = gitHeadFile;
                    branchInfo->formatBranchName = L"[" + ZW_UTF2W(branchName) + L"]";
                    GetFileUpdateTime(gitHeadFile.c_str(), branchInfo->writeTime);
                    ret = true;
                    break;
                }
            }

            size_t pos = path.StdString().find_last_of('\\');
            if (pos == std::string::npos || pos <= 3) break;
            path = path.substr(0, pos);
        }

        return ret;
    }

    
    namespace {
        const int64_t NON_REPO_CACHE_VALID_MS = 10 * 1000;
        std::map<ZwStringW, int64_t> g_nonRepoCache; // path -> 确认时刻(GetTickCount64)
    }

    bool GetGitRepoFromPathCached(const ZwStringW& srcPath, std::unique_ptr<GitBranchInfo>& branchInfo)
    {
        int64_t now = GetTickCount64();

        auto it = g_nonRepoCache.find(srcPath);
        if (it != g_nonRepoCache.end()) {
            if (now - it->second < NON_REPO_CACHE_VALID_MS) {
                return false;
            }
            g_nonRepoCache.erase(it); 
        }

       
        if (GetGitRepoFromPath(srcPath, branchInfo))
        {
            return true;
        }

       
        g_nonRepoCache[srcPath] = now;
        if (g_nonRepoCache.size() > 128)
        {
            for (auto it = g_nonRepoCache.begin(); it != g_nonRepoCache.end();)
            {
                if (now - it->second >= NON_REPO_CACHE_VALID_MS*30)
                    it = g_nonRepoCache.erase(it);
                else
                    ++it;
            }
        }
        return false;
    }

    color FromColor(uint32_t c)
    {
        // Byte-ordered r,g,b,a.
        return rgba(c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF, (c >> 24) & 0xFF);
    }

    bool IsEditorTmpFilePath(const std::wstring&path)
    {
        auto fPath = FormatPathW(path,'\\');
        ZwStringW tmpPath = GetAppDataFolderPath() + L"\\TmpFiles";
        if (fPath.find(tmpPath) == 0)
        {
            return true;
        }
        return false;
    }
    std::wstring GetNoNameFilePath(const wchar_t* szExt)
    {
        time_t timet = time(NULL);
        struct tm* pTm = localtime(&timet);

        ZwStringW filePath = GetAppDataFolderPath();
        filePath += L"\\TmpFiles";

        DWORD dwAttrib = GetFileAttributes(filePath.c_str());
        if ( 0 == (dwAttrib & FILE_ATTRIBUTE_DIRECTORY)) {
            CreateDirectory(filePath.c_str(), NULL);
        }

        wchar_t buffer[1024];
        wsprintf(buffer, L"%s\\%4d%02d%02d", filePath.c_str(), pTm->tm_year + 1900, pTm->tm_mon + 1, pTm->tm_mday);
        int numberIndex = 0;
        HANDLE hFile = NULL;
        DWORD dwWrite = 0;
        wchar_t indexBuf[1024];

        if (INVALID_FILE_ATTRIBUTES == GetFileAttributes(buffer)) {
            CreateDirectory(buffer, NULL);
            wsprintf(indexBuf, L"%s\\headIndex", buffer);
            wil::unique_handle file(
                CreateFile(indexBuf, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, NULL, NULL));

            char buf[256];
            itoa(numberIndex, buf, 10);
            WriteFile(file.get(), buf, strlen(buf), &dwWrite, NULL);
        }
        else {
            wsprintf(indexBuf, L"%s\\headIndex", buffer);
            wil::unique_handle file(
                CreateFile(indexBuf, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, NULL, NULL));

            char buf[256] = { 0 };
            ReadFile(file.get(), buf, 256, &dwWrite, NULL);
            numberIndex = atoi(buf);
            itoa(++numberIndex, buf, 10);
            SetFilePointer(file.get(), 0, NULL, FILE_BEGIN);
            ::SetEndOfFile(file.get());

            WriteFile(file.get(), buf, strlen(buf), &dwWrite, NULL);
        }
        // WCHAR exePath[MAX_PATH];
        //::GetModuleFileName(NULL,exePath,MAX_PATH);
        // PathRemoveFileSpec(exePath);
        wchar_t szName[MAX_PATH];
        wsprintf(szName, L"noname%d%s", numberIndex, szExt);
        filePath.Format(L"%s\\%s", buffer, szName);
        return filePath;
    }

    bool IsNoNameFilePath(const std::wstring& path)
    {
        const size_t slashPos = path.find_last_of(L"\\/");
        const std::wstring fileName =
            (std::wstring::npos == slashPos) ? path : path.substr(slashPos + 1);

        static constexpr wchar_t kNoNamePrefix[] = L"noname";
        static constexpr size_t  kPrefixLen = _countof(kNoNamePrefix) - 1;
        if (fileName.length() < kPrefixLen)
        {
            return false;
        }
        return 0 == _wcsnicmp(fileName.c_str(), kNoNamePrefix, kPrefixLen);
    }
}