#include "stdafx.h"
#include "OsMessageHander.h"
#include "TauriEventBridge.h"
#include "PseudoConsole.h"
#include <shellapi.h>
#include <ShlObj.h>
#include <Shlwapi.h>
#include <wincontypes.h>
#include "PrettyUtils/ui/webview/UnifyWebView.h"
#include "PrettyUtils/base/common/ProcessHelper.h"
#include "PrettyUtils/base/common/TaskManager.h"

namespace fs = std::filesystem;
#define REGISTER_JS_HANDER(api, f)                                                                           \
    jsHanders_.insert(std::make_pair(api,                                                                    \
        std::bind(&OsMessageHander::f, this, std::placeholders::_1)))


OsMessageHander::OsMessageHander()
{
  REGISTER_JS_HANDER("OpenFilePath", OnJs2C_OpenFilePath);
  REGISTER_JS_HANDER("OpenFile", OnJs2C_OpenFile);
  REGISTER_JS_HANDER("GetFileFromSysPathSelectDlg", OnJs2C_GetFileFromSysPathSelectDlg);
  REGISTER_JS_HANDER("GetPathFromSysPathSelectDlg", OnJs2C_GetPathFromSysPathSelectDlg);
  REGISTER_JS_HANDER("GetFileContent", OnJs2C_GetFileContent);
  REGISTER_JS_HANDER("action/open-in-browser", OnJs2C_OpenUrlInSystemBrowser);
  REGISTER_JS_HANDER("CompileSlution", OnJs2C_CompileSlution); 
  REGISTER_JS_HANDER("action/run-script", OnJs2C_RunScript);
  REGISTER_JS_HANDER("GetSubFoldersInPath", OnJs2C_GetSubFoldersInPath);
  REGISTER_JS_HANDER("GenerateTmpFolder", OnJs2C_GenerateTmpFolder);
  REGISTER_JS_HANDER("GetAllFilesWithExt", OnJs2C_GetAllFilesWithExt);
  REGISTER_JS_HANDER("GetOccupyProcess", OnJs2C_GetOccupyProcess);
  REGISTER_JS_HANDER("KillProcess", OnJs2C_KillProcess);
  REGISTER_JS_HANDER("GetProcessPath", OnJs2C_GetProcessPath);
  
  // Terminal APIs
  REGISTER_JS_HANDER("createTerminal", OnJs2C_CreateTerminal);
  REGISTER_JS_HANDER("writeToTerminal", OnJs2C_WriteToTerminal);
  REGISTER_JS_HANDER("resizeTerminal", OnJs2C_ResizeTerminal);
  REGISTER_JS_HANDER("closeTerminal", OnJs2C_CloseTerminal);
  REGISTER_JS_HANDER("setTerminalTitle", OnJs2C_setTerminalTitle);
}

void OsMessageHander::OnJs2C_GetFileContent(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  std::wstring srcPath = utf2w(callInfo.paras["filePath"]);

  std::ifstream file(srcPath);
  if (!file.is_open()) {
    return;
  }

  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  file.close();

  JsCallParser parser;
  std::string resJson = parser.GenResponseForJs2NativeCall(callInfo
    , content
    , 200, true, 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_OpenFilePath(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("filePath"))
  {
    return;
  }
  int code = 0;
  std::string errMessage;

  std::filesystem::path filepath(std::string(callInfo.paras["filePath"]));
  std::wstring  wfilePath = utf2w(filepath.string());
  LPITEMIDLIST pidl = ILCreateFromPath(wfilePath.c_str());
  if (pidl) {
    SHOpenFolderAndSelectItems(pidl, 0, 0, 0);
    ILFree(pidl);
  }
  else
  {
    code = -1;
    errMessage = "file not exist";
  }

  JsCallParser parser;
  std::string resJson = parser.GenSimpleTextResponse(callInfo
    , ""
    , code, errMessage);
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_OpenFile(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("filePath"))
  {
    return;
  }

  std::filesystem::path filepath(std::string(callInfo.paras["filePath"]));
  std::wstring  wfilePath = utf2w(filepath.string());
  ShellExecute(NULL, L"open", wfilePath.c_str(), NULL, NULL, SW_SHOWNORMAL);

  JsCallParser parser;
  std::string resJson = parser.GenSimpleTextResponse(callInfo
    , ""
    , 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_GetSubFoldersInPath(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("filePath"))
  {
    return;
  }
  std::wstring filePath = utf2w(callInfo.paras["filePath"]);
  std::vector<std::string> dirs;

  WIN32_FIND_DATA findFileData;
  HANDLE hFind = FindFirstFile((filePath + L"\\*").c_str(), &findFileData);

  if (hFind == INVALID_HANDLE_VALUE) {
    std::wcerr << L"Error searching for subdirectories in directory: " << filePath << std::endl;
    return;
  }

  do {
    if ((findFileData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
      wcscmp(findFileData.cFileName, L".") != 0 &&
      wcscmp(findFileData.cFileName, L"..") != 0) {
       std::wcout << findFileData.cFileName << std::endl;
       dirs.emplace_back(w2utf(findFileData.cFileName));
    }
  } while (FindNextFile(hFind, &findFileData) != 0);

  FindClose(hFind);

  json res;
  res["dirs"] = dirs;

  JsCallParser parser;
  std::string resJson = parser.GenSimpleResponse(callInfo, res, 0, "");
  inst->PostWebMessage(utf2w(resJson));
}


void OsMessageHander::OnJs2C_GetFileFromSysPathSelectDlg(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("filterName") || !callInfo.paras.contains("filterValue"))
  {
    return;
  }
  std::wstring name = utf2w(callInfo.paras["filterName"]);
  std::wstring filterValue = utf2w(callInfo.paras["filterValue"]);
  std::string selectPath;
  IFileOpenDialog* pFileOpenDialog = NULL;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, (void**)&pFileOpenDialog);
  if (SUCCEEDED(hr)) {
    COMDLG_FILTERSPEC filter[] = {
        { name.c_str(), filterValue.c_str() },
    };
    pFileOpenDialog->SetFileTypes(_countof(filter), filter);

    hr = pFileOpenDialog->Show(NULL);
    if (SUCCEEDED(hr)) {
      IShellItem* pItem = NULL;
      hr = pFileOpenDialog->GetResult(&pItem);
      if (SUCCEEDED(hr)) {
        LPWSTR filePath = NULL;
        pItem->GetDisplayName(SIGDN_FILESYSPATH, &filePath);
        selectPath = w2utf(filePath);
        CoTaskMemFree(filePath);
        pItem->Release();
      }
    }

    pFileOpenDialog->Release();
  }

  JsCallParser parser;
  std::string resJson = parser.GenResponseForJs2NativeCall(callInfo, selectPath, 200, true, 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_GetPathFromSysPathSelectDlg(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  std::string selectPath;
  IFileDialog* pFolderDialog = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pFolderDialog));

  if (SUCCEEDED(hr)) {
    DWORD options;
    pFolderDialog->GetOptions(&options);
    pFolderDialog->SetOptions(options | FOS_PICKFOLDERS);

    hr = pFolderDialog->Show(nullptr);

    if (SUCCEEDED(hr)) {
      IShellItem* pItem;
      hr = pFolderDialog->GetResult(&pItem);

      if (SUCCEEDED(hr)) {
        PWSTR pszFolderPath;
        hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFolderPath);

        if (SUCCEEDED(hr)) {
          selectPath = w2utf(pszFolderPath);
          CoTaskMemFree(pszFolderPath);
        }

        pItem->Release();
      }
    }

    pFolderDialog->Release();
  }

  JsCallParser parser;
  std::string resJson = parser.GenResponseForJs2NativeCall(callInfo, selectPath, 200, true, 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_OpenUrlInSystemBrowser(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("url") || nullptr == inst)
  {
    return;
  }
  std::string url = callInfo.paras["url"];

  int error = -1;
  HINSTANCE result = ShellExecuteA(NULL,"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
  if ((intptr_t)result > 32) {
    error = 0;
  }
  
  JsCallParser parser;
  std::string resJson = parser.GenSimpleTextResponse(callInfo, "", error, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_CompileSlution(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
 
  std::string projectDir = callInfo.paras["slnPath"];
  std::string arch = callInfo.paras["arch"];
  std::string config = callInfo.paras["config"];

  std::string msbuid;
  for (char a = 'c'; a < 'g'; a++)
  {
    msbuid = a;
    msbuid += ":\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Professional\\MSBuild\\Current\\Bin\\MSBuild.exe";
    if (PathFileExistsA(msbuid.c_str()))
    {
      break;
    }
  }

  if (PathFileExistsA(projectDir.c_str()))
  {
    std::string cmd = "\"";
    cmd += msbuid;
    cmd += "\" /p:Platform=";
    cmd += arch;

    cmd += " /p:Configuration=";
    cmd += config;

    //cmd += " /t:Rebuild";
    /*SYSTEM_INFO systemInfo;
    GetSystemInfo(&systemInfo);
    cmd += " /m:";
    cmd += std::to_string(systemInfo.dwNumberOfProcessors - 1);*/

    cmd += " \"";
    cmd += projectDir;
    cmd += "\"";

    /*TaskManger::SingleInstance().PostWorkerTask([inst,this, callInfo, cmd]() {
      ProcessHelper  process;
      process.SetCommand(utf2w(cmd.c_str()).c_str());
      process.CreateChildProcess(true, true);
      bool isSuccess = process._exitCode == 0;
      TaskManger::SingleInstance().PostUITask([inst,callInfo, isSuccess, this] {
        JsCallParser parser;
        std::string resJson = parser.GenResponseForJs2NativeCall(callInfo, "", 200, isSuccess, 0, "");
        inst->PostWebMessage(utf2w(resJson));
        });
      });*/
  }
  else
  {
    JsCallParser parser;
    std::string resJson = parser.GenResponseForJs2NativeCall(callInfo
      , ""
      , 200, false, -1, "Compile sln fail, path not found: " + projectDir);
    inst->PostWebMessage(utf2w(resJson));
  }
}


void OsMessageHander::OnJs2C_RunScript(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("script"))
  {
    return;
  }
 
  std::wstring script = utf2w(callInfo.paras["script"]);


  TaskManager::Singleton().PostWorkerTask([this, script, inst, callInfo]() {
    ProcessHelper      process;
  
    process.SetCommand(script.c_str());
    std::string errorText;
    std::string outText;
    int exitCode = process.CreateChildProcessGetStdOutAndStdError(outText, errorText);


    TaskManager::Singleton().PostUITask([inst, errorText, outText, exitCode, callInfo] {
      json res;
      res["isRunning"] = false;
      res["exitCode"] = exitCode;
      res["stdOut"] = outText;
      res["stdError"] = errorText;

      JsCallParser parser;
      std::string resJson = parser.GenSimpleResponse(callInfo
        , res
        , 0, "");
        inst->PostWebMessage(utf2w(resJson));
      });
    });
}

void OsMessageHander::OnJs2C_GenerateTmpFolder(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  char tempPath[MAX_PATH];
  if (!GetTempPathA(MAX_PATH, tempPath)) {
    return;
  }

  std::string tempFolderName = std::string(tempPath) + "devhelper";

  if (!CreateDirectoryA(tempFolderName.c_str(), NULL)) {
    if (GetLastError() != ERROR_ALREADY_EXISTS) {
      return;
    }
  }

  JsCallParser parser;
  std::string  resJson = parser.GenSimpleResponse(callInfo
    , tempFolderName
    , 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void listFilesWithExtensionRecursively(const fs::path& directory, const std::wstring& extension, std::vector<std::string> &paths) {
  for (const auto& entry : fs::directory_iterator(directory)) {
    if (entry.is_regular_file() && entry.path().extension() == extension) {
      paths.push_back(w2utf(entry.path()));
    }
    else if (entry.is_directory()) {
      listFilesWithExtensionRecursively(entry.path(), extension, paths);
    }
  }
}

void OsMessageHander::OnJs2C_GetAllFilesWithExt(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("path") || !callInfo.paras.contains("ext"))
  {
    return;
  }
  std::wstring path = utf2w(callInfo.paras["path"]);
  std::wstring ext = utf2w(callInfo.paras["ext"]);

  std::vector<std::string> paths;
  listFilesWithExtensionRecursively(path, ext, paths);

  JsCallParser parser;
  json res = paths;

  std::string  resJson = parser.GenSimpleResponse(callInfo
    , res
    , 0, "");
  inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_GetOccupyProcess(const JsCallInfo& callInfo)
{
    IWebViewInst* inst = callInfo.inst;
    if (!callInfo.paras.contains("path")) {
        return;
    }

    std::wstring path = utf2w(callInfo.paras["path"]);

    TaskManager::Singleton().PostWorkerTask([inst, callInfo, path]() {
       
        ProcessHelper process;
        std::wstring cmd(L"\"" + GetExecPath() + L"handle64.exe\"");
        cmd += L" \"";
        cmd += path;
        cmd += L"\"";

        process.SetCommand(cmd.c_str());
        std::string errorText;
        std::string outText;
        int exitCode = process.CreateChildProcessGetStdOutAndStdError(outText, errorText);

        TaskManager::Singleton().PostUITask([inst, errorText, outText, exitCode, callInfo] {
            json res;
            res["exitCode"]  = exitCode;
            res["stdout"]    = outText;
            res["stderr"]    = errorText;

            JsCallParser parser;
            std::string resJson = parser.GenSimpleResponse(callInfo, res, 0, "");
            inst->PostWebMessage(utf2w(resJson));
        });
    });
}

void OsMessageHander::OnJs2C_KillProcess(const JsCallInfo& callInfo)
{
    IWebViewInst* inst = callInfo.inst;
    if (!callInfo.paras.contains("pid")) {
        return;
    }

    int pid = callInfo.paras["pid"];
    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    bool success = false;
    if (hProcess != NULL) {
        if (TerminateProcess(hProcess, 0)) {
            success = true;
        }
        CloseHandle(hProcess);
    }

    JsCallParser parser;
    std::string resJson = parser.GenSimpleResponse(callInfo, "", success ? 0 : -1, success ? "" : "Failed to terminate process");
    inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnJs2C_GetProcessPath(const JsCallInfo& callInfo)
{
    IWebViewInst* inst = callInfo.inst;
    if (!callInfo.paras.contains("pid")) {
        return;
    }

    int pid = callInfo.paras["pid"];
  std::wstring path = GetProcessExePath(pid);

  JsCallParser parser;
  std::string resJson = parser.GenSimpleResponse(callInfo, w2utf(path), 0, "");
  inst->PostWebMessage(utf2w(resJson));
}



void OsMessageHander::NotifyTerminalClosed(IWebViewInst* inst, const std::string& terminalId)
{
  json payload;
  payload["terminalId"] = terminalId;

  TauriEventBridge::EmitTo(inst, "terminalClosed", payload);
}

void OsMessageHander::NotifyTerminalResized(IWebViewInst* inst, const std::string& terminalId, int rows, int cols)
{
  json payload;
  payload["terminalId"] = terminalId;
  payload["rows"] = rows;
  payload["cols"] = cols;

  TauriEventBridge::EmitTo(inst, "terminalResized", payload);
}

// createTerminal API handler
void OsMessageHander::OnJs2C_CreateTerminal(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  int width = 80;
  int height = 24;
  
  if (callInfo.paras.contains("width")) {
    width = callInfo.paras["width"];
  }
  if (callInfo.paras.contains("height")) {
    height = callInfo.paras["height"];
  }
  
  std::wstring shell = L"powershell.exe";
  if (callInfo.paras.contains("shell")) {
      shell = utf2w(callInfo.paras["shell"]);
  }
  
  std::string terminalId = TerminalManager::Instance().CreateTerminal(inst, width, height, shell, this);
  
  if (terminalId.empty()) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "Failed to create pseudo console");
    return;
  }
  
  // Return terminal ID
  json response;
  response["terminalId"] = terminalId;
  
  JsCallParser::InvokeTauriCallback(callInfo, response);
}

// writeToTerminal API handler
void OsMessageHander::OnJs2C_WriteToTerminal(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("terminalId") || !callInfo.paras.contains("data")) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "Missing required parameters");
    return;
  }
  
  std::string terminalId = callInfo.paras["terminalId"];
  std::string data = callInfo.paras["data"];
  
  bool success = TerminalManager::Instance().WriteTerminal(terminalId, data);
  
  if (!success) {
      JsCallParser::InvokeTauriErrorCallback(callInfo, "Terminal not found or failed to write");
      return;
  }
  
  // Return success
  json response;
  response["success"] = true;
  
  JsCallParser::InvokeTauriCallback(callInfo, response);
}

// resizeTerminal API handler
void OsMessageHander::OnJs2C_ResizeTerminal(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("terminalId") || !callInfo.paras.contains("rows") || !callInfo.paras.contains("cols")) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "Missing required parameters");
    return;
  }
  
  std::string terminalId = callInfo.paras["terminalId"];
  int rows = callInfo.paras["rows"];
  int cols = callInfo.paras["cols"];
  
  bool success = TerminalManager::Instance().ResizeTerminal(terminalId, cols, rows, inst);

  if (!success) {
      JsCallParser::InvokeTauriErrorCallback(callInfo, "Terminal not found");
      return;
  }
  
  // Notify terminal resized
  NotifyTerminalResized(inst, terminalId, rows, cols);
  
  // Return success
  json response;
  response["success"] = true;
  
  JsCallParser::InvokeTauriCallback(callInfo, response);
}

// closeTerminal API handler
void OsMessageHander::OnJs2C_CloseTerminal(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("terminalId")) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "Missing required parameters");
    return;
  }
  
  std::string terminalId = callInfo.paras["terminalId"];
  
  TerminalManager::Instance().CloseTerminal(terminalId, inst);
  
  // Notify terminal closed
  NotifyTerminalClosed(inst, terminalId);
  
  // Return success
  json response;
  response["success"] = true;
  
  JsCallParser::InvokeTauriCallback(callInfo, response);
}

void OsMessageHander::OnJs2C_setTerminalTitle(const JsCallInfo& callInfo)
{
  IWebViewInst* inst = callInfo.inst;
  if (!callInfo.paras.contains("terminalId") || !callInfo.paras.contains("title")) {
    return;
  }
  
  std::string terminalId = callInfo.paras["terminalId"];
  std::string title = callInfo.paras["title"];
  
  // For now, we just receive the title update. 
  // In the future, we could store it in TerminalState or notify other parts of the UI.
  // std::cout << "Terminal " << terminalId << " title updated: " << title << std::endl;
  
  JsCallParser::InvokeTauriCallback(callInfo, json());
  // inst->PostWebMessage(utf2w(resJson));
}

void OsMessageHander::OnUnifyWebViewInstanceDestroyed(const std::wstring& guid)
{
  TerminalManager::Instance().CloseAllTerminals(guid);
}
