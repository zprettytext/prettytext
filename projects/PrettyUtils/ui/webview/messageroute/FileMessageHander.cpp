#include "stdafx.h"
#include "FileMessageHander.h"
#include "TauriBridge.h"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <knownfolders.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <system_error>

namespace fs = std::filesystem;

#define REGISTER_JS_HANDER(api, f)                                                                           \
    jsHanders_.insert(std::make_pair(api,                                                                    \
        std::bind(&FileMessageHander::f, this, std::placeholders::_1)))

namespace {

const char kBase64Table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const std::string& input)
{
  std::string out;
  out.reserve(((input.size() + 2) / 3) * 4);
  size_t i = 0;
  const size_t len = input.size();
  while (i + 3 <= len)
  {
    unsigned b0 = (unsigned char)input[i];
    unsigned b1 = (unsigned char)input[i + 1];
    unsigned b2 = (unsigned char)input[i + 2];
    out.push_back(kBase64Table[b0 >> 2]);
    out.push_back(kBase64Table[((b0 & 0x03) << 4) | (b1 >> 4)]);
    out.push_back(kBase64Table[((b1 & 0x0F) << 2) | (b2 >> 6)]);
    out.push_back(kBase64Table[b2 & 0x3F]);
    i += 3;
  }
  if (i + 1 == len)
  {
    unsigned b0 = (unsigned char)input[i];
    out.push_back(kBase64Table[b0 >> 2]);
    out.push_back(kBase64Table[(b0 & 0x03) << 4]);
    out.append("==");
  }
  else if (i + 2 == len)
  {
    unsigned b0 = (unsigned char)input[i];
    unsigned b1 = (unsigned char)input[i + 1];
    out.push_back(kBase64Table[b0 >> 2]);
    out.push_back(kBase64Table[((b0 & 0x03) << 4) | (b1 >> 4)]);
    out.push_back(kBase64Table[(b1 & 0x0F) << 2]);
    out.push_back('=');
  }
  return out;
}

int Base64CharValue(unsigned char c)
{
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool Base64Decode(const std::string& input, std::string& output)
{
  output.clear();
  int val = 0;
  int bits = -8;
  for (unsigned char c : input)
  {
    if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t')
    {
      continue;
    }
    const int d = Base64CharValue(c);
    if (d < 0) return false;
    val = (val << 6) | d;
    bits += 6;
    if (bits >= 0)
    {
      output.push_back((char)((val >> bits) & 0xFF));
      bits -= 8;
    }
  }
  return true;
}

bool GetStringParam(const json& paras, const char* key, std::wstring& value)
{
  if (!paras.is_object() || !paras.contains(key) || !paras[key].is_string())
  {
    return false;
  }
  value = utf2w(paras[key].get<std::string>());
  return true;
}

bool GetStringParam(const json& paras, const char* key, std::string& value)
{
  if (!paras.is_object() || !paras.contains(key) || !paras[key].is_string())
  {
    return false;
  }
  value = paras[key].get<std::string>();
  return true;
}

bool ReadWholeFile(const std::wstring& path, std::string& content)
{
  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) return false;
  content.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  file.close();
  return true;
}

bool WriteWholeFile(const std::wstring& path, const std::string& content)
{
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file.is_open()) return false;
  if (!content.empty())
  {
    file.write(content.data(), (std::streamsize)content.size());
  }
  const bool ok = file.good();
  file.close();
  return ok;
}

// The dialog helper uses the parent HWND only to restore foreground focus after
// the modal closes; fall back to the active window when it is unavailable.
HWND ResolveMainWindow(IWebViewInst* inst)
{
  if (inst != nullptr)
  {
    HWND parent = inst->GetParentWindow();
    if (parent != NULL)
    {
      return parent;
    }
  }
  HWND mainWin = ::GetActiveWindow();
  if (mainWin == NULL)
  {
    mainWin = ::GetForegroundWindow();
  }
  return mainWin;
}

// A folder picker with an owner window and an optional starting folder, written
// here rather than reusing the shared ZwSelectFolder: that helper passes no owner
// window, and dereferences an uninitialised IShellItem whenever the starting
// folder fails to resolve for any reason other than ERROR_FILE_NOT_FOUND /
// ERROR_INVALID_DRIVE.  A starting folder that has been renamed, deleted or left
// on a removed drive is an ordinary case, so the failure would land on the common
// path rather than a rare one.  An unresolved `initial` simply leaves the dialog
// at its own default.
std::wstring ShowFolderDialog(const std::wstring& initial, HWND owner)
{
  std::wstring ret;

  IFileDialog* dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&dlg))))
  {
    return ret;
  }

  DWORD options = 0;
  dlg->GetOptions(&options);
  dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                  FOS_NOCHANGEDIR);

  if (!initial.empty())
  {
    IShellItem* start = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr,
                                              IID_PPV_ARGS(&start))))
    {
      dlg->SetFolder(start);
      start->Release();
    }
  }

  if (SUCCEEDED(dlg->Show(owner)))
  {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->GetResult(&item)))
    {
      PWSTR path = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
      {
        ret = path;
        CoTaskMemFree(path);
      }
      item->Release();
    }
    if (owner != nullptr)
    {
      SetForegroundWindow(owner);
      SetFocus(owner);
    }
  }

  dlg->Release();
  return ret;
}

std::wstring GetKnownFolderPath(const KNOWNFOLDERID& folderId)
{
  PWSTR path = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(folderId, 0, NULL, &path)))
  {
    std::wstring result(path);
    CoTaskMemFree(path);
    return result;
  }
  return L"";
}

// The folder the generic Save As dialog proposes when the caller supplies only a
// file name: Videos, degrading through Downloads and Documents.
std::wstring DefaultSaveFolder()
{
  const KNOWNFOLDERID* candidates[] = {&FOLDERID_Videos, &FOLDERID_Downloads,
                                       &FOLDERID_Documents};
  for (const KNOWNFOLDERID* id : candidates)
  {
    const std::wstring dir = GetKnownFolderPath(*id);
    if (!dir.empty()) return dir;
  }
  return L"";
}

// Force `ext` (with or without the leading dot) onto `path`, replacing any other
// extension.  The shared dialog already appends one, but it takes the extension
// from whichever filter is selected, which is not reliable enough for a caller
// that needs a specific type.
std::wstring EnsureExtension(const std::wstring& path, const std::string& ext)
{
  if (path.empty() || ext.empty()) return path;

  std::wstring extW = utf2w(ext);
  if (extW.empty()) return path;
  if (extW.front() != L'.') extW.insert(extW.begin(), L'.');

  const wchar_t* current = PathFindExtensionW(path.c_str());
  const bool hasExt = (current != nullptr && *current != L'\0');
  if (hasExt && _wcsicmp(current, extW.c_str()) == 0) return path;

  const size_t stem = hasExt ? (size_t)(current - path.c_str()) : path.length();
  return path.substr(0, stem) + extW;
}

std::wstring TrimTrailingSeparator(const std::wstring& path)
{
  std::wstring result = path;
  // Keep a drive root like "C:\" intact (length 3).
  while (result.size() > 3 && (result.back() == L'\\' || result.back() == L'/'))
  {
    result.pop_back();
  }
  return result;
}

} // namespace

FileMessageHander::FileMessageHander()
{
  REGISTER_JS_HANDER("file_read_text", OnJs2C_ReadFileText);
  REGISTER_JS_HANDER("file_read_binary", OnJs2C_ReadFileBinary);
  REGISTER_JS_HANDER("file_write_text", OnJs2C_WriteFileText);
  REGISTER_JS_HANDER("file_write_binary", OnJs2C_WriteFileBinary);
  REGISTER_JS_HANDER("file_create", OnJs2C_CreateFile);
  REGISTER_JS_HANDER("file_delete", OnJs2C_DeleteFile);
  REGISTER_JS_HANDER("file_copy", OnJs2C_CopyFile);
  REGISTER_JS_HANDER("file_stat", OnJs2C_StatFile);
  REGISTER_JS_HANDER("file_select", OnJs2C_SelectFile);
  REGISTER_JS_HANDER("dir_get_common", OnJs2C_GetCommonDirectory);
  REGISTER_JS_HANDER("dir_create", OnJs2C_CreateDirectory);
  REGISTER_JS_HANDER("dir_exists", OnJs2C_DirectoryExists);
  REGISTER_JS_HANDER("dir_list", OnJs2C_ListDirectory);
}

void FileMessageHander::RegisterAsyncHandlers(TauriBridge& bridge)
{
  // dir_select is modal, so the dialog is opened from the UI thread's own loop
  // instead of inside the WebView2 message callback, which would spin a nested
  // message pump there.
  bridge.RegisterAsyncHandler("dir_select", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;

    std::wstring initial;
    if (ci.paras.is_object())
    {
      auto it = ci.paras.find("defaultPath");
      if (it != ci.paras.end() && it->is_string())
      {
        const std::string s = it->get<std::string>();
        if (!s.empty()) initial = utf2w(s);
      }
    }

    TaskManager::Singleton().PostUITask([info, initial]() {
      const std::wstring picked =
          ShowFolderDialog(initial, ResolveMainWindow(info.inst));

      json res = json::object();
      res["ok"] = true;
      res["canceled"] = picked.empty();
      res["path"] = picked.empty() ? std::string() : w2utf(picked);
      JsCallParser::InvokeTauriCallback(info, res);
    });
  });

  // file_save is modal as well: a Save As dialog for any page. `defaultPath` is
  // a full prefill path; `defaultName` alone lands in DefaultSaveFolder().
  bridge.RegisterAsyncHandler("file_save", [](const JsCallInfo& ci) {
    const JsCallInfo info = ci;

    std::wstring defaultPath;
    std::wstring defaultName;
    std::string defaultExtension;
    std::map<std::string, std::string> filters;

    if (ci.paras.is_object())
    {
      auto pathIt = ci.paras.find("defaultPath");
      if (pathIt != ci.paras.end() && pathIt->is_string())
      {
        const std::string s = pathIt->get<std::string>();
        if (!s.empty()) defaultPath = utf2w(s);
      }

      auto nameIt = ci.paras.find("defaultName");
      if (nameIt != ci.paras.end() && nameIt->is_string())
      {
        defaultName = utf2w(nameIt->get<std::string>());
      }

      auto extIt = ci.paras.find("defaultExtension");
      if (extIt != ci.paras.end() && extIt->is_string())
      {
        defaultExtension = extIt->get<std::string>();
      }

      auto filtersIt = ci.paras.find("filters");
      if (filtersIt != ci.paras.end() && filtersIt->is_array())
      {
        for (const auto& f : *filtersIt)
        {
          if (!f.is_object()) continue;
          auto name = f.find("name");
          auto pattern = f.find("pattern");
          if (name != f.end() && name->is_string() && pattern != f.end() &&
              pattern->is_string())
          {
            filters[name->get<std::string>()] = pattern->get<std::string>();
          }
        }
      }
    }

    if (defaultPath.empty() && !defaultName.empty())
    {
      const std::wstring dir = DefaultSaveFolder();
      defaultPath = defaultName;
      if (!dir.empty())
      {
        defaultPath = dir;
        if (defaultPath.back() != L'\\') defaultPath += L'\\';
        defaultPath += defaultName;
      }
    }

    TaskManager::Singleton().PostUITask(
        [info, defaultPath, defaultExtension, filters]() {
      const std::wstring picked =
          ShowSaveFileDialog(defaultPath, filters, ResolveMainWindow(info.inst));

      json res = json::object();
      res["ok"] = true;
      res["canceled"] = picked.empty();
      res["path"] = picked.empty()
                        ? std::string()
                        : w2utf(EnsureExtension(picked, defaultExtension));
      JsCallParser::InvokeTauriCallback(info, res);
    });
  });
}

bool FileMessageHander::HanderJsCall(const JsCallInfo& callInfo)
{
  try
  {
    return BaseRequestMessageHander::HanderJsCall(callInfo);
  }
  catch (const std::exception& e)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, std::string("file command exception: ") + e.what());
    return true;
  }
  catch (...)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file command exception");
    return true;
  }
}

void FileMessageHander::OnJs2C_ReadFileText(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_read_text: missing or invalid 'path'");
    return;
  }

  std::string content;
  if (!ReadWholeFile(path, content))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_read_text: failed to read file");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, content);
}

void FileMessageHander::OnJs2C_ReadFileBinary(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_read_binary: missing or invalid 'path'");
    return;
  }

  std::string content;
  if (!ReadWholeFile(path, content))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_read_binary: failed to read file");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, Base64Encode(content));
}

void FileMessageHander::OnJs2C_WriteFileText(const JsCallInfo& callInfo)
{
  std::wstring path;
  std::string content;
  if (!GetStringParam(callInfo.paras, "path", path) ||
      !GetStringParam(callInfo.paras, "content", content))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_write_text: missing or invalid 'path'/'content'");
    return;
  }

  if (!WriteWholeFile(path, content))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_write_text: failed to write file");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_WriteFileBinary(const JsCallInfo& callInfo)
{
  std::wstring path;
  std::string base64Content;
  if (!GetStringParam(callInfo.paras, "path", path) ||
      !GetStringParam(callInfo.paras, "content", base64Content))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_write_binary: missing or invalid 'path'/'content'");
    return;
  }

  std::string bytes;
  if (!Base64Decode(base64Content, bytes))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_write_binary: invalid base64 content");
    return;
  }
  if (!WriteWholeFile(path, bytes))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_write_binary: failed to write file");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_CreateFile(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_create: missing or invalid 'path'");
    return;
  }

  std::error_code ec;
  const bool exists = fs::exists(path, ec);
  if (ec)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_create: " + ec.message());
    return;
  }
  if (exists)
  {
    const bool isFile = fs::is_regular_file(path, ec) && !ec;
    if (!isFile)
    {
      JsCallParser::InvokeTauriErrorCallback(callInfo, "file_create: path exists but is not a regular file");
      return;
    }
    // Idempotent no-op when the file already exists.
    JsCallParser::InvokeTauriCallback(callInfo, json(true));
    return;
  }

  if (!WriteWholeFile(path, std::string()))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_create: failed to create file");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_DeleteFile(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_delete: missing or invalid 'path'");
    return;
  }

  std::error_code ec;
  const bool removed = fs::remove(path, ec);
  if (ec)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_delete: " + ec.message());
    return;
  }
  if (!removed)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_delete: file does not exist");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_CopyFile(const JsCallInfo& callInfo)
{
  std::wstring source;
  std::wstring dest;
  if (!GetStringParam(callInfo.paras, "source", source) ||
      !GetStringParam(callInfo.paras, "dest", dest))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_copy: missing or invalid 'source'/'dest'");
    return;
  }

  std::error_code ec;
  const bool copied = fs::copy_file(source, dest, fs::copy_options::overwrite_existing, ec);
  if (ec || !copied)
  {
    const std::string reason = ec ? ec.message() : "unknown error";
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_copy: failed to copy file: " + reason);
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_StatFile(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_stat: missing or invalid 'path'");
    return;
  }

  // Only the size is wanted, so the file is never opened: a 2 GB attachment
  // costs the same as an empty one. Exists so the Todo page can label an
  // attachment card without pulling its bytes across the bridge.
  std::error_code ec;
  const std::uintmax_t size = fs::file_size(path, ec);
  if (ec)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "file_stat: failed to stat file: " + ec.message());
    return;
  }

  json res = json::object();
  res["size"] = size;
  JsCallParser::InvokeTauriCallback(callInfo, res);
}

void FileMessageHander::OnJs2C_SelectFile(const JsCallInfo& callInfo)
{
  std::map<std::string, std::string> fileTypes;
  if (callInfo.paras.is_object() && callInfo.paras.contains("filters") &&
      callInfo.paras["filters"].is_array())
  {
    for (const auto& item : callInfo.paras["filters"])
    {
      if (item.is_object() && item.contains("name") && item.contains("pattern") &&
          item["name"].is_string() && item["pattern"].is_string())
      {
        fileTypes[item["name"].get<std::string>()] = item["pattern"].get<std::string>();
      }
    }
  }

  // multiple: 默认单选;true 时多选,返回路径数组
  bool multiple = false;
  if (callInfo.paras.is_object() && callInfo.paras.contains("multiple") &&
      callInfo.paras["multiple"].is_boolean())
  {
    multiple = callInfo.paras["multiple"].get<bool>();
  }

  if (multiple)
  {
    const std::vector<std::wstring> paths =
        OpenSelectFileDlgAndSelectFile(L"", fileTypes, true, ResolveMainWindow(callInfo.inst));
    json result = json::array();
    for (const auto& p : paths)
    {
      result.push_back(w2utf(p));
    }
    JsCallParser::InvokeTauriCallback(callInfo, result);
    return;
  }

  const std::vector<std::wstring> paths =
      OpenSelectFileDlgAndSelectFile(L"", fileTypes, false, ResolveMainWindow(callInfo.inst));
  const std::wstring selected = paths.empty() ? L"" : paths.front();
  if (selected.empty())
  {
    // User canceled the dialog.
    JsCallParser::InvokeTauriCallback(callInfo, "");
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, w2utf(selected));
}

void FileMessageHander::OnJs2C_GetCommonDirectory(const JsCallInfo& callInfo)
{
  std::string kind;
  if (!GetStringParam(callInfo.paras, "kind", kind))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_get_common: missing or invalid 'kind'");
    return;
  }

  std::wstring path;
  if (kind == "downloads")
  {
    path = GetKnownFolderPath(FOLDERID_Downloads);
  }
  else if (kind == "appData")
  {
    path = GetAppDataFolderPath();
  }
  else if (kind == "desktop")
  {
    path = GetDesktopPath();
  }
  else if (kind == "documents")
  {
    path = GetKnownFolderPath(FOLDERID_Documents);
  }
  else if (kind == "temp")
  {
    path = GetTempsPath();
  }
  else if (kind == "exec")
  {
    path = GetExecPath();
  }
  else
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_get_common: unknown kind: " + kind);
    return;
  }

  if (path.empty())
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_get_common: failed to resolve directory for kind: " + kind);
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, w2utf(TrimTrailingSeparator(path)));
}

void FileMessageHander::OnJs2C_CreateDirectory(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_create: missing or invalid 'path'");
    return;
  }

  std::error_code ec;
  fs::create_directories(path, ec);
  if (ec)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_create: failed to create directory: " + ec.message());
    return;
  }
  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

void FileMessageHander::OnJs2C_DirectoryExists(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_exists: missing or invalid 'path'");
    return;
  }

  std::error_code ec;
  const bool exists = fs::exists(path, ec) && !ec && fs::is_directory(path, ec) && !ec;
  JsCallParser::InvokeTauriCallback(callInfo, exists ? json(true) : json(false));
}

void FileMessageHander::OnJs2C_ListDirectory(const JsCallInfo& callInfo)
{
  std::wstring path;
  if (!GetStringParam(callInfo.paras, "path", path))
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "dir_list: missing or invalid 'path'");
    return;
  }

  // Optional case-insensitive extension filter, e.g. [".png", ".jpg"].
  std::vector<std::wstring> exts;
  if (callInfo.paras.is_object() && callInfo.paras.contains("exts") &&
      callInfo.paras["exts"].is_array())
  {
    for (const auto& item : callInfo.paras["exts"])
    {
      if (!item.is_string())
      {
        continue;
      }
      std::wstring ext = utf2w(item.get<std::string>());
      if (ext.empty())
      {
        continue;
      }
      if (ext.front() != L'.')
      {
        ext.insert(ext.begin(), L'.');
      }
      for (wchar_t& c : ext)
      {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
      }
      exts.push_back(std::move(ext));
    }
  }

  const bool includeDirs = callInfo.paras.is_object() && callInfo.paras.value("includeDirs", false);

  std::error_code ec;
  if (!fs::is_directory(path, ec) || ec)
  {
    JsCallParser::InvokeTauriErrorCallback(
        callInfo, "dir_list: not a directory: " + (ec ? ec.message() : std::string("path")));
    return;
  }

  json entries = json::array();
  fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
  const fs::directory_iterator end;
  for (; !ec && it != end; it.increment(ec))
  {
    const fs::directory_entry& entry = *it;
    std::error_code itemEc;
    const bool isDir = entry.is_directory(itemEc);
    if (itemEc)
    {
      continue;
    }

    if (isDir)
    {
      if (!includeDirs)
      {
        continue;
      }
    }
    else if (!exts.empty())
    {
      std::wstring ext = entry.path().extension().wstring();
      for (wchar_t& c : ext)
      {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
      }
      bool matched = false;
      for (const std::wstring& candidate : exts)
      {
        if (ext == candidate)
        {
          matched = true;
          break;
        }
      }
      if (!matched)
      {
        continue;
      }
    }

    json item = json::object();
    item["name"]  = w2utf(entry.path().filename().wstring());
    item["path"]  = w2utf(entry.path().wstring());
    item["isDir"] = isDir;

    unsigned long long size = 0;
    unsigned long long mtime = 0;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(entry.path().c_str(), GetFileExInfoStandard, &fad))
    {
      size = ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
      ULARGE_INTEGER lastWrite;
      lastWrite.LowPart  = fad.ftLastWriteTime.dwLowDateTime;
      lastWrite.HighPart = fad.ftLastWriteTime.dwHighDateTime;
      // FILETIME is 100ns ticks since 1601; shift to Unix seconds.
      const unsigned long long ticks = lastWrite.QuadPart / 10000000ULL;
      mtime = ticks > 11644473600ULL ? ticks - 11644473600ULL : 0;
    }
    item["size"]  = size;
    item["mtime"] = mtime;
    entries.push_back(std::move(item));
  }

  json res = json::object();
  res["path"]    = w2utf(path);
  res["entries"] = std::move(entries);
  JsCallParser::InvokeTauriCallback(callInfo, res);
}
