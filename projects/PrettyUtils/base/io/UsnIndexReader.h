#pragma once
// Read-only queries over the USN index generations maintained by prettytext_srv.
// The files (<db dir>\prettytext_srv.<serial>.db) are mapped read-only with the
// same pti::mmf::Store the service writes, so queries never walk the disk.

#include <cstdint>
#include <string>
#include <vector>

namespace usn_index {

struct LargeFile {
  std::string path;
  uint64_t    size    = 0;
  uint64_t    mtimeMs = 0;
  // Reason code when Windows owns the file and it should not be deleted
  // directly (empty = ordinary file). The page maps it to a label.
  std::string protection;
};

struct LargeFilesResult {
  bool                  ok = false;
  std::string           error;
  uint64_t              matchedFiles = 0;
  uint64_t              matchedBytes = 0;
  bool                  truncated    = false;
  std::vector<LargeFile> files;
};

struct DirSize {
  std::string name;   // relative path under the volume root, e.g. "Windows\System32"
  uint64_t    bytes = 0;
  uint64_t    files = 0;
};

struct DirSizesResult {
  bool                ok = false;
  std::string         error;
  uint64_t            totalBytes = 0;
  uint64_t            totalFiles = 0;
  std::vector<DirSize> dirs;
};

// Files under `root` (any directory on an indexed NTFS volume) with size at
// least `minSize`, ordered by size descending, at most `limit` entries.
// `exts` are lowercase extensions with a leading dot (empty = all files).
LargeFilesResult FindLargeFiles(const std::wstring& root, uint64_t minSize,
                                const std::vector<std::wstring>& exts, size_t limit);

// Aggregates file sizes by directory for the volume root (`X:\`), keeping the
// first `depth` path components under that root.
DirSizesResult DirectorySizes(const std::wstring& root, int depth);

}  // namespace usn_index
