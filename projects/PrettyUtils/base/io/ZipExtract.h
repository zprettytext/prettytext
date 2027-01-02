#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "PrettyUtils/PrettyUtilsDefine.h"

namespace PrettyUtil {

// One entry of an archive.
struct ArchiveEntryInfo {
  std::string name;         // UTF-8, '/' separated; a directory may keep its trailing '/'
  bool        isDir = false;
  uint64_t    size = 0;     // uncompressed size
  int64_t     modified = 0; // FILETIME packed into int64 (the unit FileEntry::mtime uses)
};

// Lists the entries of `zip_path` without extracting anything: the archive is read through a
// file stream, so a large archive only costs its central directory.
PRETTYTEXT_CLASS bool ListZipEntries(const std::wstring& zip_path,
                                     std::vector<ArchiveEntryInfo>& out,
                                     std::string* error = nullptr);

// Extracts one entry (the UTF-8 name as listed by ListZipEntries) to `dest_path`, creating
// the parent directories and overwriting an existing file. Read-only for the archive.
PRETTYTEXT_CLASS bool ExtractZipEntry(const std::wstring& zip_path,
                                      const std::string& entry,
                                      const std::wstring& dest_path,
                                      std::string* error = nullptr);

// ---------------------------------------------------------------------------
// Everything else the bundled 7z.exe handles (7z, rar, tar, and zip as well).
//
// The tool is started as a child process: no shell is involved, and starting it costs a few
// tens of milliseconds, so a caller that lists often should cache the result keyed by the
// archive's path, size and timestamp.
// ---------------------------------------------------------------------------

// Path of 7z.exe next to the application. Empty when it is not where we expect it.
PRETTYTEXT_CLASS std::wstring SevenZipPath();

// True when the name ends in a container the list can open: ".zip", ".7z", ".rar", ".tar",
// the ".tar.gz" family, ".tar.zst" / ".tzst", and single-file ".zst". Only the name is
// checked, not the file system.
PRETTYTEXT_CLASS bool HasArchiveExtension(const std::wstring& path);

// True for ".tar.gz", ".tgz", ".tar.bz2", ".tbz2", ".tar.xz", ".txz", ".tar.zst" and
// ".tzst": the outer compression wraps a tar, so the payload has to be decompressed before
// its entries can be listed.
PRETTYTEXT_CLASS bool IsCompoundArchivePath(const std::wstring& path);

// The file the entries of `archive_path` actually live in: the archive itself, or - for a
// compound container - the inner tar decompressed into the cache. Listing and extraction go
// through this, so callers never have to know which kind they have.
PRETTYTEXT_CLASS bool ResolveArchiveSource(const std::wstring& archive_path,
                                           std::wstring& out_source,
                                           std::string* error = nullptr,
                                           const std::wstring& password = std::wstring(),
                                           bool* need_password = nullptr);

// Lists the entries of `archive_path` through 7z.exe. Names come back '/'-separated UTF-8,
// directories with a trailing '/', exactly like ListZipEntries.
// `password` is tried as-is (empty means "no password", which makes 7z fail instead of
// prompting). When the archive is encrypted and the password was missing or wrong, the call
// fails and `need_password` is set so the caller can ask the user and retry.
PRETTYTEXT_CLASS bool ListArchiveEntries(const std::wstring& archive_path,
                                         std::vector<ArchiveEntryInfo>& out,
                                         std::string* error = nullptr,
                                         const std::wstring& password = std::wstring(),
                                         bool* need_password = nullptr);

// Extracts one entry into `dest_dir` (flat: the file keeps its leaf name) and returns its
// path. Read-only for the archive. A missing or wrong password for an encrypted entry fails
// with `need_password` set, like ListArchiveEntries.
PRETTYTEXT_CLASS bool ExtractArchiveEntry(const std::wstring& archive_path,
                                          const std::string& entry,
                                          const std::wstring& dest_dir,
                                          std::wstring& out_path,
                                          std::string* error = nullptr,
                                          const std::wstring& password = std::wstring(),
                                          bool* need_password = nullptr);

// Extracts the folder `entry` inside the archive, with everything below it, into
// `dest_dir` keeping the archive's relative paths, and returns the extracted top folder
// (`<dest_dir>\<entry>`) in `out_folder`. That folder is created even when the archive
// folder is empty, so the caller can drag it as a whole. Read-only for the archive.
PRETTYTEXT_CLASS bool ExtractArchiveFolder(const std::wstring& archive_path,
                                           const std::string& entry,
                                           const std::wstring& dest_dir,
                                           std::wstring& out_folder,
                                           std::string* error = nullptr,
                                           const std::wstring& password = std::wstring(),
                                           bool* need_password = nullptr);

// Extracts every regular file from `zip_path` into `dest_dir` (created when it
// does not exist yet), preserving the entry's relative directory structure.
// Directory entries are skipped and entry names that would escape `dest_dir`
// (absolute paths, drive letters, "..") are rejected.
//
// Returns false and fills `error` (UTF-8) on the first failure. Existing files
// are overwritten.
PRETTYTEXT_CLASS bool ExtractZipToDirectory(const std::wstring& zip_path,
                                            const std::wstring& dest_dir,
                                            std::string* error = nullptr);

}  // namespace PrettyUtil
