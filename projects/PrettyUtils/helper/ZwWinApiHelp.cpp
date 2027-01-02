#include "stdafx.h"
#include <filesystem>
#include "ZwTemplate.h"
#include <ShellAPI.h>
#include <Shlwapi.h>
#include <ShTypes.h>
#include <shlobj.h>

namespace {

std::vector<COMDLG_FILTERSPEC> ConvertToFilterSpec(const std::map<std::string, std::string> &fileTypes,
  std::vector<std::wstring> &nameBuffer, std::vector<std::wstring> &specBuffer)
{
  std::vector<COMDLG_FILTERSPEC> specs;
  nameBuffer.clear();
  specBuffer.clear();
  nameBuffer.resize(fileTypes.size() + 2);
  specBuffer.resize(fileTypes.size() + 2);

  nameBuffer[0] = L"All (*.*)";
  specBuffer[0] = L"*.*";
  
  COMDLG_FILTERSPEC fs;
  fs.pszName = nameBuffer[0].c_str();
  fs.pszSpec = specBuffer[0].c_str();
  specs.push_back(fs);

  nameBuffer[1] = L"Text (*.txt)";
  specBuffer[1] = L"*.txt";
  fs.pszName = nameBuffer[1].c_str();
  fs.pszSpec = specBuffer[1].c_str();
  specs.push_back(fs);

  int index = 2;
  for (const auto &[name, pattern] : fileTypes) {
    ZwStringA test;
    test.Format("%s (%s)", name.c_str(), pattern.c_str());
    nameBuffer[index] = ZW_UTF2W(test);
    specBuffer[index] = ZW_UTF2W(pattern);

    COMDLG_FILTERSPEC fs;
    fs.pszName = nameBuffer[index].c_str();
    fs.pszSpec = specBuffer[index].c_str();

    specs.push_back(fs);
    index++;
  }

  return specs;
}

// Encoding controls of the save dialog. The ids only have to be unique within
// one dialog.
constexpr DWORD kEncodingGroupId = 0x5001;
constexpr DWORD kEncodingComboId = 0x5002;

void AddEncodingControls(IFileDialogCustomize *customize, const SaveFileEncodingChoice &choice)
{
  customize->StartVisualGroup(kEncodingGroupId, choice.title.c_str());
  customize->AddComboBox(kEncodingComboId);

  // Item values are what GetSelectedControlItem() reports back; 0 means "nothing
  // selected", so the entries start at 1.
  DWORD selected = 1;
  for (size_t i = 0; i < choice.encodings.size(); ++i) {
    const DWORD value = static_cast<DWORD>(i + 1);
    customize->AddControlItem(kEncodingComboId, value, choice.encodings[i].name.c_str());
    if (choice.encodings[i].codePage == choice.codePage && choice.encodings[i].hasBom == choice.hasBom) {
      selected = value;
    }
  }

  customize->EndVisualGroup();
  customize->SetSelectedControlItem(kEncodingComboId, selected);
}

void ReadEncodingChoice(IFileDialogCustomize *customize, SaveFileEncodingChoice &choice)
{
  DWORD selected = 0;
  if (SUCCEEDED(customize->GetSelectedControlItem(kEncodingComboId, &selected))
      && selected >= 1 && selected <= choice.encodings.size()) {
    const SaveFileEncoding &picked = choice.encodings[selected - 1];
    choice.codePage                = picked.codePage;
    choice.hasBom                  = picked.hasBom;
  }
}

}

std::wstring ShowSaveFileDialog(const std::wstring &path, const std::map<std::string, std::string> &fileTypes,
                                HWND mainWin, SaveFileEncodingChoice *encoding)
{
  HRESULT hr = S_FALSE;
  std::wstring ret;
  IFileSaveDialog *pSaveFile = nullptr;

  hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pSaveFile));
  if (SUCCEEDED(hr)) {
    DWORD dwFlags = 0;
    pSaveFile->GetOptions(&dwFlags);
    pSaveFile->SetOptions(dwFlags | FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR);

    LPCWSTR fileName = PathFindFileNameW(path.c_str());
    pSaveFile->SetFileName(fileName);

    std::wstring folderPath = path.substr(0, path.length() - wcslen(fileName));

    IShellItem *psiFolder = nullptr;
    hr = SHCreateItemFromParsingName(folderPath.c_str(), nullptr, IID_PPV_ARGS(&psiFolder));
    if (SUCCEEDED(hr)) {
      pSaveFile->SetFolder(psiFolder);
      psiFolder->Release();
    }
    
    std::vector<std::wstring> nameBuffer;
    std::vector<std::wstring> specBuffer;
    std::vector<COMDLG_FILTERSPEC> filters = ConvertToFilterSpec(fileTypes, nameBuffer, specBuffer);
    pSaveFile->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());

    IFileDialogCustomize *pCustomize = nullptr;
    if (nullptr != encoding && !encoding->encodings.empty()
        && SUCCEEDED(pSaveFile->QueryInterface(IID_PPV_ARGS(&pCustomize)))) {
      AddEncodingControls(pCustomize, *encoding);
    }

    hr = pSaveFile->Show(nullptr);
    const bool accepted = SUCCEEDED(hr);
    if (accepted) {
      IShellItem *pItem;
      hr = pSaveFile->GetResult(&pItem);
      if (SUCCEEDED(hr)) {
        PWSTR pszFilePath = nullptr;
        hr                = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
        if (SUCCEEDED(hr)) {
          ret = pszFilePath;
          if (PathFindExtensionW(pszFilePath)[0] == L'\0') {
            UINT index = 0;
            pSaveFile->GetFileTypeIndex(&index);
            LPCWSTR pszPattern = filters[index - 1].pszSpec;
            LPCWSTR pszExt     = wcschr(pszPattern, L'.');
            if (pszExt) {
              ret += pszExt;
            }
          }
          CoTaskMemFree(pszFilePath);
        }
      }
      SetForegroundWindow(mainWin);
      SetFocus(mainWin);
    }
    if (nullptr != pCustomize) {
      if (accepted) {
        ReadEncodingChoice(pCustomize, *encoding);
      }
      pCustomize->Release();
    }
    pSaveFile->Release();
  }
  return ret;
}

std::vector<std::wstring> OpenSelectFileDlgAndSelectFile(const std::wstring &path, const std::map<std::string, std::string>& fileTypes, bool allowMultiSelect, HWND mainWin)
{
  std::vector<std::wstring> ret;
  IFileOpenDialog *pFileOpenDialog = NULL;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, (void**)&pFileOpenDialog);
  if (SUCCEEDED(hr)) {
    DWORD dwFlags = 0;
    pFileOpenDialog->GetOptions(&dwFlags);
    dwFlags |= FOS_NOCHANGEDIR;
    if (allowMultiSelect) {
      dwFlags |= FOS_ALLOWMULTISELECT;
    }
    pFileOpenDialog->SetOptions(dwFlags);

    std::vector<std::wstring> nameBuffer;
    std::vector<std::wstring> specBuffer;
    std::vector<COMDLG_FILTERSPEC> filters = ConvertToFilterSpec(fileTypes, nameBuffer, specBuffer);
    pFileOpenDialog->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());
    pFileOpenDialog->SetFileTypeIndex(filters.size());
    //pFileOpenDialog->SetDefaultFolder();

    hr = pFileOpenDialog->Show(NULL);
    if (SUCCEEDED(hr)) {
      
        IShellItemArray *pItems = NULL;
        hr = pFileOpenDialog->GetResults(&pItems);
        if (SUCCEEDED(hr)) {
          DWORD count = 0;
          pItems->GetCount(&count);
          for (DWORD i = 0; i < count; i++) {
            IShellItem *pItem = NULL;
            if (SUCCEEDED(pItems->GetItemAt(i, &pItem))) {
              LPWSTR filePath = NULL;
              hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &filePath);
              if (SUCCEEDED(hr) && filePath != NULL) {
                ret.push_back(filePath);
                CoTaskMemFree(filePath);
              }
              pItem->Release();
            }
          }
          pItems->Release();
        }
      
      /*else {
        IShellItem *pItem = NULL;
        hr = pFileOpenDialog->GetResult(&pItem);
        if (SUCCEEDED(hr)) {
          LPWSTR filePath = NULL;
          pItem->GetDisplayName(SIGDN_FILESYSPATH, &filePath);
          if (filePath != NULL) {
            ret.push_back(filePath);
          }
          CoTaskMemFree(filePath);
          pItem->Release();
        }
      }*/

      SetForegroundWindow(mainWin);
      SetFocus(mainWin);
    }
    pFileOpenDialog->Release();
  }

  return ret;
}

BOOL OpenFolderAndSelectFile(const TCHAR *lpszFilePath)
{
  LPITEMIDLIST pidl;
  LPCITEMIDLIST cpidl;
  LPSHELLFOLDER pDesktopFolder;
  ULONG chEaten;
  HRESULT hr;
  WCHAR wfilePath[MAX_PATH + 1] = {0};

  ::CoInitialize(NULL);

  if (SUCCEEDED(SHGetDesktopFolder(&pDesktopFolder))) {
    LPWSTR lpWStr = NULL;
#ifdef _UNICODE
    _tcscpy(wfilePath, lpszFilePath);
    lpWStr = wfilePath;
#else
    MultiByteToWideChar(CP_ACP, 0, (LPCSTR)lpszFilePath, -1, wfilePath, MAX_PATH);
    lpWStr = wfilePath;
#endif

    hr = pDesktopFolder->ParseDisplayName(NULL, 0, lpWStr, &chEaten, &pidl, NULL);
    if (FAILED(hr)) {
      pDesktopFolder->Release();
      ::CoUninitialize();
      return FALSE;
    }

    cpidl = pidl;

    HMODULE hShell32DLL = ::LoadLibrary(_T("shell32.dll"));
    ZWASSERT(hShell32DLL != NULL);
    if (hShell32DLL != NULL) {
      typedef HRESULT(
        WINAPI * pSelFun)(LPCITEMIDLIST pidlFolder, UINT cidl, LPCITEMIDLIST * apidl, DWORD dwFlags);
      pSelFun pFun = (pSelFun)::GetProcAddress(hShell32DLL, "SHOpenFolderAndSelectItems");
      ZWASSERT(pFun != NULL);
      if (pFun != NULL) {
        hr = pFun(cpidl, 0, NULL, 0);
        if (FAILED(hr)) {
          ::FreeLibrary(hShell32DLL);
          pDesktopFolder->Release();
          ::CoUninitialize();
          return FALSE;
        }
      }

      ::FreeLibrary(hShell32DLL);
    }
    else {
      pDesktopFolder->Release();
      ::CoUninitialize();
      return FALSE;
    }

    pDesktopFolder->Release();
  }
  else {
    ::CoUninitialize();
    return FALSE;
  }

  ::CoUninitialize();
  return TRUE;
}

bool IsFileNameValid(const TCHAR *FileName)
{
  TCHAR SpecialCha[] = {'/', '//', '/"', ':', '*', '?', '<', '>', '|', '/t'};
  for (int i = 0; i < sizeof(SpecialCha) / sizeof(TCHAR); i++) {
    if (NULL != _tcschr(FileName, SpecialCha[i]))
      return false;
  }
  return true;
}

void DoMessageLoop()
{
  MSG msg;
  if (GetMessage(&msg, NULL, 0, 0) >= 0) {
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }
}

int IsFileWriteTimeNewA(const char *szPath1, const char *szPath2)
{
  int ret = -1;

  FILETIME lastTime;
  WIN32_FIND_DATAA FindFileData;

  HANDLE hFind;
  hFind = FindFirstFileA(szPath1, &FindFileData);
  if (hFind != INVALID_HANDLE_VALUE) {
    lastTime = FindFileData.ftLastWriteTime;

    hFind = FindFirstFileA(szPath2, &FindFileData);
    if (hFind != INVALID_HANDLE_VALUE) {
      if (CompareFileTime(&lastTime, &FindFileData.ftLastWriteTime) > 0) {
        ret = 1;
      }
    }
  }

  return ret;
}

BOOL ZwSelectFolder(std::wstring &path)
{
  BOOL ret = FALSE;

  IFileOpenDialog *pFileOpen;
  // Create the FileOpenDialog object.
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog,
    reinterpret_cast<void **>(&pFileOpen));

  if (SUCCEEDED(hr)) {
    FILEOPENDIALOGOPTIONS existingOptions;
    if (SUCCEEDED(pFileOpen->GetOptions(&existingOptions))) {
      pFileOpen->SetOptions(existingOptions | FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS | FOS_NOCHANGEDIR);

      if (!path.empty()) {
        IShellItem *folder;
        HRESULT result
          = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&folder)); // Valid non results.
        if (result != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
            && result != HRESULT_FROM_WIN32(ERROR_INVALID_DRIVE)) {
          Release_Guard<IShellItem> folderGuard(folder);
          if (!SUCCEEDED(pFileOpen->SetFolder(folder))) {
            return FALSE;
          }
        }
      }
    }
    hr = pFileOpen->Show(NULL);

    // Get the file name from the dialog box.
    if (SUCCEEDED(hr)) {
      IShellItem *pItem;
      hr = pFileOpen->GetResult(&pItem);
      if (SUCCEEDED(hr)) {
        PWSTR pszFilePath;
        hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);

        // Display the file name to the user.
        if (SUCCEEDED(hr)) {
          path = pszFilePath;
          CoTaskMemFree(pszFilePath);
          ret = TRUE;
        }
        pItem->Release();
      }
    }
    pFileOpen->Release();
  }

  return ret;
}

// Raise `hwnd` and give it focus.  Windows only lets the foreground process, or
// the process that received the last input event, raise a window; when the app
// is neither, SetForegroundWindow on its own would do no more than flash the
// taskbar button.  Joining the foreground thread's input queue for the duration
// of the call lifts that restriction; the junction is undone before returning.
// If it cannot be made, the window is still raised, just not focused.
void BringToFront(HWND hwnd)
{
  if (hwnd == nullptr) return;

  // SW_RESTORE on a window that is merely maximized would un-maximize it, so it
  // is used only for the case it is meant for.
  if (IsIconic(hwnd) != FALSE) ShowWindow(hwnd, SW_RESTORE);

  const HWND foreground = GetForegroundWindow();
  const DWORD foregroundThread =
      foreground != nullptr ? GetWindowThreadProcessId(foreground, nullptr) : 0;
  const DWORD thisThread = GetCurrentThreadId();
  const bool joined = foregroundThread != 0 && foregroundThread != thisThread &&
                      AttachThreadInput(foregroundThread, thisThread, TRUE) != FALSE;

  SetForegroundWindow(hwnd);
  // Reached when the join failed and SetForegroundWindow was refused anyway: the
  // window comes up over the others without taking focus.
  BringWindowToTop(hwnd);

  if (joined) AttachThreadInput(foregroundThread, thisThread, FALSE);
}

#define TRAN_MSG(m)                                                                                          \
  case m: return #m
const char *GetMessageName(UINT Msg)
{
  switch (Msg) {
    TRAN_MSG(WM_NULL);
    TRAN_MSG(WM_CREATE);
    TRAN_MSG(WM_DESTROY);
  case WM_MOVE: return "WM_MOVE";
  case WM_SIZE: return "WM_SIZE";
  case WM_ACTIVATE: return "WM_ACTIVATE";
  case WM_SETFOCUS: return "WM_SETFOCUS";
  case WM_KILLFOCUS: return "WM_KILLFOCUS";
  case WM_ENABLE: return "WM_ENABLE";
  case WM_SETREDRAW: return "WM_SETREDRAW";
  case WM_SETTEXT: return "WM_SETTEXT";
  case WM_GETTEXT: return "WM_GETTEXT";
  case WM_GETTEXTLENGTH: return "WM_GETTEXTLENGTH";
  case WM_PAINT: return "WM_PAINT";
  case WM_CLOSE: return "WM_CLOSE";
  case WM_QUERYENDSESSION: return "WM_QUERYENDSESSION";
  case WM_QUERYOPEN: return "WM_QUERYOPEN";
  case WM_ENDSESSION: return "WM_ENDSESSION";
  case WM_QUIT: return "WM_QUIT";
  case WM_ERASEBKGND: return "WM_ERASEBKGND";
  case WM_SYSCOLORCHANGE: return "WM_SYSCOLORCHANGE";
  case WM_SHOWWINDOW: return "WM_SHOWWINDOW";
  case WM_SETTINGCHANGE: return "WM_SETTINGCHANGE";
  case WM_DEVMODECHANGE: return "WM_DEVMODECHANGE";
  case WM_ACTIVATEAPP: return "WM_ACTIVATEAPP";
  case WM_FONTCHANGE: return "WM_FONTCHANGE";
  case WM_TIMECHANGE: return "WM_TIMECHANGE";
  case WM_CANCELMODE: return "WM_CANCELMODE";
  case WM_SETCURSOR: return "WM_SETCURSOR";
  case WM_MOUSEACTIVATE: return "WM_MOUSEACTIVATE";
  case WM_CHILDACTIVATE: return "WM_CHILDACTIVATE";
  case WM_QUEUESYNC: return "WM_QUEUESYNC";
  case WM_GETMINMAXINFO: return "WM_GETMINMAXINFO";
  case WM_PAINTICON: return "WM_PAINTICON";
  case WM_ICONERASEBKGND: return "WM_ICONERASEBKGND";
  case WM_NEXTDLGCTL: return "WM_NEXTDLGCTL";
  case WM_SPOOLERSTATUS: return "WM_SPOOLERSTATUS";
  case WM_DRAWITEM: return "WM_DRAWITEM";
  case WM_MEASUREITEM: return "WM_MEASUREITEM";
  case WM_DELETEITEM: return "WM_DELETEITEM";
  case WM_VKEYTOITEM: return "WM_VKEYTOITEM";
  case WM_CHARTOITEM: return "WM_CHARTOITEM";
  case WM_SETFONT: return "WM_SETFONT";
  case WM_GETFONT: return "WM_GETFONT";
  case WM_SETHOTKEY: return "WM_SETHOTKEY";
  case WM_GETHOTKEY: return "WM_GETHOTKEY";
  case WM_QUERYDRAGICON: return "WM_QUERYDRAGICON";
  case WM_COMPAREITEM: return "WM_COMPAREITEM";
  case WM_GETOBJECT: return "WM_GETOBJECT";
  case WM_COMPACTING: return "WM_COMPACTING";
  case WM_COMMNOTIFY: return "WM_COMMNOTIFY";
  case WM_WINDOWPOSCHANGING: return "WM_WINDOWPOSCHANGING";
  case WM_WINDOWPOSCHANGED: return "WM_WINDOWPOSCHANGED";
  case WM_POWER: return "WM_POWER";
  case WM_COPYDATA: return "WM_COPYDATA";
  case WM_CANCELJOURNAL: return "WM_CANCELJOURNAL";
  case WM_NOTIFY: return "WM_NOTIFY";
  case WM_INPUTLANGCHANGEREQUEST: return "WM_INPUTLANGCHANGEREQUEST";
  case WM_INPUTLANGCHANGE: return "WM_INPUTLANGCHANGE";
  case WM_TCARD: return "WM_TCARD";
  case WM_HELP: return "WM_HELP";
  case WM_USERCHANGED: return "WM_USERCHANGED";
  case WM_NOTIFYFORMAT: return "WM_NOTIFYFORMAT";
  case WM_CONTEXTMENU: return "WM_CONTEXTMENU";
  case WM_STYLECHANGING: return "WM_STYLECHANGING";
  case WM_STYLECHANGED: return "WM_STYLECHANGED";
  case WM_DISPLAYCHANGE: return "WM_DISPLAYCHANGE";
  case WM_GETICON: return "WM_GETICON";
  case WM_SETICON: return "WM_SETICON";
  case WM_NCCREATE: return "WM_NCCREATE";
  case WM_NCDESTROY: return "WM_NCDESTROY";
  case WM_NCCALCSIZE: return "WM_NCCALCSIZE";
  case WM_NCHITTEST: return "WM_NCHITTEST";
  case WM_NCPAINT: return "WM_NCPAINT";
  case WM_NCACTIVATE: return "WM_NCACTIVATE";
  case WM_GETDLGCODE: return "WM_GETDLGCODE";
  case WM_SYNCPAINT: return "WM_SYNCPAINT";
  case WM_NCMOUSEMOVE: return "WM_NCMOUSEMOVE";
  case WM_NCLBUTTONDOWN: return "WM_NCLBUTTONDOWN";
  case WM_NCLBUTTONUP: return "WM_NCLBUTTONUP";
  case WM_NCLBUTTONDBLCLK: return "WM_NCLBUTTONDBLCLK";
  case WM_NCRBUTTONDOWN: return "WM_NCRBUTTONDOWN";
  case WM_NCRBUTTONUP: return "WM_NCRBUTTONUP";
  case WM_NCRBUTTONDBLCLK: return "WM_NCRBUTTONDBLCLK";
  case WM_NCMBUTTONDOWN: return "WM_NCMBUTTONDOWN";
  case WM_NCMBUTTONUP: return "WM_NCMBUTTONUP";
  case WM_NCMBUTTONDBLCLK: return "WM_NCMBUTTONDBLCLK";
  case WM_NCXBUTTONDOWN: return "WM_NCXBUTTONDOWN";
  case WM_NCXBUTTONUP: return "WM_NCXBUTTONUP";
  case WM_NCXBUTTONDBLCLK: return "WM_NCXBUTTONDBLCLK";
  case WM_INPUT_DEVICE_CHANGE: return "WM_INPUT_DEVICE_CHANGE";
  case WM_INPUT: return "WM_INPUT";
  case WM_KEYDOWN: return "WM_KEYDOWN";
  case WM_KEYUP: return "WM_KEYUP";
  case WM_CHAR: return "WM_CHAR";
  case WM_DEADCHAR: return "WM_DEADCHAR";
  case WM_SYSKEYDOWN: return "WM_SYSKEYDOWN";
  case WM_SYSKEYUP: return "WM_SYSKEYUP";
  case WM_SYSCHAR: return "WM_SYSCHAR";
  case WM_SYSDEADCHAR: return "WM_SYSDEADCHAR";
  case WM_KEYLAST: return "WM_KEYLAST";
  case WM_IME_STARTCOMPOSITION: return "WM_IME_STARTCOMPOSITION";
  case WM_IME_ENDCOMPOSITION: return "WM_IME_ENDCOMPOSITION";
  case WM_IME_COMPOSITION: return "WM_IME_COMPOSITION";
  case WM_INITDIALOG: return "WM_INITDIALOG";
  case WM_COMMAND: return "WM_COMMAND";
  case WM_SYSCOMMAND: return "WM_SYSCOMMAND";
  case WM_TIMER: return "WM_TIMER";
  case WM_HSCROLL: return "WM_HSCROLL";
  case WM_VSCROLL: return "WM_VSCROLL";
  case WM_INITMENU: return "WM_INITMENU";
  case WM_INITMENUPOPUP: return "WM_INITMENUPOPUP";
  /*case WM_GESTURE:return"WM_GESTURE";
  case WM_GESTURENOTIFY:return"WM_GESTURENOTIFY";*/
  case WM_MENUSELECT: return "WM_MENUSELECT";
  case WM_MENUCHAR: return "WM_MENUCHAR";
  case WM_ENTERIDLE: return "WM_ENTERIDLE";
  case WM_MENURBUTTONUP: return "WM_MENURBUTTONUP";
  case WM_MENUDRAG: return "WM_MENUDRAG";
  case WM_MENUGETOBJECT: return "WM_MENUGETOBJECT";
  case WM_UNINITMENUPOPUP: return "WM_UNINITMENUPOPUP";
  case WM_MENUCOMMAND: return "WM_MENUCOMMAND";
  case WM_CHANGEUISTATE: return "WM_CHANGEUISTATE";
  case WM_UPDATEUISTATE: return "WM_UPDATEUISTATE";
  case WM_QUERYUISTATE: return "WM_QUERYUISTATE";
  case WM_CTLCOLORMSGBOX: return "WM_CTLCOLORMSGBOX";
  case WM_CTLCOLOREDIT: return "WM_CTLCOLOREDIT";
  case WM_CTLCOLORLISTBOX: return "WM_CTLCOLORLISTBOX";
  case WM_CTLCOLORBTN: return "WM_CTLCOLORBTN";
  case WM_CTLCOLORDLG: return "WM_CTLCOLORDLG";
  case WM_CTLCOLORSCROLLBAR: return "WM_CTLCOLORSCROLLBAR";
  case WM_CTLCOLORSTATIC: return "WM_CTLCOLORSTATIC";
  case WM_MOUSEMOVE: return "WM_MOUSEMOVE";
  case WM_LBUTTONDOWN: return "WM_LBUTTONDOWN";
  case WM_LBUTTONUP: return "WM_LBUTTONUP";
  case WM_LBUTTONDBLCLK: return "WM_LBUTTONDBLCLK";
  case WM_RBUTTONDOWN: return "WM_RBUTTONDOWN";
  case WM_RBUTTONUP: return "WM_RBUTTONUP";
  case WM_RBUTTONDBLCLK: return "WM_RBUTTONDBLCLK";
  case WM_MBUTTONDOWN: return "WM_MBUTTONDOWN";
  case WM_MBUTTONUP: return "WM_MBUTTONUP";
  case WM_MBUTTONDBLCLK: return "WM_MBUTTONDBLCLK";
  case WM_MOUSEWHEEL: return "WM_MOUSEWHEEL";
  case WM_XBUTTONDOWN: return "WM_XBUTTONDOWN";
  case WM_XBUTTONUP: return "WM_XBUTTONUP";
  case WM_XBUTTONDBLCLK: return "WM_XBUTTONDBLCLK";
  case WM_MOUSEHWHEEL: return "WM_MOUSEHWHEEL";
  case WM_PARENTNOTIFY: return "WM_PARENTNOTIFY";
  case WM_ENTERMENULOOP: return "WM_ENTERMENULOOP";
  case WM_EXITMENULOOP: return "WM_EXITMENULOOP";
  case WM_NEXTMENU: return "WM_NEXTMENU";
  case WM_SIZING: return "WM_SIZING";
  case WM_CAPTURECHANGED: return "WM_CAPTURECHANGED";
  case WM_MOVING: return "WM_MOVING";
  case WM_POWERBROADCAST: return "WM_POWERBROADCAST";
  case WM_DEVICECHANGE: return "WM_DEVICECHANGE";
  case WM_MDICREATE: return "WM_MDICREATE";
  case WM_MDIDESTROY: return "WM_MDIDESTROY";
  case WM_MDIACTIVATE: return "WM_MDIACTIVATE";
  case WM_MDIRESTORE: return "WM_MDIRESTORE";
  case WM_MDINEXT: return "WM_MDINEXT";
  case WM_MDIMAXIMIZE: return "WM_MDIMAXIMIZE";
  case WM_MDITILE: return "WM_MDITILE";
  case WM_MDICASCADE: return "WM_MDICASCADE";
  case WM_MDIICONARRANGE: return "WM_MDIICONARRANGE";
  case WM_MDIGETACTIVE: return "WM_MDIGETACTIVE";
  case WM_MDISETMENU: return "WM_MDISETMENU";
  case WM_ENTERSIZEMOVE: return "WM_ENTERSIZEMOVE";
  case WM_EXITSIZEMOVE: return "WM_EXITSIZEMOVE";
  case WM_DROPFILES: return "WM_DROPFILES";
  case WM_MDIREFRESHMENU:
    return "WM_MDIREFRESHMENU";
    /* case WM_POINTERDEVICECHANGE:return"WM_POINTERDEVICECHANGE";
     case WM_POINTERDEVICEINRANGE:return"WM_POINTERDEVICEINRANGE";
     case WM_POINTERDEVICEOUTOFRANGE:return"WM_POINTERDEVICEOUTOFRANGE";
     case WM_TOUCH:return"WM_TOUCH";
     case WM_NCPOINTERUPDATE:return"WM_NCPOINTERUPDATE";
     case WM_NCPOINTERDOWN:return"WM_NCPOINTERDOWN";
     case WM_NCPOINTERUP:return"WM_NCPOINTERUP";
     case WM_POINTERUPDATE:return"WM_POINTERUPDATE";
     case WM_POINTERDOWN:return"WM_POINTERDOWN";
     case WM_POINTERUP:return"WM_POINTERUP";
     case WM_POINTERENTER:return"WM_POINTERENTER";
     case WM_POINTERLEAVE:return"WM_POINTERLEAVE";
     case WM_POINTERACTIVATE:return"WM_POINTERACTIVATE";
     case WM_POINTERCAPTURECHANGED:return"WM_POINTERCAPTURECHANGED";
     case WM_TOUCHHITTESTING:return"WM_TOUCHHITTESTING";
     case WM_POINTERWHEEL:return"WM_POINTERWHEEL";
     case WM_POINTERHWHEEL:return"WM_POINTERHWHEEL";*/
  case WM_IME_SETCONTEXT: return "WM_IME_SETCONTEXT";
  case WM_IME_NOTIFY: return "WM_IME_NOTIFY";
  case WM_IME_CONTROL: return "WM_IME_CONTROL";
  case WM_IME_COMPOSITIONFULL: return "WM_IME_COMPOSITIONFULL";
  case WM_IME_SELECT: return "WM_IME_SELECT";
  case WM_IME_CHAR: return "WM_IME_CHAR";
  case WM_IME_REQUEST: return "WM_IME_REQUEST";
  case WM_IME_KEYDOWN: return "WM_IME_KEYDOWN";
  case WM_IME_KEYUP: return "WM_IME_KEYUP";
  case WM_MOUSEHOVER: return "WM_MOUSEHOVER";
  case WM_MOUSELEAVE: return "WM_MOUSELEAVE";
  case WM_NCMOUSEHOVER: return "WM_NCMOUSEHOVER";
  case WM_NCMOUSELEAVE: return "WM_NCMOUSELEAVE";
  case WM_WTSSESSION_CHANGE: return "WM_WTSSESSION_CHANGE";
  case WM_TABLET_FIRST: return "WM_TABLET_FIRST";
  case WM_TABLET_LAST: return "WM_TABLET_LAST";
  case WM_CUT: return "WM_CUT";
  case WM_COPY: return "WM_COPY";
  case WM_PASTE: return "WM_PASTE";
  case WM_CLEAR: return "WM_CLEAR";
  case WM_UNDO: return "WM_UNDO";
  case WM_RENDERFORMAT: return "WM_RENDERFORMAT";
  case WM_RENDERALLFORMATS: return "WM_RENDERALLFORMATS";
  case WM_DESTROYCLIPBOARD: return "WM_DESTROYCLIPBOARD";
  case WM_DRAWCLIPBOARD: return "WM_DRAWCLIPBOARD";
  case WM_PAINTCLIPBOARD: return "WM_PAINTCLIPBOARD";
  case WM_VSCROLLCLIPBOARD: return "WM_VSCROLLCLIPBOARD";
  case WM_SIZECLIPBOARD: return "WM_SIZECLIPBOARD";
  case WM_ASKCBFORMATNAME: return "WM_ASKCBFORMATNAME";
  case WM_CHANGECBCHAIN: return "WM_CHANGECBCHAIN";
  case WM_HSCROLLCLIPBOARD: return "WM_HSCROLLCLIPBOARD";
  case WM_QUERYNEWPALETTE: return "WM_QUERYNEWPALETTE";
  case WM_PALETTEISCHANGING: return "WM_PALETTEISCHANGING";
  case WM_PALETTECHANGED: return "WM_PALETTECHANGED";
  case WM_HOTKEY: return "WM_HOTKEY";
  case WM_PRINT: return "WM_PRINT";
  case WM_PRINTCLIENT: return "WM_PRINTCLIENT";
  case WM_APPCOMMAND: return "WM_APPCOMMAND";
  case WM_THEMECHANGED: return "WM_THEMECHANGED";
  case WM_CLIPBOARDUPDATE: return "WM_CLIPBOARDUPDATE";
  case WM_DWMCOMPOSITIONCHANGED: return "WM_DWMCOMPOSITIONCHANGED";
  case WM_DWMNCRENDERINGCHANGED: return "WM_DWMNCRENDERINGCHANGED";
  case WM_DWMCOLORIZATIONCOLORCHANGED: return "WM_DWMCOLORIZATIONCOLORCHANGED";
  case WM_DWMWINDOWMAXIMIZEDCHANGE:
    return "WM_DWMWINDOWMAXIMIZEDCHANGE";
    /* case WM_DWMSENDICONICTHUMBNAIL :return"WM_DWMSENDICONICTHUMBNAIL";
     case WM_DWMSENDICONICLIVEPREVIEWBITMAP :return"WM_DWMSENDICONICLIVEPREVIEWBITMAP";*/
  case WM_GETTITLEBARINFOEX: return "WM_GETTITLEBARINFOEX";
  case WM_HANDHELDFIRST: return "WM_HANDHELDFIRST";
  case WM_HANDHELDLAST: return "WM_HANDHELDLAST";
  case WM_AFXFIRST: return "WM_AFXFIRST";
  case WM_AFXLAST: return "WM_AFXLAST";
  case WM_PENWINFIRST: return "WM_PENWINFIRST";
  case WM_PENWINLAST: return "WM_PENWINLAST";
  default: return "Unknown";
  }
}

// BOOL GetFileContent(const std::wstring& path, ZwStringA &fileData)
//{
//   return fileData.ReadFile(path);
//
//   /*HANDLE hFile = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
//   FILE_ATTRIBUTE_NORMAL, NULL); if (hFile == INVALID_HANDLE_VALUE)
//   {
//     return FALSE;
//   }
//   fileData.Empty();
//   int file_size = GetFileSize(hFile, NULL);
//   DWORD dwRead;
//   if (ReadFile(hFile, fileData.GetBuffer(file_size), file_size, &dwRead, NULL))
//   {
//     fileData.resize(dwRead);
//   }
//   CloseHandle(hFile);*/
//
//   //return TRUE;
// }

BOOL IsFileModify(const wchar_t *path, FILETIME &oldFileTime)
{
  WIN32_FILE_ATTRIBUTE_DATA lpinf;

  if (GetFileAttributesExW(path, GetFileExInfoStandard, &lpinf)
      && CompareFileTime(&oldFileTime, &lpinf.ftLastWriteTime) != 0) {
    oldFileTime = lpinf.ftLastWriteTime;
    return TRUE;
  }

  return FALSE;
}

BOOL GetFileUpdateTime(const wchar_t *path, FILETIME &oldFileTime)
{
  WIN32_FILE_ATTRIBUTE_DATA lpinf;
  if (GetFileAttributesExW(path, GetFileExInfoStandard, &lpinf)) {
    oldFileTime = lpinf.ftLastWriteTime;
    return TRUE;
  }

  return FALSE;
}

const DWORD MS_VC_EXCEPTION = 0x406D1388;

#pragma pack(push, 8)
typedef struct tagTHREADNAME_INFO
{
  DWORD dwType;     // Must be 0x1000.
  LPCSTR szName;    // Pointer to name (in user addr space).
  DWORD dwThreadID; // Thread ID (-1=caller thread).
  DWORD dwFlags;    // Reserved for future use, must be zero.
} THREADNAME_INFO;
#pragma pack(pop)

void SetThreadName(DWORD dwThreadID, const char *threadName)
{
  THREADNAME_INFO info;
  info.dwType     = 0x1000;
  info.szName     = threadName;
  info.dwThreadID = dwThreadID;
  info.dwFlags    = 0;

  __try {
    RaiseException(MS_VC_EXCEPTION, 0, sizeof(info) / sizeof(ULONG_PTR), (ULONG_PTR *)&info);
  }
  __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

bool IsCtrlKeyPressed()
{
  if (::GetKeyState(VK_CONTROL) & 0x8000)
    return true;
  if (::GetKeyState(VK_SHIFT) & 0x8000)
    return true;
  if (::GetKeyState(VK_MENU) & 0x8000)
    return true;

  return false;
}

std::wstring GetAppDataFolderSubPath(const std::wstring &subPathName,  bool createIsNotExist)
{
  std::wstring subPath = GetAppDataFolderPath();
  if (!subPath.empty()) {
    subPath += L"\\";
    subPath += subPathName;
    if (createIsNotExist && !PathFileExists(subPath.c_str())) {
      if (!CreateDirectory(subPath.c_str(), NULL)) {
        return NULL_STRW;
      }
    }
    return subPath;
  }

  return subPath;
}

std::wstring GetAppDataFolderPath()
{
  static std::wstring cachePath;
  if (!cachePath.empty()) {
    return cachePath;
  }

  GUID folderId  = FOLDERID_RoamingAppData;
  PWSTR path     = nullptr;
  HRESULT result = SHGetKnownFolderPath(folderId, 0, NULL, &path);
  if (SUCCEEDED(result)) {
    std::wstring appDataPath(path);
    CoTaskMemFree(path);

    appDataPath += L"\\";
    appDataPath += APPDATA_FOLDER;
    if (!PathFileExists(appDataPath.c_str())) {
      if (!CreateDirectory(appDataPath.c_str(), NULL)) {
        return NULL_STRW;
      }
    }
    cachePath = appDataPath;
    return appDataPath;
  }
  else {
    return NULL_STRW;
  }
}

std::wstring GetExePath()
{
  WCHAR wPath[MAX_PATH] = {0};
  auto sz               = GetModuleFileName(NULL, wPath, MAX_PATH);

  if (sz == 0)
    return NULL_STRW;

  for (int n = sz - 1; n > 0; n--) {
    if (wPath[n] == '\\') {
      wPath[n + 1] = 0;
      break;
    }
  }

  return wPath;
}

time_t FileTimeToUnixTime(const FILETIME &ft)
{
  ULARGE_INTEGER ull;
  ull.LowPart  = ft.dwLowDateTime;
  ull.HighPart = ft.dwHighDateTime;
  return static_cast<time_t>((ull.QuadPart) - 10000000ULL * 11644473600ULL);
}

time_t NowToUnixTime()
{
  FILETIME fileTime;
  SYSTEMTIME systemTime;
  GetSystemTime(&systemTime);

  if (!SystemTimeToFileTime(&systemTime, &fileTime)) {
    return 0;
  }
  return FileTimeToUnixTime(fileTime);
}

int64_t GetFileLastWriteTime(const std::wstring &fileName)
{
  HANDLE hFile = CreateFile(fileName.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
    FILE_ATTRIBUTE_NORMAL, NULL);

  if (hFile == INVALID_HANDLE_VALUE) {
    return 0;
  }

  FILETIME creationTime, lastAccessTime, lastWriteTime;
  if (!GetFileTime(hFile, &creationTime, &lastAccessTime, &lastWriteTime)) {
    CloseHandle(hFile);
    return 0;
  }
  CloseHandle(hFile);
  return FileTimeToUnixTime(lastWriteTime);
}

int64_t GetFileLength(const std::wstring &filePath)
{
  HANDLE hFile = CreateFile(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
    FILE_ATTRIBUTE_NORMAL, NULL);

  if (hFile == INVALID_HANDLE_VALUE) {
    return -1;
  }

  LARGE_INTEGER fileSize;
  if (!GetFileSizeEx(hFile, &fileSize)) {
    CloseHandle(hFile);
    return -1;
  }

  CloseHandle(hFile);
  return fileSize.QuadPart;
}

std::wstring GetParentDirectory(const std::wstring &filePath)
{
  size_t lastSlash = filePath.find_last_of(L"\\/");
  if (lastSlash != std::wstring::npos) {
    return filePath.substr(0, lastSlash);
  }
  return L"";
}

bool EnsureDirectoryExists(const std::wstring &filePath)
{
  std::wstring parentDir = GetParentDirectory(filePath);

  if (parentDir.empty()) {
    return false;
  }
  parentDir  = FormatPathW(parentDir, '\\');
  int result = SHCreateDirectoryEx(NULL, parentDir.c_str(), NULL);
  if (result == ERROR_SUCCESS || result == ERROR_ALREADY_EXISTS) {
    return true;
  }
  else {
    return false;
  }
}

namespace fs = std::filesystem;
void GetFilesRecursive(const std::wstring &directory, std::vector<std::wstring> &files)
{
  if (!PathFileExists(directory.c_str())) {
    return;
  }

  fs::path dir = directory;
  for (const auto &entry : fs::directory_iterator(dir)) {
    if (fs::is_directory(entry)) {
      GetFilesRecursive(entry.path(), files);
    }
    else if (fs::is_regular_file(entry)) {
      files.push_back(entry.path().wstring());
  }
  }
}

int CalculateMatchDegree(const std::string &text, const std::string &pattern)
{
  if (pattern.empty() || text.empty()) return 0;

  auto it = std::search(
    text.begin(), text.end(),
    pattern.begin(), pattern.end(),
    [](char ch1, char ch2) { return std::tolower(static_cast<unsigned char>(ch1)) == std::tolower(static_cast<unsigned char>(ch2)); }
  );

  if (it == text.end()) return 0;

  int pos = static_cast<int>(std::distance(text.begin(), it));
  int distToEnd = static_cast<int>(text.length() - (pos + pattern.length()));

  // Scoring logic:
  // 1. Found substring: Base 10000
  // 2. Further from start: Lower score (penalty pos * 100)
  // 3. Further from end: Lower score (penalty distToEnd * 10)
  int score = 100000 - (pos * 20) - (distToEnd * 10);

  return std::max(1, score);
}

std::vector<int> GetMatchIndices(const std::string &text, const std::string &pattern)
{
  std::vector<int> indices;
  if (pattern.empty() || text.empty()) return indices;

  auto it = std::search(
    text.begin(), text.end(),
    pattern.begin(), pattern.end(),
    [](char ch1, char ch2) { return std::tolower(static_cast<unsigned char>(ch1)) == std::tolower(static_cast<unsigned char>(ch2)); }
  );

  if (it != text.end()) {
    int pos = static_cast<int>(std::distance(text.begin(), it));
    for (int i = 0; i < (int)pattern.length(); ++i) {
      indices.push_back(pos + i);
    }
  }

  return indices;
}