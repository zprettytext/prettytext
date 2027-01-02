#include "stdafx.h"
#include "EditorFile.h"
#include "thirdparty/compact_enc.h"
#include <climits>

#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace editor_model
{
EditorFile::EditorFile() {}

bool EditorFile::BackupFile(const std::wstring &originalPath)
{
  std::wstring backupPath = originalPath + L".bak";

  DeleteFileW(backupPath.c_str());

  if (!MoveFileW(originalPath.c_str(), backupPath.c_str())) {
    std::wcerr << L"MoveFile failed. Error: " << GetLastError() << std::endl;
    return false;
  }

  DWORD attrs = GetFileAttributesW(backupPath.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    std::wcerr << L"GetFileAttributes failed. Error: " << GetLastError() << std::endl;
    return false;
  }

  attrs |= FILE_ATTRIBUTE_HIDDEN;

  if (!SetFileAttributesW(backupPath.c_str(), attrs)) {
    std::wcerr << L"SetFileAttributes failed. Error: " << GetLastError() << std::endl;
    return false;
  }

  return true;
}

BOOL EditorFile::SaveFile(const TCHAR *lpszPath,TextModel *textTree)
{
    DEBUG_OUTPUT_POS;
    char newEnterModeText[16] = {0};
    int newEnterModeTextLen   = 0;

    if (!lpszPath) {
        if (!CheckSave())
            return FALSE;
        lpszPath = GetFilePath().c_str();
    }

    if (!lpszPath || wcslen(lpszPath) == 0)
        return FALSE;

    EnterMode *saveEnterMode = _fileInfo.enterMode;
    if (!saveEnterMode) {
        saveEnterMode = GetNewLineModeByType(EnterMode_Unix);
    }

    ZwEncoder encoder;
    switch (_fileInfo.codePage) {
    case FILE_ENCODE_UTF16LE:
        encoder.Utf8ToUnicode((char *)saveEnterMode->pText, saveEnterMode->len);
        newEnterModeTextLen = encoder.GetEncoderDataLength() * 2;
        memcpy(newEnterModeText, encoder.GetData(), newEnterModeTextLen);
        break;

    default:
        newEnterModeTextLen = saveEnterMode->len;
        memcpy(newEnterModeText, saveEnterMode->pText, saveEnterMode->len);
        break;
    }

    //BackupFile(lpszPath);
    BOOL  bRet      = FALSE;
    HANDLE hFile    = INVALID_HANDLE_VALUE;
    DWORD openError = ERROR_SUCCESS;

    // A file that was just written is briefly opened for reading by antivirus,
    // the search indexer and cloud-sync clients. Share read/delete so those
    // readers do not block the write, and retry a transient sharing violation.
    constexpr DWORD kOpenShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    for (int attempt = 0; attempt < 5; ++attempt) {
        hFile = CreateFile(lpszPath, // szPath,
            GENERIC_WRITE, kOpenShare, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (INVALID_HANDLE_VALUE != hFile) {
            break;
        }
        openError = GetLastError();
        if (openError != ERROR_SHARING_VIOLATION && openError != ERROR_ACCESS_DENIED) {
            break;
        }
        ::Sleep(30);
    }

    DWORD dwSize = 0;
    if (INVALID_HANDLE_VALUE != hFile) {
        // UTF-16LE never goes out without a BOM, other editors would not recognize
        // it; UTF-8 and the ANSI code pages follow what the file / the save dialog
        // asked for. UTF-16BE and UTF-32 have no encoder on this path, so they get
        // no mark: it would advertise bytes that were never produced.
        const bool bomCapable = FILE_ENCODE_UTF16BE != _fileInfo.codePage
            && FILE_ENCODE_UTF32LE != _fileInfo.codePage
            && FILE_ENCODE_UTF32BE != _fileInfo.codePage;
        const bool writeBom = bomCapable
            && (_fileInfo.bHasBom || FILE_ENCODE_UTF16LE == _fileInfo.codePage);
        if (writeBom) {
            WriteFileBom(hFile, _fileInfo.codePage);
        }

        TextLine text_line(textTree, 0, false);
        while (text_line.IsValid()) {
            bool endsWithEnter = text_line.IsEndWithEnter();
            int lineLen        = text_line.GetLength();
            if (endsWithEnter) {
                lineLen -= text_line.EnterLen();
            }

            unsigned char *pWriteLine = text_line.Buffer();
            switch (_fileInfo.codePage) {
            case FILE_ENCODE_UTF16LE:
                encoder.Utf8ToUnicode((char *)pWriteLine, lineLen);
                lineLen = encoder.GetEncoderDataLength() * 2;
                break;

            case FILE_ENCODE_UTF8: break;

            default:
                encoder.Utf8ToAnsi((char *)pWriteLine, lineLen, _fileInfo.codePage);
                lineLen = encoder.GetEncoderDataLength();
                break;
            }

            if (encoder.GetEncoderDataLength() > 0)
                pWriteLine = encoder.GetData();

            if (lineLen > 0) {
                ::WriteFile(hFile, pWriteLine, lineLen, &dwSize, nullptr);
                ZWASSERT(lineLen == dwSize);
            }
            if (endsWithEnter) {
                ::WriteFile(hFile, newEnterModeText, newEnterModeTextLen, &dwSize, nullptr);
                ZWASSERT(newEnterModeTextLen == dwSize);
            }

            if (!text_line.NextLine()) {
                break;
            }
        }
        FlushFileBuffers(hFile);
        GetFileTime(hFile, nullptr, nullptr, &_fileInfo.lastWriteTime);
        CloseHandle(hFile);

        WIN32_FILE_ATTRIBUTE_DATA lpinf;
        GetFileAttributesEx(lpszPath, GetFileExInfoStandard, &lpinf);
        _fileInfo.fileSize      = lpinf.nFileSizeLow;
        _fileInfo.filePath      = lpszPath;
        // Remember the BOM that was written, so the next Ctrl+S keeps it.
        _fileInfo.bHasBom       = writeBom;
        //_fileInfo.lastWriteTime = lpinf.ftLastWriteTime;
        _isModifyExternal       = false;
        bRet                    = TRUE;
    } else {
        LOG(ERROR) << "CreateFile for write failed. Error: " << openError;
    }
    return bRet;
}

namespace
{
// A writer that just truncated or recreated the file holds it exclusively for a
// moment, so waiting is better than failing the whole load. Keep the total wait
// short: this can run on the UI thread.
HANDLE OpenForRead(const std::wstring &path, DWORD &openError)
{
    constexpr int   kRetryCount   = 3;
    constexpr DWORD kRetryDelayMs = 20;

    openError = ERROR_SUCCESS;
    for (int attempt = 0; attempt < kRetryCount; ++attempt) {
        // Share delete as well: a program that replaces the file through a rename
        // keeps it open with delete sharing and the open would fail otherwise.
        HANDLE handle = CreateFile(path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (INVALID_HANDLE_VALUE != handle) {
            return handle;
        }
        openError = GetLastError();
        if (openError != ERROR_SHARING_VIOLATION && openError != ERROR_LOCK_VIOLATION
            && openError != ERROR_ACCESS_DENIED) {
            break;
        }
        ::Sleep(kRetryDelayMs);
    }
    return INVALID_HANDLE_VALUE;
}

// ConvertToUtf8() covers UTF-8, UTF-16 and every single or double byte page. UTF-32
// has no encoder there, so such a file keeps the buffered path, which at least loads
// it instead of failing.
bool CanConvertToUtf8(int codePage)
{
    return FILE_ENCODE_UTF32BE != codePage && FILE_ENCODE_UTF32LE != codePage;
}

} // namespace

EditorFile::~EditorFile() = default;

bool EditorFile::ReadToBuffer(const std::wstring &path, int &codePage, PrettyBuffer &buffer,
                              int &fileSize, FILETIME &lastWriteTime, bool &hasBom)
{
    fileSize      = 0;
    lastWriteTime = FILETIME{};
    hasBom        = false;

    DWORD  openError = ERROR_SUCCESS;
    HANDLE hOpenFile = OpenForRead(path, openError);

    if (INVALID_HANDLE_VALUE == hOpenFile) {
        LOG(WARNING) << "ReadToBuffer: CreateFile failed. Error: " << openError << " path: " << path;
        return false;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(hOpenFile, &size)) {
        DWORD sizeError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: GetFileSizeEx failed. Error: " << sizeError << " path: " << path;
        return false;
    }

    // The text model addresses content with int offsets; a larger file cannot be
    // loaded without overflowing them.
    if (size.QuadPart > INT_MAX - 16) {
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: file too large. Size: " << size.QuadPart << " path: " << path;
        return false;
    }
    const int totalSize = static_cast<int>(size.QuadPart);

    int bomLen = 0;
    if (FILE_ENCODE_NONE == codePage) {
        bomLen = GetCodePageByFileBom(hOpenFile, codePage);
    }
    if (bomLen > totalSize) {
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: unexpected BOM length " << bomLen << " for size " << totalSize
                   << " path: " << path;
        return false;
    }
    hasBom = (bomLen > 0);

    // The buffer is not zero filled, so a short read would leave uninitialized
    // bytes behind: read until the whole content is in and verify the length.
    if (!buffer.Init(totalSize - bomLen, 0)) {
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: out of memory for " << totalSize - bomLen << " bytes path: " << path;
        return false;
    }

    if (::SetFilePointer(hOpenFile, bomLen, nullptr, FILE_BEGIN) != bomLen) {
        DWORD seekError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: SetFilePointer failed. Error: " << seekError << " path: " << path;
        return false;
    }

    int readLen = 0;
    while (readLen < buffer.Size()) {
        DWORD dwRead = 0;
        if (!ReadFile(hOpenFile, buffer.CharData() + readLen,
                static_cast<DWORD>(buffer.Size() - readLen), &dwRead, nullptr)) {
            DWORD readError = GetLastError();
            CloseHandle(hOpenFile);
            LOG(ERROR) << "ReadToBuffer: ReadFile failed. Error: " << readError << " path: " << path;
            return false;
        }
        if (0 == dwRead) {
            break;
        }
        readLen += static_cast<int>(dwRead);
    }

    FILETIME stamp = {};
    if (!GetFileTime(hOpenFile, nullptr, nullptr, &stamp)) {
        // Without a stamp the reload check could not tell whether the file changed
        // again, so treat it as a failed read.
        DWORD stampError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToBuffer: GetFileTime failed. Error: " << stampError << " path: " << path;
        return false;
    }

    LARGE_INTEGER sizeAfter = {};
    const bool    sizeKnown = (FALSE != GetFileSizeEx(hOpenFile, &sizeAfter));
    CloseHandle(hOpenFile);

    if (readLen != buffer.Size()) {
        // The file was truncated while it was being read; a partial buffer must
        // never replace the content that is already loaded.
        LOG(WARNING) << "ReadToBuffer: short read " << readLen << "/" << buffer.Size() << " path: " << path;
        return false;
    }

    // A writer truncates the file before it fills it again, so it can legitimately
    // look empty for a moment. Loading it as an empty document would show a blank
    // page: leave the current content in place and retry instead.
    if (0 == buffer.Size() && sizeKnown && sizeAfter.QuadPart > totalSize) {
        LOG(WARNING) << "ReadToBuffer: file is empty and being written, retrying later. Path: " << path;
        return false;
    }

    fileSize      = readLen;
    lastWriteTime = stamp;
    return true;
}

EditorFile::LoadMode EditorFile::ReadToMapping(const std::wstring &path, int codePage, MappedLoad &out)
{
    // Only UTF-8 content can be used in place; every other encoding is converted from
    // the mapping afterwards, which still means the file is read only once.
    if (!CanConvertToUtf8(codePage)) {
        return LoadMode::Fallback;
    }

    DWORD  openError = ERROR_SUCCESS;
    HANDLE hOpenFile = OpenForRead(path, openError);
    if (INVALID_HANDLE_VALUE == hOpenFile) {
        LOG(WARNING) << "ReadToMapping: CreateFile failed. Error: " << openError << " path: " << path;
        return LoadMode::Failed;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(hOpenFile, &size)) {
        DWORD sizeError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: GetFileSizeEx failed. Error: " << sizeError << " path: " << path;
        return LoadMode::Failed;
    }

    // The text model addresses content with int offsets; a larger file cannot be
    // loaded without overflowing them.
    if (size.QuadPart > INT_MAX - 16) {
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: file too large. Size: " << size.QuadPart << " path: " << path;
        return LoadMode::Failed;
    }
    const int totalSize = static_cast<int>(size.QuadPart);

    int bomLen = 0;
    if (FILE_ENCODE_NONE == codePage) {
        bomLen = GetCodePageByFileBom(hOpenFile, codePage);
    }
    if (bomLen > totalSize) {
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: unexpected BOM length " << bomLen << " for size " << totalSize
                   << " path: " << path;
        return LoadMode::Failed;
    }
    out.hasBom = (bomLen > 0);

    // A BOM settles the encoding of a UTF-16 or GB18030 file, so the probe result is
    // all the detection needed and the content still goes through the mapping. UTF-32
    // is the one encoding without a converter (see CanConvertToUtf8).
    if (!CanConvertToUtf8(codePage)) {
        CloseHandle(hOpenFile);
        return LoadMode::Fallback;
    }

    // The BOM probe left the pointer at 4 bytes, so seek explicitly either way.
    if (::SetFilePointer(hOpenFile, bomLen, nullptr, FILE_BEGIN) != bomLen) {
        DWORD seekError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: SetFilePointer failed. Error: " << seekError << " path: " << path;
        return LoadMode::Failed;
    }

    const int contentSize = totalSize - bomLen;

    // An empty file has nothing to map: CreateFileMapping() rejects a zero size.
    if (contentSize <= 0) {
        FILETIME stamp = {};
        if (!GetFileTime(hOpenFile, nullptr, nullptr, &stamp)) {
            DWORD stampError = GetLastError();
            CloseHandle(hOpenFile);
            LOG(ERROR) << "ReadToMapping: GetFileTime failed. Error: " << stampError << " path: " << path;
            return LoadMode::Failed;
        }

        LARGE_INTEGER sizeAfter = {};
        const bool    sizeKnown = (FALSE != GetFileSizeEx(hOpenFile, &sizeAfter));
        CloseHandle(hOpenFile);

        // A writer truncates the file before it fills it again, so it can
        // legitimately look empty for a moment: retry instead of showing a blank
        // page. Loading it as empty while it grows would lose the real content.
        if (sizeKnown && sizeAfter.QuadPart > totalSize) {
            LOG(WARNING) << "ReadToMapping: file is empty and being written, retrying later. Path: " << path;
            return LoadMode::Failed;
        }

        out.codePage      = (FILE_ENCODE_NONE == codePage) ? FILE_ENCODE_UTF8 : codePage;
        out.fileSize      = 0;
        out.lastWriteTime = stamp;
        return LoadMode::Loaded;
    }

    if (!out.map.Create(static_cast<size_t>(contentSize), true)) {
        DWORD mapError = GetLastError();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: CreateFileMapping failed for " << contentSize << " bytes. Error: "
                   << mapError << " path: " << path;
        return LoadMode::Failed;
    }

    void *mem = out.map.Memory();
    if (nullptr == mem) {
        out.map.Close();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: file mapping view is not available. Path: " << path;
        return LoadMode::Failed;
    }

    // Reading straight into the view skips the heap buffer and the copy that
    // LoadBuffer() would otherwise do. Verify the length: a short read would
    // leave unreadable bytes in the mapping.
    int readLen = 0;
    while (readLen < contentSize) {
        DWORD dwRead = 0;
        if (!ReadFile(hOpenFile, static_cast<char *>(mem) + readLen,
                static_cast<DWORD>(contentSize - readLen), &dwRead, nullptr)) {
            DWORD readError = GetLastError();
            out.map.Close();
            CloseHandle(hOpenFile);
            LOG(ERROR) << "ReadToMapping: ReadFile failed. Error: " << readError << " path: " << path;
            return LoadMode::Failed;
        }
        if (0 == dwRead) {
            break;
        }
        readLen += static_cast<int>(dwRead);
    }

    FILETIME stamp = {};
    if (!GetFileTime(hOpenFile, nullptr, nullptr, &stamp)) {
        // Without a stamp the reload check could not tell whether the file changed
        // again, so treat it as a failed read.
        DWORD stampError = GetLastError();
        out.map.Close();
        CloseHandle(hOpenFile);
        LOG(ERROR) << "ReadToMapping: GetFileTime failed. Error: " << stampError << " path: " << path;
        return LoadMode::Failed;
    }

    CloseHandle(hOpenFile);

    if (readLen != contentSize) {
        // The file was truncated while it was being read; a partial buffer must
        // never replace the content that is already loaded.
        out.map.Close();
        LOG(WARNING) << "ReadToMapping: short read " << readLen << "/" << contentSize << " path: " << path;
        return LoadMode::Failed;
    }

    // Detection runs on exactly the bytes the buffered path would have seen (BOM
    // stripped, same length), so both paths classify a file the same way.
    if (FILE_ENCODE_NONE == codePage) {
        codePage = DetectFileEncode(static_cast<const char *>(mem), readLen);
    }
    if (FILE_ENCODE_UTF8 != codePage) {
        // Keep the mapping: the bytes are already here, so the caller converts from
        // it instead of reading the file a second time.
        out.codePage      = codePage;
        out.fileSize      = readLen;
        out.lastWriteTime = stamp;
        return LoadMode::FallbackMapped;
    }

    // The validator reads every byte of the file anyway, so it reports the newline
    // bytes in the same pass instead of a separate scan.
    bool hasCr = false;
    bool hasLf = false;
    if (!CheckUtf8AndNewlines(static_cast<const unsigned char *>(mem), readLen, hasCr, hasLf)) {
        CheckUtf8CodeScalar(static_cast<unsigned char *>(mem), readLen);
    }

    EnterMode *enterMode = nullptr;
    int        newSize   = readLen;
    if (hasCr) {
        newSize = NormalizeNewlineToLf(static_cast<const unsigned char *>(mem), readLen,
                                       static_cast<unsigned char *>(mem), &enterMode);
    } else {
        enterMode = GetNewLineModeByType(hasLf ? EnterMode_Unix : EnterMode_Win);
    }
    out.map.SetFileSize(newSize);

    out.codePage      = codePage;
    out.fileSize      = readLen;
    out.lastWriteTime = stamp;
    out.enterMode     = enterMode;
    return LoadMode::Loaded;
}

void EditorFile::InstallMapped(MappedLoad &load, const std::wstring &path)
{
    ZWASSERT(!_fileMap.IsValid());

    SetLoadedFileInfo(path, load.fileSize, load.lastWriteTime);
    _fileInfo.codePage  = load.codePage;
    _fileInfo.enterMode = load.enterMode;
    _fileInfo.bHasBom   = load.hasBom;
    _fileSize           = load.map.GetFileSize();
    _fileMap.Swap(load.map);
}

bool EditorFile::InstallConverted(MappedLoad &load, const std::wstring &path)
{
    ZWASSERT(!_fileMap.IsValid());

    // The destination is created once its size is known, so the converted text lands
    // in the document storage and nowhere else. A page of mostly single byte
    // characters can outgrow the first guess: the sink then closes that mapping and
    // hands out a bigger one, and the conversion restarts.
    const int produced = ConvertToUtf8(
        load.codePage, static_cast<const char *>(load.map.Memory()), load.map.GetFileSize(),
        [this](int capacity) -> char * {
            if (_fileMap.IsValid()) {
                if (_fileMap.GetViewSize() >= capacity) {
                    return static_cast<char *>(_fileMap.Memory());
                }
                _fileMap.Close();   // too small for the next chunk
            }
            if (!_fileMap.Create(static_cast<size_t>(capacity), true)) {
                return nullptr;
            }
            return static_cast<char *>(_fileMap.Memory());
        });
    if (produced < 0) {
        _fileMap.Close();
        LOG(ERROR) << "InstallConverted: cannot convert the mapped content. codePage: "
                   << load.codePage << " path: " << path;
        return false;
    }

    // The raw bytes are not needed any more: drop that mapping before the
    // normalization pass, so the peak stays close to the size of the document.
    load.map.Close();

    SetLoadedFileInfo(path, load.fileSize, load.lastWriteTime);
    _fileInfo.codePage = load.codePage;
    _fileInfo.bHasBom  = load.hasBom;

    void     *mem     = _fileMap.Memory();
    const int newSize = NormalizeNewlineToLf(static_cast<const unsigned char *>(mem), produced,
                                             static_cast<unsigned char *>(mem), &_fileInfo.enterMode);
    _fileMap.SetFileSize(newSize);
    _fileSize = newSize;
    return true;
}

void EditorFile::SetLoadedFileInfo(const std::wstring &path, int fileSize, const FILETIME &lastWriteTime)
{
    _fileInfo.Clear();
    _fileInfo.filePath      = path;
    _fileInfo.fileSize      = fileSize;
    _fileInfo.lastWriteTime = lastWriteTime;
    _fileSize               = 0;
    _isModifyExternal       = false;
}

bool EditorFile::LoadBuffer(PrettyBuffer &buffer, int codePage)
{
    ZWASSERT(!_fileMap.IsValid());

    if (codePage == FILE_ENCODE_NONE) {
        codePage = DetectFileEncode(buffer, buffer.Size());
    }

    _fileInfo.codePage = codePage;
    ConvertToUft8(_fileInfo.codePage, buffer);
    return AttachBuffer(buffer);
}

bool EditorFile::AttachBuffer(PrettyBuffer &buffer)
{
    // An empty file has nothing to map: CreateFileMapping() rejects a zero size.
    // The caller turns this into a single blank line.
    if (buffer.Size() <= 0) {
        _fileSize = 0;
        return true;
    }

    if (!_fileMap.Create(buffer.Size(), true)) {
        LOG(ERROR) << "AttachBuffer: CreateFileMapping failed for " << buffer.Size() << " bytes. Error: "
                   << GetLastError() << " path: " << _fileInfo.filePath;
        return false;
    }

    void *mem = _fileMap.Memory();
    if (nullptr == mem) {
        _fileMap.Close();
        LOG(ERROR) << "AttachBuffer: file mapping view is not available. Path: " << _fileInfo.filePath;
        return false;
    }

    int newSize = NormalizeNewlineToLf(buffer.UCharData(), buffer.Size(),
        (unsigned char *)mem, &_fileInfo.enterMode);
    _fileMap.SetFileSize(newSize);
    _fileSize = newSize;
    return true;
}

bool EditorFile::LoadMapFile(const std::wstring &path, const std::wstring &mapPath, int fileSize, int codePage)
{
    ZWASSERT(!_fileMap.IsValid());
    ZWASSERT(!_fileInfo.IsValid());

    if (_fileMap.OpenMapFile(mapPath, fileSize)) {
        _fileSize          = _fileMap.GetFileSize();
        _fileInfo.fileSize = fileSize;
        _fileInfo.filePath = path;
        _fileInfo.codePage = codePage;
        return true;
    }

    return false;
}

bool EditorFile::GetFileBuffer(PrettyConstBuffer &buffer)
{
    if (_fileMap.IsValid()) {
        buffer.Attach(_fileMap.Memory(), _fileMap.GetFileSize());
        return true;
    }
    return false;
}

bool EditorFile::IsDiskFileReadable()
{
    return IsFileReadable(GetFilePath());
}

inline long long FileTimeDiffMillis(const FILETIME &a, const FILETIME &b)
{
  ULARGE_INTEGER ua, ub;
  ua.LowPart  = a.dwLowDateTime;
  ua.HighPart = a.dwHighDateTime;

  ub.LowPart  = b.dwLowDateTime;
  ub.HighPart = b.dwHighDateTime;

  LONGLONG diff100ns = static_cast<LONGLONG>(ua.QuadPart) - static_cast<LONGLONG>(ub.QuadPart);
  return diff100ns / 10000;
}

bool EditorFile::IsModify()
{
    bool bRet = false;

    if (_isModifyExternal)
    {
      return true;
    }

    if (GetFilePath().length() == 0)
        return bRet;

    FILETIME lastWrite;
    if (GetFileStamp(GetFilePath(), lastWrite)
        && CompareFileTime(&_fileInfo.lastWriteTime, &lastWrite) != 0) {
        auto diff = FileTimeDiffMillis(lastWrite, _fileInfo.lastWriteTime);
        if (diff > 1000)
        {
          bRet = true;
        }
    }

    return bRet;
}

const FileInfo &EditorFile::GetFileInfo()
{
    return _fileInfo;
}

void EditorFile::SetHasBom(bool hasBom)
{
    _fileInfo.bHasBom = hasBom;
}

void EditorFile::SetCodepage(int codePage)
{
    _fileInfo.codePage   = codePage;
    _fileInfo.encodeName = GetFileInfoCodepageName(_fileInfo.codePage);
}

BOOL EditorFile::CheckSave()
{
    BOOL bRet = TRUE;

    if (IsModify()) {
        if (IDYES
            != MessageBox(nullptr, L"This file  is modified by an external program,Do you want to Write anyway?",
                L"File Modified Warning", MB_YESNO | MB_ICONWARNING)) {
            bRet = FALSE;
        }
    }
    return bRet;
}

void EditorFile::Close()
{
    _fileInfo.Clear();
    _fileMap.Close();
    _fileSize         = 0;
    _isModifyExternal = false;
}

} // namespace editor_model
