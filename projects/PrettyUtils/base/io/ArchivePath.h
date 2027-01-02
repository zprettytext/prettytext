#pragma once
// ---------------------------------------------------------------------------
// ArchivePath.h - archive entries addressed as paths.
//
//   C:\work\pkg.7z                  the archive itself (a real file on disk)
//   C:\work\pkg.7z\src              a folder inside it
//   C:\work\pkg.7z\src\main.cpp     a file inside it
//
// Only the part before the archive is a real path, which is why every check here resolves
// the archive on disk first: a folder that merely ends in ".zip" stays a folder.
//
// Supported containers: zip (read in-process, see PrettyUtil::ListZipEntries), 7z / rar / tar,
// the ".tar.gz" family (through the bundled 7z.exe) and zstd (in-process: single-file ".zst"
// and the ".tar.zst" / ".tzst" compound forms; a compressed tar is expanded into the payload
// cache once). The scheme keeps the existing folder logic working unchanged -
// parent folders, the ".." row, the address bar and the selection all operate on the string.
// ---------------------------------------------------------------------------
#include <string>
#include <windows.h>

#include "PrettyUtils/base/io/ZipExtract.h"

struct ArchivePath {
    std::wstring archive;   // real file, e.g. C:\work\pkg.7z
    std::wstring entry;     // backslash separated, empty for the archive root
};

inline bool EndsWithNoCase(const std::wstring& text, const wchar_t* suffix) {
    const size_t len = ::wcslen(suffix);
    if (text.size() < len) return false;
    return 0 == ::_wcsicmp(text.c_str() + (text.size() - len), suffix);
}

// True when `path` is an existing archive file on disk. The extension table (zip, 7z, rar,
// tar and the ".tar.gz" family) lives in PrettyUtils so the listing code shares it.
inline bool IsArchivePath(const std::wstring& path) {
    if (path.empty() || !PrettyUtil::HasArchiveExtension(path)) return false;
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && 0 == (attr & FILE_ATTRIBUTE_DIRECTORY);
}

// An existing zip file: the in-process reader lists it without starting 7z.exe.
inline bool IsZipArchivePath(const std::wstring& path) {
    return EndsWithNoCase(path, L".zip") && IsArchivePath(path);
}

// Splits a path that points inside an archive. False when no prefix of `path` is an archive
// file on disk (a normal file, a folder, a path inside a folder named "*.zip", ...).
inline bool ParseArchivePath(const std::wstring& path, ArchivePath& out) {
    out.archive.clear();
    out.entry.clear();

    size_t slash = path.find(L'\\');
    while (slash != std::wstring::npos) {
        const std::wstring head = path.substr(0, slash);
        if (IsArchivePath(head)) {
            std::wstring rest = path.substr(slash + 1);
            for (wchar_t& c : rest) {
                if (c == L'/') c = L'\\';
            }
            while (!rest.empty() && rest.front() == L'\\') rest.erase(0, 1);
            while (!rest.empty() && rest.back() == L'\\') rest.pop_back();
            out.archive = head;
            out.entry   = rest;
            return true;
        }
        slash = path.find(L'\\', slash + 1);
    }
    return false;
}

// A folder the list can browse: a folder inside an archive, or the archive root.
inline bool IsArchiveFolderPath(const std::wstring& path) {
    ArchivePath ap;
    return ParseArchivePath(path, ap) || IsArchivePath(path);
}

// A file inside an archive (not the archive itself, not a folder in it).
inline bool IsArchiveEntryPath(const std::wstring& path) {
    ArchivePath ap;
    return ParseArchivePath(path, ap) && !ap.entry.empty();
}
