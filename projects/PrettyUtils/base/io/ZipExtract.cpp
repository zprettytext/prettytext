#include "stdafx.h"
#include "ZipExtract.h"

#include "PrettyUtils/base/common/ProcessHelper.h"
#include "PrettyUtils/ui/webview/ZipArchive.h"

#include <zstd.h>

#include <atomic>
#include <cstdio>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace PrettyUtil {
namespace {

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int size = ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
  if (size <= 0) return std::wstring();
  std::wstring wide(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
  return wide;
}

// True when the bytes are a valid UTF-8 sequence (strict: malformed bytes are rejected).
bool IsUtf8(const std::string& bytes) {
  if (bytes.empty()) return true;
  const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                      static_cast<int>(bytes.size()), nullptr, 0);
  return n > 0;
}

// ZIP names without the UTF-8 flag are in the OEM code page (GBK/CP936 on the target locale).
// Convert them to UTF-8 so the rest of the app can treat every ArchiveEntryInfo::name as
// UTF-8. Valid UTF-8 passes through: some writers store UTF-8 without setting the flag.
std::string LegacyNameToUtf8(const std::string& raw) {
  if (IsUtf8(raw)) return raw;

  const int n = ::MultiByteToWideChar(CP_OEMCP, 0, raw.data(),
                                      static_cast<int>(raw.size()), nullptr, 0);
  if (n <= 0) return raw;
  std::wstring wide(static_cast<size_t>(n), L'\0');
  ::MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), n);
  return ZW_W2UTF(wide);
}

// Reverse conversion for unzLocateFile(): the UTF-8 name from the listing back to the OEM
// bytes the archive actually stores. Returns an empty string when conversion fails.
std::string Utf8ToLegacyName(const std::string& utf8) {
  const std::wstring wide = Utf8ToWide(utf8);
  if (wide.empty()) return std::string();

  const int n = ::WideCharToMultiByte(CP_OEMCP, 0, wide.data(),
                                      static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string legacy(static_cast<size_t>(n), '\0');
  ::WideCharToMultiByte(CP_OEMCP, 0, wide.data(), static_cast<int>(wide.size()),
                        legacy.data(), n, nullptr, nullptr);
  return legacy;
}

// Rejects absolute paths, drive letters and ".." components (zip slip).
bool IsSafeEntryName(const std::string& name) {
  if (name.empty()) return false;
  if (name[0] == '/' || name[0] == '\\') return false;
  if (name.size() >= 2 && name[1] == ':') return false;

  std::string normalized = name;
  for (char& c : normalized) {
    if (c == '\\') c = '/';
  }
  size_t start = 0;
  while (start <= normalized.size()) {
    const size_t slash = normalized.find('/', start);
    const std::string part = normalized.substr(
        start, slash == std::string::npos ? std::string::npos : slash - start);
    if (part == "..") return false;
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return true;
}

void SetError(std::string* error, const std::string& message) {
  if (error != nullptr) *error = message;
}

}  // namespace

bool ExtractZipToDirectory(const std::wstring& zip_path, const std::wstring& dest_dir,
                           std::string* error) {
  std::ifstream file(std::filesystem::path(zip_path), std::ios::binary);
  if (!file) {
    SetError(error, "cannot open zip file");
    return false;
  }
  std::vector<char> bytes((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
  file.close();
  if (bytes.empty()) {
    SetError(error, "empty zip file");
    return false;
  }

  std::shared_ptr<StreamReader> stream = StreamReader::CreateForData(bytes.data(), bytes.size());
  if (!stream) {
    SetError(error, "cannot create zip stream");
    return false;
  }

  CZipReader reader;
  if (!reader.Initialize(stream.get())) {
    SetError(error, "invalid zip archive");
    return false;
  }
  if (!reader.MoveToFirstFile()) {
    SetError(error, "zip archive has no entries");
    return false;
  }

  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(dest_dir), ec);

  do {
    std::string name = reader.GetFileName();
    if (0 == (reader.GetNameFlag() & 0x800)) {
      name = LegacyNameToUtf8(name);
    }
    if (name.empty() || name.back() == '/') continue;  // directory entry
    if (!IsSafeEntryName(name)) {
      SetError(error, "unsafe zip entry: " + name);
      return false;
    }

    const INT64 size = reader.GetFileSize();
    if (size < 0) {
      SetError(error, "cannot read entry size: " + name);
      return false;
    }
    if (!reader.OpenFile(std::string())) {
      SetError(error, "cannot open entry: " + name);
      return false;
    }

    std::vector<char> data(static_cast<size_t>(size));
    size_t offset = 0;
    while (offset < data.size()) {
      const int read = reader.ReadFile(data.data() + offset, data.size() - offset);
      if (read <= 0) break;
      offset += static_cast<size_t>(read);
    }
    reader.CloseFile();
    if (offset != data.size()) {
      SetError(error, "truncated entry: " + name);
      return false;
    }

    const std::filesystem::path out_path =
        std::filesystem::path(dest_dir) / Utf8ToWide(name);
    if (!out_path.parent_path().empty()) {
      std::filesystem::create_directories(out_path.parent_path(), ec);
    }
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      SetError(error, "cannot write entry file");
      return false;
    }
    if (!data.empty()) {
      out.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    if (!out) {
      SetError(error, "failed to write entry file");
      return false;
    }
  } while (reader.MoveToNextFile());

  reader.Close();
  return true;
}

namespace {

// StreamReader over a file: listing or extracting an entry must not load the whole archive
// into memory, and the zip reader only needs random reads.
class FileStreamReader : public StreamReader {
public:
  explicit FileStreamReader(const std::wstring& path)
      : file_(std::filesystem::path(path), std::ios::binary) {}

  bool IsOpen() const { return file_.is_open(); }

  size_t Read(void* ptr, size_t size, size_t n) override {
    if (!file_.is_open() || 0 == size || 0 == n) return 0;
    file_.read(static_cast<char*>(ptr), static_cast<std::streamsize>(size * n));
    return static_cast<size_t>(file_.gcount()) / size;
  }

  int Seek(long offset, int whence) override {
    if (!file_.is_open()) return -1;
    std::ios::seekdir dir = std::ios::beg;
    if (SEEK_CUR == whence) dir = std::ios::cur;
    else if (SEEK_END == whence) dir = std::ios::end;
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset), dir);
    return file_.good() ? 0 : -1;
  }

  size_t Tell() override {
    if (!file_.is_open()) return 0;
    const std::streampos pos = file_.tellg();
    return (pos < 0) ? 0 : static_cast<size_t>(pos);
  }

  int Eof() override { return (!file_.is_open() || file_.eof()) ? 1 : 0; }

private:
  std::ifstream file_;
};

// time_t -> FILETIME ticks packed into int64, the unit FileEntry::mtime uses.
int64_t PackFileTime(time_t seconds) {
  if (seconds <= 0) return 0;
  return static_cast<int64_t>((static_cast<unsigned long long>(seconds) + 11644473600ull) *
                              10000000ull);
}

}  // namespace

bool ListZipEntries(const std::wstring& zip_path, std::vector<ArchiveEntryInfo>& out,
                    std::string* error) {
  out.clear();

  FileStreamReader stream(zip_path);
  if (!stream.IsOpen()) {
    SetError(error, "cannot open zip file");
    return false;
  }

  CZipReader reader;
  if (!reader.Initialize(&stream)) {
    SetError(error, "invalid zip archive");
    return false;
  }
  if (!reader.MoveToFirstFile()) {
    reader.Close();   // an archive without entries is not an error
    return true;
  }

  do {
    ArchiveEntryInfo info;
    info.name = reader.GetFileName();
    // Bit 11 of the general purpose flag marks UTF-8 names. Without it the name is in the
    // OEM code page (GBK on the target locale); decode it so callers see UTF-8 everywhere.
    if (0 == (reader.GetNameFlag() & 0x800)) {
      info.name = LegacyNameToUtf8(info.name);
    }
    if (info.name.empty()) continue;
    info.isDir = (info.name.back() == '/' || info.name.back() == '\\');
    const INT64 size = reader.GetFileSize();
    info.size     = (size > 0) ? static_cast<uint64_t>(size) : 0;
    info.modified = PackFileTime(reader.GetFileModifiedTime());
    out.push_back(std::move(info));
  } while (reader.MoveToNextFile());

  reader.Close();
  return true;
}

bool ExtractZipEntry(const std::wstring& zip_path, const std::string& entry,
                     const std::wstring& dest_path, std::string* error) {
  if (entry.empty() || dest_path.empty()) {
    SetError(error, "empty zip entry or destination");
    return false;
  }

  // The archive stores '/'-separated names; callers pass Windows style paths.
  std::string zipName = entry;
  for (char& c : zipName) {
    if (c == '\\') c = '/';
  }

  FileStreamReader stream(zip_path);
  if (!stream.IsOpen()) {
    SetError(error, "cannot open zip file");
    return false;
  }

  CZipReader reader;
  if (!reader.Initialize(&stream)) {
    SetError(error, "invalid zip archive");
    return false;
  }
  // `entry` is UTF-8 because ListZipEntries decodes legacy names. unzLocateFile() needs the
  // bytes stored in the archive, so fall back to the OEM encoding for GBK-named entries.
  bool found = reader.MoveToFile(zipName, false);
  if (!found) {
    std::string legacy = Utf8ToLegacyName(zipName);
    for (char& c : legacy) {
      if (c == '\\') c = '/';
    }
    found = !legacy.empty() && reader.MoveToFile(legacy, false);
  }
  if (!found || !reader.OpenFile(std::string())) {
    reader.Close();
    SetError(error, "cannot read zip entry: " + entry);
    return false;
  }

  std::error_code ec;
  const std::filesystem::path out_path(dest_path);
  if (!out_path.parent_path().empty()) {
    std::filesystem::create_directories(out_path.parent_path(), ec);
  }
  std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
  if (!out) {
    reader.CloseFile();
    reader.Close();
    SetError(error, "cannot create the extracted file");
    return false;
  }

  bool ok = true;
  std::vector<char> chunk(64 * 1024);
  for (;;) {
    const int read = reader.ReadFile(chunk.data(), chunk.size());
    if (read < 0) { ok = false; break; }
    if (0 == read) break;
    out.write(chunk.data(), read);
    if (!out) { ok = false; break; }
  }

  reader.CloseFile();
  reader.Close();
  if (!ok) {
    SetError(error, "failed to extract zip entry: " + entry);
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// 7z.exe backed listing / extraction
// ---------------------------------------------------------------------------
namespace {

std::wstring ApplicationDirectory() {
  wchar_t path[MAX_PATH] = {};
  const DWORD len = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (0 == len || len >= MAX_PATH) return std::wstring();

  std::wstring dir(path, len);
  const size_t slash = dir.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return std::wstring();
  return dir.substr(0, slash + 1);
}

// 7z -slt prints "2024-10-25 11:11:12" in local time.
int64_t SltTimeToFileTime(const char* text) {
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  if (6 != ::sscanf_s(text, "%d-%d-%d %d:%d:%d", &year, &month, &day, &hour, &minute,
                      &second)) {
    return 0;
  }

  SYSTEMTIME local_time{};
  local_time.wYear   = static_cast<WORD>(year);
  local_time.wMonth  = static_cast<WORD>(month);
  local_time.wDay    = static_cast<WORD>(day);
  local_time.wHour   = static_cast<WORD>(hour);
  local_time.wMinute = static_cast<WORD>(minute);
  local_time.wSecond = static_cast<WORD>(second);

  SYSTEMTIME utc_time{};
  FILETIME   file_time{};
  if (!::TzSpecificLocalTimeToSystemTime(nullptr, &local_time, &utc_time)) return 0;
  if (!::SystemTimeToFileTime(&utc_time, &file_time)) return 0;

  ULARGE_INTEGER ticks{};
  ticks.LowPart  = file_time.dwLowDateTime;
  ticks.HighPart = file_time.dwHighDateTime;
  return static_cast<int64_t>(ticks.QuadPart);
}

// First non-empty line of a tool message, for the caller log.
std::string FirstLine(const std::string& text) {
  size_t begin = 0;
  while (begin < text.size() &&
         (text[begin] == ' ' || text[begin] == '\r' || text[begin] == '\n')) {
    ++begin;
  }
  size_t end = text.find_first_of("\r\n", begin);
  if (end == std::string::npos) end = text.size();
  return text.substr(begin, end - begin);
}

// Parses the output of "7z l -slt -ba": one block per entry, started by a "Path = " line.
void ParseSltListing(const std::string& text, const std::wstring& archive_path,
                     std::vector<ArchiveEntryInfo>& out) {
  ArchiveEntryInfo current;
  bool             in_block = false;

  auto flush = [&]() {
    if (!in_block) return;
    in_block = false;
    if (current.name.empty()) return;
    // -ba drops the archive header; skip it anyway if a build prints it.
    if (0 == ::_wcsicmp(Utf8ToWide(current.name).c_str(), archive_path.c_str())) return;
    out.push_back(std::move(current));
    current = ArchiveEntryInfo();
  };

  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t line_end = text.find('\n', pos);
    std::string line = text.substr(
        pos, (line_end == std::string::npos ? text.size() : line_end) - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    pos = (line_end == std::string::npos) ? text.size() + 1 : line_end + 1;

    if (line.empty()) {
      flush();
      continue;
    }

    if (0 == line.rfind("Path = ", 0)) {
      flush();
      in_block     = true;
      current.name = line.substr(7);
      for (char& c : current.name) {
        if (c == '\\') c = '/';
      }
      continue;
    }
    if (!in_block) continue;

    if (0 == line.rfind("Folder = ", 0)) {
      current.isDir = (line.substr(9) == "+");
    } else if (0 == line.rfind("Attributes = ", 0)) {
      // The bundled 7-Zip 19.00 prints no "Folder = +" line: it marks a directory only
      // through the D bit of the Windows attributes. Newer builds print both.
      if (std::string::npos != line.find('D', 13)) current.isDir = true;
    } else if (0 == line.rfind("Size = ", 0)) {
      current.size = ::_strtoui64(line.c_str() + 7, nullptr, 10);
    } else if (0 == line.rfind("Modified = ", 0)) {
      current.modified = SltTimeToFileTime(line.c_str() + 11);
    }
  }
  flush();

  // Keep the trailing slash convention the zip reader uses, so callers have one shape to
  // handle whether the directory came from "Folder = +" or an Attributes D bit.
  for (auto& entry : out) {
    if (entry.isDir && !entry.name.empty() && entry.name.back() != '/') entry.name += '/';
  }
}

// 7z switch for a password: an empty value means "no password", which keeps 7z from asking
// for one on stdin (our pipe never answers).
std::wstring PasswordSwitch(const std::wstring& password) {
  return password.empty() ? std::wstring(L" -p") : (L" -p\"" + password + L"\"");
}

// 7z complains about a missing or wrong password with one of these.
bool MentionsPassword(const std::string& text) {
  if (text.empty()) return false;
  std::string lower = text;
  ::CharLowerBuffA(lower.data(), static_cast<DWORD>(lower.size()));
  return lower.find("wrong password") != std::string::npos ||
         lower.find("enter password") != std::string::npos ||
         lower.find("password is incorrect") != std::string::npos;
}

// Runs 7z.exe with the argument string that follows the tool path and waits for it.
bool RunSevenZip(const std::wstring& args, std::string& out_text, std::string& err_text,
                 std::string* error, bool* need_password, DWORD timeout_ms) {
  const std::wstring tool = SevenZipPath();
  if (tool.empty() || INVALID_FILE_ATTRIBUTES == ::GetFileAttributesW(tool.c_str())) {
    SetError(error, "7z.exe not found next to the application");
    return false;
  }
  if (args.size() > 3500) {   // ProcessHelper copies into a 4096 character buffer
    SetError(error, "archive command line too long");
    return false;
  }

  const std::wstring cmd = L"\"" + tool + L"\" " + args;
  ProcessHelper process;
  process.SetCommand(cmd.c_str());
  const int exit_code =
      process.CreateChildProcessGetStdOutAndStdError(out_text, err_text, timeout_ms);
  if (0 != exit_code) {
    if (need_password) {
      *need_password = MentionsPassword(err_text) || MentionsPassword(out_text);
    }
    SetError(error, err_text.empty() ? std::string("7z failed") : FirstLine(err_text));
    return false;
  }
  return true;
}

bool EndsWithNoCase(const std::wstring& text, const wchar_t* suffix) {
  const size_t len = ::wcslen(suffix);
  if (text.size() < len) return false;
  return 0 == ::_wcsicmp(text.c_str() + (text.size() - len), suffix);
}

// Root of the decompressed-payload cache: %TEMP%\PrettyText\archive-cache\.
std::wstring ArchiveCacheRoot() {
  wchar_t temp[MAX_PATH] = {};
  if (0 == ::GetTempPathW(MAX_PATH, temp)) return std::wstring();

  std::wstring dir = temp;
  if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
  dir += L"PrettyText\\archive-cache\\";
  return dir;
}

// Unique folder per payload, so one that is still in use never blocks the next.
std::wstring NewCacheFolder() {
  static std::atomic<unsigned> counter{ 0 };

  SYSTEMTIME now{};
  ::GetLocalTime(&now);
  wchar_t name[96] = {};
  ::swprintf_s(name, L"%04u%02u%02u-%02u%02u%02u-%u-%u", now.wYear, now.wMonth, now.wDay,
               now.wHour, now.wMinute, now.wSecond, ::GetCurrentThreadId(),
               counter.fetch_add(1));

  return ArchiveCacheRoot() + name;
}

bool IsZstdCompoundArchivePath(const std::wstring& path) {
  return EndsWithNoCase(path, L".tar.zst") || EndsWithNoCase(path, L".tzst");
}

bool IsPlainZstdArchivePath(const std::wstring& path) {
  return EndsWithNoCase(path, L".zst") && !EndsWithNoCase(path, L".tar.zst");
}

// Strips the zstd suffix; a compressed tar keeps a ".tar" name for 7z.exe to list.
std::wstring StripZstdExtension(std::wstring name) {
  if (EndsWithNoCase(name, L".tar.zst")) {
    name.resize(name.size() - 4);
  } else if (EndsWithNoCase(name, L".tzst")) {
    name.resize(name.size() - 5);
    name += L".tar";
  } else if (EndsWithNoCase(name, L".zst")) {
    name.resize(name.size() - 4);
  }
  return name;
}

// Entry name of a single-file .zst archive: the archive leaf without ".zst".
std::wstring ZstdEntryName(const std::wstring& archive_path) {
  const std::wstring leaf = std::filesystem::path(archive_path).filename().wstring();
  std::wstring name = StripZstdExtension(leaf);
  return name.empty() ? std::wstring(L"payload") : name;
}

// Frame content size when the zstd frame records it; 0 when the stream omits it.
bool ReadZstdContentSize(const std::wstring& archive_path, uint64_t& out_size,
                         std::string* error) {
  out_size = 0;
  std::ifstream in(std::filesystem::path(archive_path), std::ios::binary);
  if (!in) {
    SetError(error, "cannot open zstd file");
    return false;
  }
  char header[64] = {};
  in.read(header, sizeof(header));
  const size_t read = static_cast<size_t>(in.gcount());
  if (0 == read) {
    SetError(error, "empty zstd file");
    return false;
  }
  const unsigned long long size = ZSTD_getFrameContentSize(header, read);
  if (ZSTD_CONTENTSIZE_ERROR == size) {
    SetError(error, "invalid zstd archive");
    return false;
  }
  if (ZSTD_CONTENTSIZE_UNKNOWN != size) {
    out_size = static_cast<uint64_t>(size);
  }
  return true;
}

bool DecompressZstdFile(const std::wstring& archive_path, const std::wstring& out_path,
                        std::string* error) {
  std::ifstream in(std::filesystem::path(archive_path), std::ios::binary);
  if (!in) {
    SetError(error, "cannot open zstd file");
    return false;
  }
  std::ofstream out(std::filesystem::path(out_path), std::ios::binary | std::ios::trunc);
  if (!out) {
    SetError(error, "cannot create the extracted file");
    return false;
  }

  ZSTD_DStream* stream = ZSTD_createDStream();
  if (nullptr == stream) {
    SetError(error, "cannot create zstd stream");
    return false;
  }
  if (ZSTD_isError(ZSTD_initDStream(stream))) {
    ZSTD_freeDStream(stream);
    SetError(error, "cannot initialize zstd stream");
    return false;
  }

  std::vector<char> in_buf(ZSTD_DStreamInSize());
  std::vector<char> out_buf(ZSTD_DStreamOutSize());
  bool   ok            = true;
  bool   saw_input     = false;
  size_t last_ret      = 0;
  for (;;) {
    in.read(in_buf.data(), static_cast<std::streamsize>(in_buf.size()));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;

    ZSTD_inBuffer input{ in_buf.data(), static_cast<size_t>(got), 0 };
    while (input.pos < input.size) {
      ZSTD_outBuffer output{ out_buf.data(), out_buf.size(), 0 };
      const size_t ret = ZSTD_decompressStream(stream, &output, &input);
      if (ZSTD_isError(ret)) {
        SetError(error, std::string("zstd decompress failed: ") + ZSTD_getErrorName(ret));
        ok = false;
        break;
      }
      saw_input = true;
      last_ret  = ret;
      if (output.pos > 0) {
        out.write(out_buf.data(), static_cast<std::streamsize>(output.pos));
        if (!out) {
          SetError(error, "failed to write the extracted file");
          ok = false;
          break;
        }
      }
      if (0 == ret) {
        // A new frame may follow; restart the streaming decoder for it.
        if (ZSTD_isError(ZSTD_initDStream(stream))) {
          SetError(error, "cannot reset zstd stream");
          ok = false;
          break;
        }
      }
    }
    if (!ok) break;
  }
  ZSTD_freeDStream(stream);

  out.close();
  if (!ok) {
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(out_path), ec);
    return false;
  }
  if (!saw_input || 0 != last_ret) {
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(out_path), ec);
    SetError(error, "truncated zstd archive");
    return false;
  }
  if (!out) {
    SetError(error, "failed to write the extracted file");
    return false;
  }
  return true;
}

bool ListPlainZstdEntries(const std::wstring& archive_path,
                          std::vector<ArchiveEntryInfo>& out, std::string* error) {
  out.clear();
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!::GetFileAttributesExW(archive_path.c_str(), GetFileExInfoStandard, &info)) {
    SetError(error, "cannot read zstd archive attributes");
    return false;
  }
  uint64_t size = 0;
  if (!ReadZstdContentSize(archive_path, size, error)) return false;

  ArchiveEntryInfo entry;
  entry.name     = ZW_W2UTF(ZstdEntryName(archive_path));
  entry.size     = size;
  entry.modified = (static_cast<int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) |
                   info.ftLastWriteTime.dwLowDateTime;
  out.push_back(std::move(entry));
  return true;
}

bool ExtractPlainZstdEntry(const std::wstring& archive_path, const std::string& entry,
                           const std::wstring& dest_dir, std::wstring& out_path,
                           std::string* error) {
  out_path.clear();
  const std::string expected = ZW_W2UTF(ZstdEntryName(archive_path));
  if (entry != expected) {
    SetError(error, "zstd archive has only one entry: " + expected);
    return false;
  }

  std::error_code ec;
  const std::filesystem::path dest_dir_path(dest_dir);
  std::filesystem::create_directories(dest_dir_path, ec);
  const std::filesystem::path dest_path =
      dest_dir_path / Utf8ToWide(entry);
  if (!DecompressZstdFile(archive_path, dest_path.wstring(), error)) return false;
  out_path = dest_path.wstring();
  return true;
}

// Decompressed payloads, one per compound archive, keyed by the archive identity so a changed
// archive is expanded again.
struct InnerArchiveCache {
  std::mutex mutex;
  struct Item {
    std::wstring archive;   // lower-cased source path
    uint64_t     size = 0;
    int64_t      modified = 0;
    std::wstring payload;   // decompressed .tar
  };
  std::vector<Item> items;  // oldest first
};

InnerArchiveCache& InnerCache() {
  static InnerArchiveCache cache;
  return cache;
}

}  // namespace

bool HasArchiveExtension(const std::wstring& path) {
  static const wchar_t* const kExtensions[] = {
      L".zip", L".7z", L".rar", L".tar",
      // Compound containers: the outer compression wraps a tar (see IsCompoundArchivePath).
      L".tar.gz", L".tgz", L".tar.bz2", L".tbz2", L".tar.xz", L".txz",
      L".tar.zst", L".tzst",
      // Single-file zstd compression.
      L".zst",
  };
  for (const wchar_t* ext : kExtensions) {
    if (EndsWithNoCase(path, ext)) return true;
  }
  return false;
}

bool IsCompoundArchivePath(const std::wstring& path) {
  static const wchar_t* const kCompound[] = {
      L".tar.gz", L".tgz", L".tar.bz2", L".tbz2", L".tar.xz", L".txz",
      L".tar.zst", L".tzst",
  };
  for (const wchar_t* ext : kCompound) {
    if (EndsWithNoCase(path, ext)) return true;
  }
  return false;
}

std::wstring SevenZipPath() {
  const std::wstring dir = ApplicationDirectory();
  return dir.empty() ? std::wstring() : dir + L"7z.exe";
}

bool ResolveArchiveSource(const std::wstring& archive_path, std::wstring& out_source,
                          std::string* error, const std::wstring& password,
                          bool* need_password) {
  if (need_password) *need_password = false;
  out_source.clear();
  if (archive_path.empty()) {
    SetError(error, "empty archive path");
    return false;
  }
  if (!IsCompoundArchivePath(archive_path)) {
    out_source = archive_path;
    return true;
  }

  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!::GetFileAttributesExW(archive_path.c_str(), GetFileExInfoStandard, &info)) {
    SetError(error, "cannot read archive attributes");
    return false;
  }
  const uint64_t size =
      (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
  const int64_t modified =
      (static_cast<int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) |
      info.ftLastWriteTime.dwLowDateTime;

  std::wstring key = archive_path;
  ::CharLowerBuffW(key.data(), (DWORD)key.size());

  InnerArchiveCache& cache = InnerCache();
  {
    std::lock_guard<std::mutex> lock(cache.mutex);
    for (auto& item : cache.items) {
      if (item.archive == key && item.size == size && item.modified == modified &&
          INVALID_FILE_ATTRIBUTES != ::GetFileAttributesW(item.payload.c_str())) {
        out_source = item.payload;
        return true;
      }
    }
  }

  // Decompress the payload (zstd in-process, other compound formats through 7z.exe).
  const std::wstring dir = NewCacheFolder();
  if (dir.empty()) {
    SetError(error, "no temp folder for the archive payload");
    return false;
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::wstring payload_dir = dir + L"\\";
  std::wstring payload;
  if (IsZstdCompoundArchivePath(archive_path)) {
    std::wstring payload_name = StripZstdExtension(
        std::filesystem::path(archive_path).filename().wstring());
    if (payload_name.empty()) payload_name = L"payload.tar";
    payload = payload_dir + payload_name;
    if (!DecompressZstdFile(archive_path, payload, error)) {
      std::filesystem::remove_all(dir, ec);
      return false;
    }
  } else {
    std::string out_text;
    std::string err_text;
    const std::wstring args =
        L"e -y -sccUTF-8" + PasswordSwitch(password) + L" -o\"" + dir + L"\" -- \"" +
        archive_path + L"\"";
    if (!RunSevenZip(args, out_text, err_text, error, need_password, 300 * 1000)) {
      std::filesystem::remove_all(dir, ec);
      return false;
    }

    // The payload is the only file 7z produced.
    WIN32_FIND_DATAW found{};
    HANDLE handle = ::FindFirstFileW((payload_dir + L"*").c_str(), &found);
    if (INVALID_HANDLE_VALUE != handle) {
      do {
        if (0 != (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        payload = payload_dir + found.cFileName;
        break;
      } while (::FindNextFileW(handle, &found));
      ::FindClose(handle);
    }
  }
  if (payload.empty()) {
    std::filesystem::remove_all(dir, ec);
    SetError(error, "the compressed archive holds no payload");
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(cache.mutex);
    // Drop the payload of a previous version of this archive, then the oldest ones.
    for (auto it = cache.items.begin(); it != cache.items.end();) {
      if (it->archive == key) {
        std::filesystem::remove_all(std::filesystem::path(it->payload).parent_path(), ec);
        it = cache.items.erase(it);
      } else {
        ++it;
      }
    }
    cache.items.push_back(InnerArchiveCache::Item{ key, size, modified, payload });
    while (cache.items.size() > 4) {
      std::filesystem::remove_all(std::filesystem::path(cache.items.front().payload).parent_path(),
                                  ec);
      cache.items.erase(cache.items.begin());
    }
  }

  out_source = payload;
  return true;
}

bool ListArchiveEntries(const std::wstring& archive_path, std::vector<ArchiveEntryInfo>& out,
                        std::string* error, const std::wstring& password,
                        bool* need_password) {
  out.clear();
  if (need_password) *need_password = false;

  if (IsPlainZstdArchivePath(archive_path)) {
    return ListPlainZstdEntries(archive_path, out, error);
  }

  // A ".tar.gz" family archive lists through the tar it wraps.
  std::wstring source;
  if (!ResolveArchiveSource(archive_path, source, error, password, need_password)) return false;

  // -slt: one key per line, -ba: no banner/header, -sccUTF-8: UTF-8 names.
  const std::wstring args =
      L"l -slt -ba -sccUTF-8" + PasswordSwitch(password) + L" -- \"" + source + L"\"";

  std::string out_text;
  std::string err_text;
  if (!RunSevenZip(args, out_text, err_text, error, need_password, 60 * 1000)) return false;

  ParseSltListing(out_text, source, out);
  return true;
}

bool ExtractArchiveEntry(const std::wstring& archive_path, const std::string& entry,
                         const std::wstring& dest_dir, std::wstring& out_path,
                         std::string* error, const std::wstring& password,
                         bool* need_password) {
  out_path.clear();
  if (need_password) *need_password = false;
  if (archive_path.empty() || entry.empty() || dest_dir.empty()) {
    SetError(error, "empty archive, entry or destination");
    return false;
  }

  const std::wstring entry_wide = Utf8ToWide(entry);
  if (entry_wide.empty()) {
    SetError(error, "invalid entry name");
    return false;
  }

  if (IsPlainZstdArchivePath(archive_path)) {
    return ExtractPlainZstdEntry(archive_path, entry, dest_dir, out_path, error);
  }

  // A ".tar.gz" family archive extracts from the tar it wraps.
  std::wstring source;
  if (!ResolveArchiveSource(archive_path, source, error, password, need_password)) return false;

  // "e" extracts flat, so the copy keeps the entry leaf name (same shape as the zip path).
  const std::wstring args = L"e -y -sccUTF-8" + PasswordSwitch(password) + L" -o\"" + dest_dir +
                            L"\" -- \"" + source + L"\" \"" + entry_wide + L"\"";

  std::string out_text;
  std::string err_text;
  if (!RunSevenZip(args, out_text, err_text, error, need_password, 120 * 1000)) return false;

  const size_t slash = entry.find_last_of("/\\");
  const std::string leaf = (slash == std::string::npos) ? entry : entry.substr(slash + 1);

  std::wstring path = dest_dir;
  if (!path.empty() && path.back() != L'\\') path += L'\\';
  path += Utf8ToWide(leaf);

  if (INVALID_FILE_ATTRIBUTES == ::GetFileAttributesW(path.c_str())) {
    SetError(error, "7z did not produce " + leaf);
    return false;
  }

  out_path = path;
  return true;
}

bool ExtractArchiveFolder(const std::wstring& archive_path, const std::string& entry,
                          const std::wstring& dest_dir, std::wstring& out_folder,
                          std::string* error, const std::wstring& password,
                          bool* need_password) {
  out_folder.clear();
  if (need_password) *need_password = false;
  if (archive_path.empty() || entry.empty() || dest_dir.empty()) {
    SetError(error, "empty archive, folder or destination");
    return false;
  }
  if (IsPlainZstdArchivePath(archive_path)) {
    SetError(error, "zstd archive has no folders");
    return false;
  }

  std::wstring relative = Utf8ToWide(entry);
  while (!relative.empty() && (relative.back() == L'/' || relative.back() == L'\\')) {
    relative.pop_back();
  }
  for (wchar_t& c : relative) {
    if (c == L'/') c = L'\\';
  }
  if (relative.empty()) {
    SetError(error, "invalid folder name");
    return false;
  }

  std::wstring folder = dest_dir;
  if (folder.back() != L'\\') folder += L'\\';
  folder += relative;
  std::error_code ec;
  // Created up front: an empty folder still has to be draggable, and 7z extracts nothing
  // for it ("Files: 0").
  std::filesystem::create_directories(folder, ec);

  // A ".tar.gz" family archive extracts from the tar it wraps.
  std::wstring source;
  if (!ResolveArchiveSource(archive_path, source, error, password, need_password)) return false;

  // "x" keeps the archive paths under dest_dir, the mask limits it to this subtree. The
  // extracted files therefore land next to the folder created above instead of replacing
  // it, which a flat "e" would do.
  const std::wstring args = L"x -y -sccUTF-8" + PasswordSwitch(password) + L" -o\"" +
                            dest_dir + L"\" -- \"" + source + L"\" \"" + relative + L"\\*\"";
  std::string out_text;
  std::string err_text;
  if (!RunSevenZip(args, out_text, err_text, error, need_password, 300 * 1000)) return false;

  out_folder = folder;
  return true;
}

}  // namespace PrettyUtil
