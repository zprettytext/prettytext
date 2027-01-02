#include "stdafx.h"
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <comdef.h>
#include <wbemidl.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <appmodel.h>
#include <iostream>
#include <vector>
#include <string>
#include <map>
#include <memory>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "kernel32.lib")

struct AppInfo
{
  std::wstring name;
  std::wstring executablePath;
  std::wstring iconPath;
  std::wstring description;
  std::wstring source; // 来源：Desktop, StartMenu, Registry, UWP
};

class WindowsLauncherEnumerator
{
private:
  std::vector<AppInfo> apps;

public:
  // 1. 枚举桌面快捷方式
  void EnumerateDesktopShortcuts()
  {
    wchar_t desktopPath[MAX_PATH];
    if (SHGetSpecialFolderPath(NULL, desktopPath, CSIDL_DESKTOP, FALSE)) {
      EnumerateShortcutsInFolder(desktopPath, L"Desktop");
    }

    // 公共桌面
    if (SHGetSpecialFolderPath(NULL, desktopPath, CSIDL_COMMON_DESKTOPDIRECTORY, FALSE)) {
      EnumerateShortcutsInFolder(desktopPath, L"Desktop");
    }
  }

  // 2. 枚举开始菜单项目
  void EnumerateStartMenuItems()
  {
    wchar_t startMenuPath[MAX_PATH];

    // 用户开始菜单
    if (SHGetSpecialFolderPath(NULL, startMenuPath, CSIDL_STARTMENU, FALSE)) {
      wcscat_s(startMenuPath, L"\\Programs");
      EnumerateShortcutsInFolderRecursive(startMenuPath, L"StartMenu");
    }

    // 公共开始菜单
    if (SHGetSpecialFolderPath(NULL, startMenuPath, CSIDL_COMMON_STARTMENU, FALSE)) {
      wcscat_s(startMenuPath, L"\\Programs");
      EnumerateShortcutsInFolderRecursive(startMenuPath, L"StartMenu");
    }
  }

  // 3. 通过注册表枚举已安装程序
  void EnumerateRegistryPrograms()
  {
    EnumerateRegistryKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
    EnumerateRegistryKey(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall");

    // 64位系统上的32位程序
    EnumerateRegistryKey(HKEY_LOCAL_MACHINE,
      L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall");
  }

  // 4. 枚举UWP应用
  void EnumerateUWPApps()
  {
    UINT32 count        = 0;
    UINT32 bufferLength = 0;

    // 获取包数量和缓冲区大小
    /*LONG result = GetCurrentPackageFullNames(&count, nullptr);
    if (result != ERROR_INSUFFICIENT_BUFFER)
      return;

    std::vector<PWSTR> packageFullNames(count);
    std::vector<wchar_t> buffer(bufferLength);

    result = GetCurrentPackageFullNames(&count, packageFullNames.data());
    if (result == ERROR_SUCCESS) {
      for (UINT32 i = 0; i < count; i++) {
        ProcessUWPPackage(packageFullNames[i]);
      }
    }*/
  }

  // 获取所有应用信息
  const std::vector<AppInfo> &GetAllApps()
  {
    apps.clear();

    std::wcout << L"正在枚举桌面快捷方式..." << std::endl;
    EnumerateDesktopShortcuts();

    std::wcout << L"正在枚举开始菜单项目..." << std::endl;
    EnumerateStartMenuItems();

    std::wcout << L"正在枚举注册表程序..." << std::endl;
    EnumerateRegistryPrograms();

    std::wcout << L"正在枚举UWP应用..." << std::endl;
    EnumerateUWPApps();

    // 去重
    RemoveDuplicates();

    return apps;
  }

private:
  void EnumerateShortcutsInFolder(const std::wstring &folderPath, const std::wstring &source)
  {
    WIN32_FIND_DATA findData;
    std::wstring searchPath = folderPath + L"\\*.lnk";

    HANDLE hFind = FindFirstFile(searchPath.c_str(), &findData);
    if (hFind == INVALID_HANDLE_VALUE)
      return;

    do {
      if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        std::wstring shortcutPath = folderPath + L"\\" + findData.cFileName;
        ProcessShortcut(shortcutPath, source);
      }
    } while (FindNextFile(hFind, &findData));

    FindClose(hFind);
  }

  void EnumerateShortcutsInFolderRecursive(const std::wstring &folderPath, const std::wstring &source)
  {
    // 处理当前文件夹的快捷方式
    EnumerateShortcutsInFolder(folderPath, source);

    // 递归处理子文件夹
    WIN32_FIND_DATA findData;
    std::wstring searchPath = folderPath + L"\\*";

    HANDLE hFind = FindFirstFile(searchPath.c_str(), &findData);
    if (hFind == INVALID_HANDLE_VALUE)
      return;

    do {
      if ((findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(findData.cFileName, L".") != 0
          && wcscmp(findData.cFileName, L"..") != 0) {
        std::wstring subFolderPath = folderPath + L"\\" + findData.cFileName;
        EnumerateShortcutsInFolderRecursive(subFolderPath, source);
      }
    } while (FindNextFile(hFind, &findData));

    FindClose(hFind);
  }

  void ProcessShortcut(const std::wstring &shortcutPath, const std::wstring &source)
  {
    CoInitialize(nullptr);

    IShellLink *psl = nullptr;
    HRESULT hr
      = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLink, (void **)&psl);

    if (SUCCEEDED(hr)) {
      IPersistFile *ppf = nullptr;
      hr                = psl->QueryInterface(IID_IPersistFile, (void **)&ppf);

      if (SUCCEEDED(hr)) {
        hr = ppf->Load(shortcutPath.c_str(), STGM_READ);

        if (SUCCEEDED(hr)) {
          AppInfo app;
          wchar_t targetPath[MAX_PATH];
          wchar_t iconPath[MAX_PATH];
          wchar_t description[MAX_PATH];
          int iconIndex;

          // 获取目标路径
          if (SUCCEEDED(psl->GetPath(targetPath, MAX_PATH, nullptr, SLGP_UNCPRIORITY))) {
            app.executablePath = targetPath;
          }

          // 获取图标路径
          if (SUCCEEDED(psl->GetIconLocation(iconPath, MAX_PATH, &iconIndex))) {
            app.iconPath = iconPath;
            if (iconIndex != 0) {
              app.iconPath += L"," + std::to_wstring(iconIndex);
            }
          }

          // 获取描述
          if (SUCCEEDED(psl->GetDescription(description, MAX_PATH))) {
            app.description = description;
          }

          // 从文件名提取应用名称
          std::wstring fileName = shortcutPath.substr(shortcutPath.find_last_of(L"\\") + 1);
          if (fileName.length() > 4) {
            app.name = fileName.substr(0, fileName.length() - 4); // 移除.lnk扩展名
          }

          app.source = source;

          if (!app.executablePath.empty()) {
            apps.push_back(app);
          }
        }
        ppf->Release();
      }
      psl->Release();
    }

    CoUninitialize();
  }

  void EnumerateRegistryKey(HKEY hKeyRoot, const std::wstring &subKey)
  {
    HKEY hKey;
    if (RegOpenKeyEx(hKeyRoot, subKey.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
      return;
    }

    DWORD index = 0;
    wchar_t subKeyName[256];
    DWORD subKeyNameSize = 256;

    while (RegEnumKeyEx(hKey, index++, subKeyName, &subKeyNameSize, nullptr, nullptr, nullptr, nullptr)
           == ERROR_SUCCESS) {

      ProcessRegistryEntry(hKey, subKeyName);
      subKeyNameSize = 256;
    }

    RegCloseKey(hKey);
  }

  void ProcessRegistryEntry(HKEY hParentKey, const std::wstring &keyName)
  {
    HKEY hKey;
    if (RegOpenKeyEx(hParentKey, keyName.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
      return;
    }

    AppInfo app;
    wchar_t buffer[1024];
    DWORD bufferSize = sizeof(buffer);

    // 获取显示名称
    if (RegQueryValueEx(hKey, L"DisplayName", nullptr, nullptr, (LPBYTE)buffer, &bufferSize) == ERROR_SUCCESS) {
      app.name = buffer;
    }

    // 获取可执行文件路径
    bufferSize = sizeof(buffer);
    if (RegQueryValueEx(hKey, L"DisplayIcon", nullptr, nullptr, (LPBYTE)buffer, &bufferSize) == ERROR_SUCCESS) {
      app.iconPath = buffer;

      // 如果DisplayIcon包含可执行文件路径，提取它
      std::wstring iconStr = buffer;
      size_t commaPos      = iconStr.find_last_of(L',');
      if (commaPos != std::wstring::npos) {
        app.executablePath = iconStr.substr(0, commaPos);
      }
      else {
        app.executablePath = iconStr;
      }
    }

    // 尝试从InstallLocation获取路径
    if (app.executablePath.empty()) {
      bufferSize = sizeof(buffer);
      if (RegQueryValueEx(hKey, L"InstallLocation", nullptr, nullptr, (LPBYTE)buffer, &bufferSize)
          == ERROR_SUCCESS) {
        app.executablePath = buffer;
      }
    }

    app.source = L"Registry";

    if (!app.name.empty() && !app.executablePath.empty()) {
      apps.push_back(app);
    }

    RegCloseKey(hKey);
  }

  void ProcessUWPPackage(const std::wstring &packageFullName)
  {
    // UWP应用处理相对复杂，这里提供基础框架
    AppInfo app;
    app.name        = packageFullName;
    app.source      = L"UWP";
    app.description = L"Universal Windows Platform App";

    // 实际实现中需要使用Windows Runtime API来获取详细信息
    // 这里仅作为示例
    apps.push_back(app);
  }

  void RemoveDuplicates()
  {
    std::map<std::wstring, bool> seen;
    auto it = apps.begin();

    while (it != apps.end()) {
      std::wstring key = it->name + it->executablePath;
      if (seen.find(key) != seen.end()) {
        it = apps.erase(it);
      }
      else {
        seen[key] = true;
        ++it;
      }
    }
  }
};

// 使用示例
int main()
{
  WindowsLauncherEnumerator enumerator;
  const auto &apps = enumerator.GetAllApps();

  std::wcout << L"\n找到 " << apps.size() << L" 个应用程序：\n" << std::endl;

  for (const auto &app : apps) {
    std::wcout << L"应用名称: " << app.name << std::endl;
    std::wcout << L"可执行路径: " << app.executablePath << std::endl;
    std::wcout << L"图标路径: " << app.iconPath << std::endl;
    std::wcout << L"描述: " << app.description << std::endl;
    std::wcout << L"来源: " << app.source << std::endl;
    std::wcout << L"----------------------------------------" << std::endl;
  }

  return 0;
}

// 额外的辅助函数：提取和保存图标
class IconExtractor
{
public:
  static bool ExtractIconToFile(const std::wstring &sourcePath, const std::wstring &outputPath,
    int iconIndex = 0)
  {
    HICON hIcon = ExtractIcon(GetModuleHandle(nullptr), sourcePath.c_str(), iconIndex);
    if (hIcon == nullptr || hIcon == (HICON)1) {
      return false;
    }

    // 将图标保存为文件的代码（需要额外的图像处理库）
    // 这里仅返回是否成功提取图标
    DestroyIcon(hIcon);
    return true;
  }

  static HICON GetIconFromPath(const std::wstring &path, int iconIndex = 0)
  {
    return ExtractIcon(GetModuleHandle(nullptr), path.c_str(), iconIndex);
  }
};