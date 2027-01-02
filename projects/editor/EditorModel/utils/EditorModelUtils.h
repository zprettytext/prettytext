#pragma once

namespace editor_model
{
  std::wstring GetFileInfoCodepageName(int incodePage);
  EDITOR_MODEL_API bool IsCodepageHasBom(int codePage);
  int  WriteFileBom(HANDLE hFile, int type);
  EDITOR_MODEL_EXPORT int DetectFileEncode(const char* buffer, int len);
  EDITOR_MODEL_EXPORT int GetFileBomLen(const char* fileData, int len);
  void ConvertToUft8(int codePage, PrettyBuffer& buffer);
  EDITOR_MODEL_EXPORT void CheckUtf8Code(unsigned char* input, int len);
  // Same validation as CheckUtf8Code(), reporting in the same pass whether the
  // content holds any CR and any LF, which saves the caller a scan of its own.
  // Returns true when the content is valid UTF-8 (nothing to repair); the flags are
  // filled either way, so a false result means "call CheckUtf8CodeScalar()".
  EDITOR_MODEL_EXPORT bool CheckUtf8AndNewlines(const unsigned char* input, int len, bool& hasCr, bool& hasLf);
  // Converts `data` from codePage into UTF-8. The destination is requested from
  // `sink`, which receives the capacity required right now and returns a buffer of
  // at least that size (or nullptr to abort). The converted text is written exactly
  // once and never buffered on the heap, so a mapped document can be converted
  // straight into place. Returns the number of bytes written, or -1 when the code
  // page is not supported or the sink refused.
  EDITOR_MODEL_EXPORT int ConvertToUtf8(int codePage, const char* data, int len,
    const std::function<char* (int capacity)>& sink);
  // Byte at a time repair used when the vectorized check rejects the input.
  EDITOR_MODEL_EXPORT void CheckUtf8CodeScalar(unsigned char* input, int len);
  bool IsFileReadable(const std::wstring& path);
  bool IsBinFile(unsigned char* pData, int len, const TCHAR* lpszPath);
  int  GetCodePageByFileBom(HANDLE hFile, int& codePage);
  bool TruncateFile(HANDLE file, int64_t length);
  std::wstring GetTempDir();
  std::wstring CreateTmpFileInDir(const std::wstring& tmpPath);
  EDITOR_MODEL_API EnterMode* GetNewLineModeByType(int type);
  EDITOR_MODEL_API int NormalizeNewlineToLf(const unsigned char* src, int len, unsigned char* dst,
    EnterMode** originalMode = nullptr);
  // Reference byte-at-a-time implementation; NormalizeNewlineToLf dispatches to
  // the vectorized one and both must agree, so tests compare against this.
  EDITOR_MODEL_API int NormalizeNewlineToLfScalar(const unsigned char* src, int len, unsigned char* dst,
    EnterMode** originalMode = nullptr);
  void ComboRegion(const ZwPoint& newSmall, const ZwPoint& newBig, ZwPoint& orgSmall, ZwPoint& orgBig, BOOL insert);
  void NormalizePoint(ZwPoint& p1, ZwPoint &p2);
 } // namespace editor_model
