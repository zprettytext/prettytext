#include "settings.h"

#include <windows.h>

#include <string>

// Portable mode: a `settings.ini` beside the executable makes that folder the
// configuration home (settings, themes.ini, languages.ini, drafts), so the whole
// setup travels with the exe. Without it everything stays in
// %APPDATA%\Tinta. Store installs land in %APPDATA% automatically because their
// install folder is read-only (no exe-adjacent settings.ini can exist).
// Resolved once per run.
std::wstring tintaConfigDir() {
    static std::wstring cached;
    static bool resolved = false;
    if (resolved) return cached;
    resolved = true;

    wchar_t exePath[MAX_PATH];
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        std::wstring dir = exePath;
        size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            dir = dir.substr(0, slash);
            DWORD attrs = GetFileAttributesW((dir + L"\\settings.ini").c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                cached = dir;
                return cached;
            }
        }
    }

    wchar_t appData[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring path = appData;
        path += L"\\Tinta";
        CreateDirectoryW(path.c_str(), nullptr);
        cached = path;
    }
    return cached;
}
