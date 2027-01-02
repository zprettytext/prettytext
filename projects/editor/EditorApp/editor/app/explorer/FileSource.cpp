// ---------------------------------------------------------------------------
// FileSource.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "FileSource.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>

namespace editor_app {

namespace {

// Hidden/system entries are hidden by default, like the Explorer default view.
bool IsHiddenOrSystem(uint32_t attrs) {
    return (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
}

} // namespace


// ---------------------------------------------------------------------------
// LocalProvider
// ---------------------------------------------------------------------------
bool LocalProvider::ListDir(const std::wstring& folder, std::vector<FileEntry>& out) {
    out.clear();
    std::wstring pattern = folder;
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        setError("FindFirstFile failed (" + std::to_string(::GetLastError()) + ")");
        return false;
    }
    do {
        if (::wcscmp(fd.cFileName, L".") == 0 || ::wcscmp(fd.cFileName, L"..") == 0) continue;
        if (IsHiddenOrSystem(fd.dwFileAttributes)) continue;
        FileEntry e;
        e.path = folder;
        if (!e.path.empty() && e.path.back() != L'\\') e.path += L'\\';
        e.path += fd.cFileName;
        e.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        e.mtime = ((int64_t)fd.ftLastWriteTime.dwHighDateTime << 32) |
                  fd.ftLastWriteTime.dwLowDateTime;
        e.attrs = fd.dwFileAttributes;
        out.push_back(std::move(e));
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return true;
}

} // namespace editor_app
