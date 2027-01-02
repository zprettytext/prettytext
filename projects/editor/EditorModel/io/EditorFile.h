#pragma  once
//#pragma warning(default:4005)
#pragma warning(disable:4355)
#include "FileMapping.h"

namespace editor_model {
  class TextModel;

  // Content read straight into a file mapping by EditorFile::ReadToMapping().
  // LoadMode::Loaded hands it to InstallMapped(), which takes the mapping over;
  // LoadMode::FallbackMapped leaves it to the caller, who converts the bytes from it
  // and then drops it. Either way it must not be used after that.
  struct MappedLoad
  {
    FileMapping map;
    int         codePage      = FILE_ENCODE_NONE;
    int         fileSize      = 0;   // bytes on disk, BOM excluded
    FILETIME    lastWriteTime = {};
    EnterMode*  enterMode     = nullptr;
    bool        hasBom        = false;

    MappedLoad() = default;
    MappedLoad(const MappedLoad&) = delete;
    MappedLoad& operator=(const MappedLoad&) = delete;
  };

  class EDITOR_MODEL_EXPORT EditorFile
  {
  public:
    enum class LoadMode {
      Loaded,          // `out` holds the content; install it with InstallMapped()
      FallbackMapped,  // `out.map` holds the raw bytes; convert from it, then drop it
      Fallback,        // nothing was read; use ReadToBuffer() + LoadBuffer() (UTF-32)
      Failed,          // the file cannot be read
    };

    EditorFile();
    ~EditorFile();
    // Reads `path` into `out` without the intermediate heap buffer: the bytes go
    // straight into the mapping and are normalized in place. UTF-8/ASCII content can
    // be used as it is; every other encoding comes back as LoadMode::FallbackMapped
    // with the raw bytes still in `out.map`, so the caller converts them from memory
    // instead of reading the whole file again. UTF-32 has no converter and keeps the
    // buffered path (LoadMode::Fallback).
    static LoadMode ReadToMapping(const std::wstring &path, int codePage, MappedLoad &out);
    // Makes a mapping produced by ReadToMapping() the current storage.
    void InstallMapped(MappedLoad &load, const std::wstring &path);
    // Same for a mapping whose bytes have to be converted (GBK, UTF-16, ...): the
    // conversion writes straight into the document mapping and is normalized in
    // place, so the content is copied once instead of three times. Takes the
    // mapping over on success.
    bool InstallConverted(MappedLoad &load, const std::wstring &path);
    // Reads `path` into `buffer` without creating a mapping, so a caller can keep
    // its current document when the read fails. A transient sharing violation
    // (a writer that still holds the file) is retried a few times. `codePage` is
    // replaced by the BOM-detected encoding when FILE_ENCODE_NONE was passed in;
    // fileSize/lastWriteTime describe the bytes that were actually read.
    static bool ReadToBuffer(const std::wstring &path, int &codePage, PrettyBuffer &buffer,
                             int &fileSize, FILETIME &lastWriteTime, bool &hasBom);
    // Applies the identity of a file that was just read. The reload path resets
    // the model before installing the data, so it has to restore the file info.
    void SetLoadedFileInfo(const std::wstring &path, int fileSize, const FILETIME &lastWriteTime);
    void Close();
    bool LoadBuffer(PrettyBuffer& buffer, int codePage = FILE_ENCODE_NONE);
    bool LoadMapFile(const std::wstring &path, const std::wstring &mapPath, int fileSize,int codePage);
    bool GetFileBuffer(PrettyConstBuffer &buffer);
    bool IsDiskFileReadable();
    BOOL SaveFile(const TCHAR* lpszPath, TextModel* textTree);
    BOOL CheckSave();
    bool IsModify();
    std::wstring& GetFilePath() { return _fileInfo.filePath;}
    void SetFilePath(const std::wstring& path) { _fileInfo.filePath = path; }
    int GetCodepage() { return _fileInfo.codePage; }
    void SetCodepage(int codepage);

    EnterMode* GetNewLineMode() { return _fileInfo.enterMode; }
    void SetNewLineMode(EnterMode* newlineMode) { _fileInfo.enterMode = newlineMode; }

    const FileInfo& GetFileInfo();
    void SetHasBom(bool hasBom);
    int GetFileSize() const { return _fileSize; }
    void SetFileSize(int val) { _fileSize = val; }
    // Kernel name of the current section, for a consumer that opens the mapping from
    // another process.
    std::wstring &GetFileMapName() { return _fileMap.GetFileMapName(); }
    int GetFileMapSize() { return _fileMap.GetFileSize(); }
  private:
    bool BackupFile(const std::wstring& originalPath);
    // Maps the buffer as the document storage and normalizes its newlines.
    bool AttachBuffer(PrettyBuffer& buffer);
  protected:
    FileInfo    _fileInfo;
    FileMapping _fileMap;
    int         _fileSize = 0;
    bool        _isModifyExternal = false;
  };
}