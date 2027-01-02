#pragma once
#include "editor/EditorModel/syntax/SyntaxHighlightData.h"
#include "editor/EditorModel/syntax/TextFormatter.h"
#include "editor/EditorModel/search/BackForwardViewSearch.h"
#include "TextSnapshot.h"


namespace editor_model {

class EDITOR_MODEL_EXPORT TextDrawContext
{
public:
    virtual int StartDrawLine()                      = 0;
    virtual double GetLineCharWidth(const LineIterator& it, bool inverse) = 0;
    virtual void  SetCurrentWidth(double width) = 0;
};

class EDITOR_MODEL_EXPORT TextModel : public EditorRBTree, public ZwWeakPtr
{
public:
  friend class TextlineLoadHelp;
  friend class TextLine;
public:
  virtual double GetLineHeight() { return 0.f; }
  virtual std::unique_ptr<TextDrawContext> CreateTextDrawContext() { return nullptr; }
  virtual void SetCaretPos(const ZwPoint& ptLineCol, bool makeVisible) {}
  virtual void MakeCaretPosValid() {}
  virtual void SetSelectRegion(const ZwPoint& startLineCol, const ZwPoint& endLineCol, bool bColumnMode, bool notify = true)  {}
  virtual void RedrawDocRegion(rect& region, bool redawLeftLabel = true) {}
  virtual void Redraw() {};
  virtual void FileStatusChanged(FileStatus status) {}
  // Called after a ModifyGroup with actual text changes is committed. The range
  // describes the touched lines/columns so ViewSearch can shift its cached
  // match positions instead of re-searching; `contiguous` is false for groups
  // that touched multiple disjoint ranges (callers should fall back to a full
  // refresh).
  virtual void OnModifyGroupCompleted(const ModifyGroupRange& range) {}
  virtual double GetTextRegionWidth() { return 0.f; }
  virtual bool IsAutoWrapper() { return false; }
  virtual void UpdateHScroll(int fromLine, int toLine) {}
  virtual int  GetScrollLine() {return 0;}
  virtual void SetScrollLine(int line) {}
  virtual void OnSetLanguage(const std::string& name) {}
  virtual double GetColumnWidth() const {return {};}
public:
  bool IsValid() { return _lines > 0; }
  TextModel(const std::string guid,bool agentMode, int preLine = 0);
  virtual ~TextModel();
  void SetPreLineLen(int len);
  void SetLanguage(const std::string &name);
  std::string GetLanguage();
  EnterMode* GetSaveEnterMode();
  void SetSaveEnterMode(EnterMode* saveEnterMode);
  void SetHasBom(bool hasBom);
  bool LoadBuffer(PrettyBuffer& buffer, int encode);
  bool LoadFile(const std::wstring& path, int codePage = FILE_ENCODE_NONE);
  // Reloads `path` into this model. The new content is read completely before
  // the current text is released, so a failed read leaves the document intact
  // and returns false; the caller can retry later.
  bool ReloadFile(const std::wstring& path, int codePage = FILE_ENCODE_NONE);
  bool LoadMapFile(const std::wstring &path, const std::wstring &mapPath,int codePage,int fileSize);
  std::string DetectLanguage();
  // True when the loaded content is clearly an XML document (declaration,
  // comment/DOCTYPE or a root element tag). Used for files whose extension
  // does not map to any language.
  bool IsXmlContent();
  void LoadConstBuffer(const PrettyConstBuffer& buffer);
  // Called by ReloadFile() once the new content was read and right before the
  // current text is released, so derived models can drop state tied to the old
  // document (highlight caches, status flags, ...).
  virtual void OnBeforeReload() {}
  // Called by Reset() right before the memory pool is released, so derived models
  // must drop every pointer that lives in it (find highlight trie, caches, ...).
  virtual void OnPoolReset() {}
  bool NewFile();
  void DeleteTextNode(EditorRBTreeNode* node);
  // Releases a removed line's owned resources (pool buffer / BufferLine /
  // SharedLineText) before its descriptor is discarded. Mapping-backed lines
  // own nothing. Safe to call on an already-empty line.
  void ReleaseLine(NormalLine& line);
  void ReleaseLineRange(EditorRBTreeNode* node, int from, int to);
  void ReleaseNodeLines(EditorRBTreeNode* node);
  bool GetFirstLine(TextLine& line);
  bool GetLastLine(TextLine &line);
  bool GotoLine(int index, bool computerLogicLine, TextLine &line);
  bool GotoLogicLine(int index, TextLine &line);
  int  GetLogicLineByDocPos(float docPos);
  int  GetLineByteOffset(int line);
  int  GetByteOffset(const ZwPoint& lineCol);
  int  GetLineByByteOffset(int byteOffset);
  bool GetLineColByByteOffset(int byteOffset, ZwPoint& lineCol);
  std::wstring GetMapFileName();
  int  GetLogicLines() { return _logicLines; }
  int  GetLines() { return _lines; }
  int GetFileSize() { return _file.GetFileSize(); }
  int GetFileMapSize() { return _file.GetFileMapSize(); }
  std::wstring GetFilePath();
  void SetFilePath(const std::wstring& path);
  int  GetCodepage();
  void SetCodepage(int codepage);
  const FileInfo& GetFileInfo() { return _file.GetFileInfo(); }
  TextLineTrait* GetLineTrait() { return &_trait; }
  TextMemPool *GetMemPool() { return &_memPool; }
  void ChangeFileSize(int diff);
  void AddModifyRecord(TextModify* pModifyInfo);
  p_record_item* NewModifyRecordItem(int textLen);
  void OnSyncModifyRecordItem(p_record_item* rec,bool applyRecord, bool setWritePos);
  AbstractObject* CreateModifyGroup();
  bool ModifyText(const TextModifyPara& paras, AbstractObject* context = nullptr);
  bool GetTextDocRegion(const ZwPoint& startPos, const ZwPoint& endPos, bool igoreEnd, rect& region);
  bool GetRegionText(const ZwPoint& startPos, const ZwPoint& endPos, bool colummnMode, bool skipHideLine,
    PrettyBuffer& buffer);
  void GetLineMetadata(EditorRBTreeNode* x, int from, int to, EditorRBTreeDelta& delta);
  void UpdateLineMetadata(EditorRBTreeNode* x, const EditorRBTreeDelta& delta);
  bool BackwardRestoreOneEditRecord();
  bool ForwardRestoreOneEditRecord();
  void AppendTextInNewLine(const unsigned char *data, int len, TextLine &appendline);
  void AppendLines(int lines, bool blank = true);
  void DeleteLines(int from, int to);
  void AppendLinesBeforeBegin(int lines, bool blank);
  void Reset();
  void AppendText(unsigned char* data, int len,int insertFlags);
  bool Format();
  bool CanFormat();
  bool SaveToFile(const std::wstring &szPath, bool bForceSave);
  // Saves with an explicit encoding. The text stays as it is; the file info takes
  // the new encoding over so later saves write the same bytes. A failed write
  // restores the previous encoding.
  bool SaveToFile(const std::wstring &szPath, bool bForceSave, int codePage, bool hasBom);
  void GetTextBuffer(PrettyBuffer& buffer);
  bool SaveToBuffer(PrettyBuffer& buffer);
  ZwStatus& GetStatus() { return _status; }
  EditorRBTreeNode *InsertTextNodeRight(EditorRBTreeNode *node, EditorRBTreeNode *insertNode);
  EditorRBTreeNode *InsertTextNodeLeft(EditorRBTreeNode *node, EditorRBTreeNode *insertNode);
  std::string GetGuid() const { return _guid; }
  bool IsDiskFileExternalModify();
  bool IsDiskFileReadable();
  bool IsDiskFileModified();
  bool IsModified();
  void SetForeground(bool isForeground);
  // Releases every highlight allocation for a backgrounded document: the per-line
  // runs/row tables, the parsed tree, injection trees and the shared text source
  // reference. Coming back rebuilds them with a fresh parse.
  void ReleaseHighlightCaches();
  // True when the host window is currently displayed. Used to keep the active
  // tab's highlight while the application itself is inactive.
  virtual bool IsHostWindowVisible() const { return false; }
  uint64_t GetModifyIndex() const { return _modifyIndex; }
  void IncModifyIndex() {
    _modifyIndex = GetModifyIndex() + 1;
    // Any edit invalidates the settled bracket match until the next delayed
    // re-match is scheduled after a highlight parse.
    _highlightSettled = false;
  }
  void SetModifyIndex(uint64_t modifyIndex) { _modifyIndex = modifyIndex; }

  // In-process tree-sitter highlighting (single process). RequestHighlight is
  // debounced and asynchronous; the renderer reads GetHighlightData() on the UI
  // thread.
  void RequestHighlight(const std::string& language = NULL_STRA);
  // Starts a silent background download of the plugin that provides
  // `normalized_language`, then re-runs RequestHighlight when it becomes ready.
  // No UI is shown; failures are retried with the plugin manager's cooldown.
  void RequestBackgroundLanguageInstall(const std::string& normalized_language);
  // Lazily computes (and caches) tree-sitter color runs for the visible lines.
  // Only the [startChar, endChar) column window is computed.
  void EnsureHighlightRange(int firstLine, int lastLine, int startChar, int endChar);
  // Fetches runs + folds for one contiguous block of lines and caches them per
  // line. Called by EnsureHighlightRange so a scroll window costs one query per
  // block instead of one per line.
  void ApplyHighlightBlock(int firstLine, int lastLine, int startChar, int endChar);
  // Warms the highlight cache for a scroll window before drawing. Only lines that
  // have no data at all are queried, so the per-line requests issued by the draw
  // loop for a different column window do not re-trigger a prefetch.
  void PrefetchHighlightRange(int firstLine, int lastLine, int maxChars);
  const SyntaxHighlightData& GetHighlightData() const { return _highlightData; }

  // Appends the whole document text (UTF-8, LF) into `out`. Used to materialize
  // the text handed to tree-sitter for parsing; there is no persistent mirror.
  void GetDocumentText(std::string& out);

  // Builds (or rebuilds) the read-only snapshot of the current text, sharing the
  // file mapping and any SharedLineText with the live model. Cheap: it copies no
  // text after the first snapshot.
  void BuildSnapshot();

  // False while the document is being edited and until the delayed re-match is
  // scheduled after a highlight parse. The renderer keeps the bracket highlight
  // hidden while unsettled so it is never paired against a stale snapshot.
  bool IsHighlightSettled() const { return _highlightSettled; }
  // Called on the UI thread once the highlight has settled, so the renderer can
  // recompute the bracket match for the current caret.
  virtual void OnHighlightSettled() {}
#ifndef FINAL_RELEASE
  unsigned GetAllTextCrc32();
  bool CheckLineByteOffset();
#endif
  bool SearchNext(const  SearchInputPara& inPara, SearchOutPara& outPara);
  bool SearchPrev(const  SearchInputPara& inPara, SearchOutPara& outPara);
  int ReplaceAll(const  SearchInputPara& inPara, const std::string& text);
  bool IsConsoleMode() { return _status.GetStatus(ZwModel_Attri_Console); }

  protected:
  // Installs a buffer produced by EditorFile::ReadToBuffer() and makes it the
  // current text. The file info (path/size/stamp) is committed here, after the
  // content has been read successfully.
  bool InstallFileBuffer(PrettyBuffer& fileBuffer, int codePage, const std::wstring& path,
                         int fileSize, const FILETIME& lastWriteTime, bool hasBom);
  // Installs content that EditorFile::ReadToMapping() read straight into a mapping.
  bool InstallMappedFile(MappedLoad& load, const std::wstring& path);
  // Installs content that was mapped but has to be converted (GBK, UTF-16, ...):
  // the conversion runs on the mapping, so the file is read only once.
  bool InstallConvertedFile(MappedLoad& load, const std::wstring& path);
  static BackForwardViewSearch _sbackForwardSearch;
  TextLineTrait _trait;
  int _lines              = 0;
  int _logicLines = 0;
  EditorFile _file;
  TextMemPool _memPool;
  ModifyRecords _modifyRecords;
  ZwStatus      _status;
  std::string   _guid;
  std::string   _language;
  SyntaxHighlightData _highlightData;
  // Read-only snapshot of the text at the last parsed version; shared with the
  // live model's SharedLineText and with the syntax service. Declared after
  // _memPool so it is released first.
  std::shared_ptr<TextSnapshot> _snapshot;
  uint64_t _highlightDebounceTask = 0;
  // False from the first edit until the bracket re-match is rescheduled after a
  // highlight parse; see IsHighlightSettled().
  bool _highlightSettled = false;
  uint64_t _bracketMatchTask = 0;
  uint64_t _backgroundReleaseTask = 0;
  // False while the document's tab is in the background: pending highlight work
  // is cancelled and a finished parse must not rebuild the per-line data.
  bool _isForeground = true;
  uint64_t _modifyIndex = 0;
  bool _agentMode       = false;
};
} // namespace editor_model