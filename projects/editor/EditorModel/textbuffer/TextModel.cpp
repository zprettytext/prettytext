#pragma once;
#include "stdafx.h"
#define JSON_USE_IMPLICIT_CONVERSIONS 0
#include "nlohmann/json.hpp"
#include "TextModel.h"
#include "utils/TextlineLoadHelp.h"
#include "line/LineIterator.h"
#include "modify/ModifyGroup.h"
#include "EditorModel/io/EditorSetting.h"
#include "editor/EditorModel/syntax/SyntaxService.h"

#if defined(__AVX2__)
#include <immintrin.h>
#include <intrin.h>
#endif

namespace editor_model {
BackForwardViewSearch TextModel::_sbackForwardSearch;

TextModel::TextModel(const std::string guid, bool agentMode,int preLine)
  : _modifyRecords(this), _agentMode(agentMode), _guid(guid)
{
  _trait._pMemPool     = &_memPool;
  _trait._len_head_pad = preLine;
  TextModelMgr::Singleton().AddTextModel(_guid, this);
}

TextModel::~TextModel()
{
  // Close first: it clears the service cache (dropping its shared reference to
  // the snapshot) and waits for any in-flight parse before the pool goes away.
  syntax::SyntaxService::Instance().CloseDocument(_guid);
  _snapshot.reset();
  TextModelMgr::Singleton().RemoveTextModel(_guid);
}

void TextModel::SetPreLineLen(int len)
{
  _trait._len_head_pad = len;
}

void TextModel::SetLanguage(const std::string &name) 
{
  _language = name;
  OnSetLanguage(name);
}

std::string TextModel::GetLanguage() 
{
  return _language;
}

EnterMode* TextModel::GetSaveEnterMode()
{
  return _file.GetNewLineMode();
}
void TextModel::SetSaveEnterMode(EnterMode *saveEnterMode)
{
  _file.SetNewLineMode(saveEnterMode);
}

void TextModel::SetHasBom(bool hasBom)
{
  _file.SetHasBom(hasBom);
}

bool TextModel::LoadFile(const std::wstring &path, int codePage /*= FILE_ENCODE_NONE*/)
{
  ZWASSERT(!path.empty());

  // An untitled document points at a file that does not exist yet; it opens as
  // an empty document. ReloadFile() is strict and never does this.
  if (INVALID_FILE_ATTRIBUTES == ::GetFileAttributesW(path.c_str())) {
    const DWORD error = GetLastError();
    if (ERROR_FILE_NOT_FOUND == error || ERROR_PATH_NOT_FOUND == error) {
      _file.SetLoadedFileInfo(path, 0, FILETIME{});
      _file.SetCodepage(codePage);
      LoadConstBuffer(PrettyConstBuffer());
      return true;
    }
  }

  // UTF-8 content goes straight into the mapping: no heap buffer, no second copy.
  MappedLoad load;
  const EditorFile::LoadMode mode = EditorFile::ReadToMapping(path, codePage, load);
  if (EditorFile::LoadMode::Loaded == mode) {
    return InstallMappedFile(load, path);
  }
  if (EditorFile::LoadMode::Failed == mode) {
    return false;
  }
  if (EditorFile::LoadMode::FallbackMapped == mode) {
    // The read already produced the bytes: convert them here instead of asking
    // the disk for the same file a second time.
    return InstallConvertedFile(load, path);
  }

  PrettyBuffer fileBuffer;
  int          fileSize      = 0;
  FILETIME     lastWriteTime = {};
  bool         hasBom        = false;
  if (!EditorFile::ReadToBuffer(path, codePage, fileBuffer, fileSize, lastWriteTime, hasBom)) {
    return false;
  }

  return InstallFileBuffer(fileBuffer, codePage, path, fileSize, lastWriteTime, hasBom);
}

bool TextModel::ReloadFile(const std::wstring &path, int codePage /*= FILE_ENCODE_NONE*/)
{
  ZWASSERT(!path.empty());

  // Read the whole file before releasing anything: a reload that fails midway
  // (file still held by the writer, caught while truncated, ...) must keep the
  // text that is currently loaded. The mapping of a direct load is a separate
  // object, so it survives Reset() and is installed afterwards.
  MappedLoad load;
  const EditorFile::LoadMode mode = EditorFile::ReadToMapping(path, codePage, load);

  // Only a fallback without a mapping has to read the file again: FallbackMapped
  // already carries the bytes and is converted after Reset().
  PrettyBuffer fileBuffer;
  int          fileSize      = 0;
  FILETIME     lastWriteTime = {};
  bool         hasBom        = false;
  if (EditorFile::LoadMode::Fallback == mode) {
    if (!EditorFile::ReadToBuffer(path, codePage, fileBuffer, fileSize, lastWriteTime, hasBom)) {
      return false;
    }
  } else if (EditorFile::LoadMode::Failed == mode) {
    return false;
  }

  OnBeforeReload();
  Reset();
  if (EditorFile::LoadMode::Loaded == mode) {
    return InstallMappedFile(load, path);
  }
  if (EditorFile::LoadMode::FallbackMapped == mode) {
    return InstallConvertedFile(load, path);
  }
  return InstallFileBuffer(fileBuffer, codePage, path, fileSize, lastWriteTime, hasBom);
}

bool TextModel::InstallConvertedFile(MappedLoad &load, const std::wstring &path)
{
  // The conversion writes straight into the document mapping, so the content is not
  // buffered on the heap and copied a second time.
  if (!_file.InstallConverted(load, path)) {
    return false;
  }

  PrettyConstBuffer buffer;
  // Empty for an empty file: LoadConstBuffer() then creates the blank document.
  _file.GetFileBuffer(buffer);
  LoadConstBuffer(buffer);
  return true;
}

bool TextModel::InstallMappedFile(MappedLoad &load, const std::wstring &path)
{
  _file.InstallMapped(load, path);

  PrettyConstBuffer buffer;
  // Empty for an empty file: LoadConstBuffer() then creates the blank document.
  _file.GetFileBuffer(buffer);
  LoadConstBuffer(buffer);
  return true;
}

bool TextModel::InstallFileBuffer(PrettyBuffer &fileBuffer, int codePage, const std::wstring &path,
                                  int fileSize, const FILETIME &lastWriteTime, bool hasBom)
{
  _file.SetLoadedFileInfo(path, fileSize, lastWriteTime);
  if (!_file.LoadBuffer(fileBuffer, codePage)) {
    return false;
  }
  // LoadBuffer() only sets the code page; the BOM came from the read above.
  _file.SetHasBom(hasBom);

  PrettyConstBuffer buffer;
  // Empty for an empty file: LoadConstBuffer() then creates the blank document.
  _file.GetFileBuffer(buffer);
  LoadConstBuffer(buffer);
  return true;
}

bool TextModel::LoadBuffer(PrettyBuffer &buffer, int encode)
{
  if (buffer.Size() > 0) {
    if (!_file.LoadBuffer(buffer, encode)) {
      return false;
    }

    PrettyConstBuffer constBuffer;
    if (!_file.GetFileBuffer(constBuffer)) {
      return false;
    }

    LoadConstBuffer(constBuffer);
    return true;
  }

  _file.SetCodepage(encode);
  LoadConstBuffer(buffer);
  return false;
}

namespace
{
// Finds every http:// and https:// run in [text, text + len) and reports it as a
// document offset, `base` being the offset of the first byte. The rules are the
// ones the line scan used to apply inline: case-insensitive prefix, the run ends
// at the first byte fast_is_not_http() rejects, and a run is never rescanned. A
// line ending is such a byte, so a run never crosses a line: the caller can hand
// one line at a time and never has to buffer the URLs of the whole document.
void CollectHttpUrls(const unsigned char *text, int len, int base,
                     std::vector<std::pair<size_t, size_t>> &urls)
{
  // Every URL needs "://", so a line without a colon has nothing to find. The
  // check is a single vectorized pass and skips the per-hit work entirely, which
  // is what plain prose or a log would otherwise pay for every h.
  if (nullptr == memchr(text, ':', static_cast<size_t>(len))) {
    return;
  }

  // A hit only counts when it is not inside a URL that was already collected.
  const auto tryUrl = [&](int hit, int& skipUntil) {
    if (hit + 7 < len
        && (text[hit + 1] == 't' || text[hit + 1] == 'T')
        && (text[hit + 2] == 't' || text[hit + 2] == 'T')
        && (text[hit + 3] == 'p' || text[hit + 3] == 'P')) {
      int offset = 4;
      if (text[hit + offset] == 's' || text[hit + offset] == 'S') {
        offset++;
      }
      if (text[hit + offset] == ':' && text[hit + offset + 1] == '/'
          && text[hit + offset + 2] == '/') {
        int urlEnd = hit + offset + 3;
        while (urlEnd < len && !fast_is_not_http(text[urlEnd])) {
          urlEnd++;
        }
        urls.emplace_back(static_cast<size_t>(base + hit), static_cast<size_t>(urlEnd - hit));
        skipUntil = urlEnd;
      }
    }
  };

  int pos       = 0;
  int skipUntil = 0;

#if defined(__AVX2__)
  // One block load finds both cases at once; the per-hit case is the expensive
  // part otherwise, since prose can contain an h every few bytes.
  const __m256i lowerChar = _mm256_set1_epi8('h');
  const __m256i upperChar = _mm256_set1_epi8('H');
  for (; pos + 32 <= len; pos += 32) {
    const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(text + pos));
    unsigned mask = static_cast<unsigned>(_mm256_movemask_epi8(_mm256_or_si256(
        _mm256_cmpeq_epi8(v, lowerChar), _mm256_cmpeq_epi8(v, upperChar))));
    while (mask) {
      unsigned long bit = 0;
      _BitScanForward(&bit, mask);
      const int hit = pos + static_cast<int>(bit);
      mask &= mask - 1;
      if (hit >= skipUntil) {
        tryUrl(hit, skipUntil);
      }
    }
  }
#endif

  for (; pos < len; ++pos) {
    if (text[pos] == 'h' || text[pos] == 'H') {
      if (pos >= skipUntil) {
        tryUrl(pos, skipUntil);
      }
    }
  }
}
}  // namespace

void TextModel::LoadConstBuffer(const PrettyConstBuffer &buffer)
{
  // A reload replaces the file mapping the snapshot's lines point into.
  syntax::SyntaxService::Instance().CloseDocument(_guid);
  _snapshot.reset();
  _highlightSettled = false;
  if (buffer.Size() > 0) {
    const unsigned char *pText = buffer.UCharData();
    TextlineLoadHelp loadHelp(this);

    int len = buffer.Size();
    if (nullptr == _file.GetNewLineMode()) {
      _file.SetNewLineMode(GetNewLineModeByType(EnterMode_Unix));
    }
    _trait._originFileBuf = const_cast<unsigned char *>(pText);

    if (len > 0) {
      // URLs are collected per line, so the bookkeeping never grows past the line
      // being emitted; a run cannot cross a line, so the result is the same. A
      // document without a colon has no URL at all, and one vectorized pass over it
      // saves a memchr call per line, which is the dominant per line cost.
      const bool maybeUrls = (nullptr != memchr(pText, ':', static_cast<size_t>(len)));
      std::vector<std::pair<size_t, size_t>> urls;

      // Hands one finished line to the loader, together with the URLs that start
      // inside it.
      const auto emitLine = [&](int lineEnd) {
        const int lineStart = loadHelp.LineStart();
        if (maybeUrls && lineEnd > lineStart) {
          CollectHttpUrls(pText + lineStart, lineEnd - lineStart, lineStart, urls);
        }
        if (urls.empty() && loadHelp.AddPlainLine(lineEnd)) {
          return;
        }
        loadHelp.OnFindLine(lineEnd, urls);
        urls.clear();
      };

      int pos = 0;
#if defined(__AVX2__)
      // One block load yields every newline in the next 32 bytes.
      const __m256i newlineChar = _mm256_set1_epi8('\x0a');
      for (; pos + 32 <= len; pos += 32) {
        const __m256i  v    = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pText + pos));
        unsigned       mask = static_cast<unsigned>(
            _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, newlineChar)));
        while (mask) {
          unsigned long bit = 0;
          _BitScanForward(&bit, mask);
          emitLine(pos + static_cast<int>(bit) + 1);
          mask &= mask - 1;
        }
      }
      for (; pos < len; ++pos) {
        if (pText[pos] == '\x0a') {
          emitLine(pos + 1);
        }
      }
#else
      while (pos < len) {
        const void *newline = memchr(pText + pos, '\x0a', static_cast<size_t>(len - pos));
        const int   lineEnd = newline
            ? static_cast<int>(static_cast<const unsigned char *>(newline) - pText) + 1
            : len;
        emitLine(lineEnd);
        pos = lineEnd;
      }
#endif

      // The last line may not end with a newline, so the scan above never saw it.
      // Emitting it through the same path keeps its URLs and its place in the
      // pending batch.
      emitLine(len);
      loadHelp.OnFindEnd();
    }
  }
  else {
    NewFile();
  }
  SetCodepage(_file.GetCodepage());
}

bool TextModel::NewFile()
{
  void *buffer = _memPool.malloc_buffer(sizeof(EditorRBTreeNode));
  auto node    = new (buffer) EditorRBTreeNode();
  _file.SetNewLineMode(GetNewLineModeByType(EnterMode_Unix));
  node->selfDelta._lines      = 1;
  node->selfDelta._logicLines = 1;
  node->customData._data[0].InitLine();
  node->customData._itemcount = 1;

  InsertTextNodeRight(nullptr, node);
  return true;
}

EditorRBTreeNode *TextModel::InsertTextNodeRight(EditorRBTreeNode *node, EditorRBTreeNode *insertNode)
{
  if (nullptr == insertNode) {
    return nullptr;
  }
  _logicLines += insertNode->selfDelta._logicLines;
  _lines += insertNode->selfDelta._lines;
  return InsertRight(node, insertNode);
}

EditorRBTreeNode *TextModel::InsertTextNodeLeft(EditorRBTreeNode *node, EditorRBTreeNode *insertNode)
{
  if (nullptr == insertNode) {
    return nullptr;
  }
  _logicLines += insertNode->selfDelta._logicLines;
  _lines += insertNode->selfDelta._lines;
  return InsertLeft(node, insertNode);
}

bool TextModel::IsDiskFileExternalModify()
{
  return _file.IsModify();
}

bool TextModel::IsDiskFileReadable()
{
  return _file.IsDiskFileReadable();
}

bool TextModel::IsDiskFileModified()
{
  return _file.IsModify();
}

bool TextModel::IsModified()
{
  return _modifyRecords.IsModified();
}

void TextModel::SetForeground(bool isForeground)
{
  _isForeground = isForeground;
  if (isForeground) {
    TextModelMgr::Singleton().SetForegroundModel(this);
    if (_backgroundReleaseTask != 0) {
      TaskManager::Singleton().CancelDelayTask(_backgroundReleaseTask);
      _backgroundReleaseTask = 0;
    }

    // The cached tree may still belong to the current document version (a
    // background release only frees it when SyntaxService::ReleaseMemory runs).
    // In that case coming back needs no reparse at all: restore the per-line
    // tables if they were released and let the first draw prefetch the visible
    // block from the retained tree (a few ms instead of waiting for a parse).
    const syntax::ParseStats stats = syntax::SyntaxService::Instance().GetStats(_guid);
    if (stats.line_count > 0 &&
        stats.line_count == static_cast<uint32_t>(GetLines()) &&
        stats.version == _modifyIndex &&
        syntax::SyntaxService::Instance().IsDocumentOpen(_guid)) {
      if (_highlightData.LineCount() <= 0) {
        _highlightData.Reset(GetLines());
      }
      if (!_highlightSettled) {
        // The tree matches the text, so the bracket may be paired again; do it
        // after this switch handler returns (the view is settled by then).
        _highlightSettled = true;
        auto weak = GetWeakPtr();
        TaskManager::Singleton().PostUITask([this, weak]() {
          if (weak.WasInvalidated()) return;
          OnHighlightSettled();
        });
      }
      Redraw();
      return;
    }

    RequestHighlight();
  } else {
      // A hidden document does not need pending highlight work; the next
      // foreground switch re-requests it.
      if (_highlightDebounceTask != 0) {
          TaskManager::Singleton().CancelDelayTask(_highlightDebounceTask);
          _highlightDebounceTask = 0;
      }
      if (_bracketMatchTask != 0) {
          TaskManager::Singleton().CancelDelayTask(_bracketMatchTask);
          _bracketMatchTask = 0;
      }
      // Release every highlight allocation (runs, per-line tables, parse tree and
      // text source) after the document has been in the background for a while.
      // Coming back does a fresh parse; the text snapshot itself is kept.
      constexpr int kBackgroundReleaseDelayMs = 30 * 1000;
      auto weak                               = GetWeakPtr();
      _backgroundReleaseTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(_backgroundReleaseTask,
          kBackgroundReleaseDelayMs, [this, weak]() {
              if (weak.WasInvalidated())
                  return;
              _backgroundReleaseTask = 0;
              ReleaseHighlightCaches();
          });
  }
}

void TextModel::ReleaseHighlightCaches() {
  // Keep the current tab's highlight while the host window is still displayed.
  if (TextModelMgr::Singleton().GetForegroundModelId() == _guid && IsHostWindowVisible()) {
    return;
  }
  // Free the per-line runs and all six per-row tables (LineCount() becomes 0
  // until the next parse resets them).
  _highlightData.ReleaseMemory();
  _highlightSettled = false;
  // Drop the parsed tree, injections, text source and the service-side per-line
  // cache. Any parse still in flight for this document is discarded.
  //syntax::SyntaxService::Instance().ReleaseMemory(_guid);
}

void TextModel::DeleteTextNode(EditorRBTreeNode *node)
{
  ZWASSERT(node);
  ReleaseNodeLines(node);
  _logicLines -= node->selfDelta._logicLines;
  _lines -= node->selfDelta._lines;
  Delete(node);
}

void TextModel::ReleaseLine(NormalLine& line)
{
  TextLineTrait* trait = &_trait;
  if (line.IsBufLine()) {
    BufferLine* buffer = line._p_buffer_line;
    if (buffer != nullptr) {
      buffer->DeInit(trait);  // releases _shared / frees _data / frees ex-items
      trait->_pMemPool->free_buffer(buffer);
    }
    line._p_buffer_line = nullptr;
  }
  else if (line._mem_mode == LINE_MEM_MODE_SHARED) {
    if (line._line_data != nullptr) {
      reinterpret_cast<SharedLineText*>(line._line_data)->Release(trait->_pMemPool);
    }
    line._line_data = nullptr;
  }
  else if (line._mem_mode == LINE_MEM_MODE_POOL) {
    trait->_pMemPool->free_buffer(line._line_data);  // null-safe
    line._line_data = nullptr;
  }
  // FILEBUF: points into the read-only file mapping, owns nothing.
}

void TextModel::ReleaseLineRange(EditorRBTreeNode* node, int from, int to)
{
  if (node == nullptr) return;
  if (from < 0) from = 0;
  if (to >= node->customData._itemcount) to = node->customData._itemcount - 1;
  for (int i = from; i <= to; ++i) {
    ReleaseLine(node->customData._data[i]);
  }
}

void TextModel::ReleaseNodeLines(EditorRBTreeNode* node)
{
  if (node == nullptr) return;
  ReleaseLineRange(node, 0, node->customData._itemcount - 1);
}

bool TextModel::GetFirstLine(TextLine &line)
{
  ZWASSERT(IsValid());
  line._currentNode = _root->leftest(_root);
  line._offset      = 0;
  line._line        = 0;
  line._logicLine   = 0;
  line._textTree    = this;
  return true;
}

bool TextModel::GetLastLine(TextLine &line)
{
  ZWASSERT(IsValid());
  line._currentNode = _root->righttest(_root);
  line._offset      = line._currentNode->selfDelta.GetLines() - 1;
  line._line        = _lines - 1;
  line._logicLine   = _logicLines - 1;
  line._textTree    = this;
  return true;
}

#ifndef FINAL_RELEASE
unsigned TextModel::GetAllTextCrc32()
{
  unsigned ret = 0x12345678;
  // return ret;
  TextLine textline(this, 0, false);
  while (textline.IsValid()) {
    ret ^= crc32_8bytes(textline.Buffer(), textline.GetLength());

    if (!textline.NextLine()) {
      break;
    }
  }
  return ret;
}

bool TextModel::CheckLineByteOffset()
{
  int byteOffset = 0;
  TextLine textline(this, 0, false);
  while (textline.IsValid()) {
    if (GetLineByteOffset(textline.GetLineNumber()) != byteOffset) {
      ZWASSERT(false);
      return false;
    }
    byteOffset += textline.GetLength();
    if (!textline.NextLine()) {
      break;
    }
  }
  return true;
}
#endif
bool TextModel::SearchNext(const SearchInputPara &inPara, SearchOutPara &outPara)
{
  return _sbackForwardSearch.SearchNext(this, inPara, outPara);
}

bool TextModel::SearchPrev(const SearchInputPara &inPara, SearchOutPara &outPara)
{
  return _sbackForwardSearch.SearchPrev(this, inPara, outPara);
}

int TextModel::ReplaceAll(const SearchInputPara &inPara, const std::string &text)
{
  return _sbackForwardSearch.ReplaceAll(this, inPara, text);
}

// void TextModel::CleanupLineMemory(ZwTextLineA &fromLine)
//{
//  do {
//    if (_file_size > 512 * 1024)
//      break;
//    ZwVirtuallLinearMemBuf cache_buf(1024 * 1024);
//
//    ZwTextLineA text_line(fromLine);
//
//    int rawLineLen             = 0;
//    unsigned char *curWritePtr = 0;
//    while (text_line.valid()) {
//      text_line.InitTextLineBuffer(&_trait);
//      rawLineLen  = text_line._p_cur_line->RawDataLen(&_trait);
//      curWritePtr = cache_buf.GetCurPos();
//
//      cache_buf.CheckValidLenAppend(rawLineLen + sizeof(int));
//      SET_ADDR_INT(curWritePtr, rawLineLen);
//      memcpy(curWritePtr + 4, text_line._p_cur_line->RawBuffer(), rawLineLen);
//      text_line.NextLine(this, 0);
//    }
//
//    _pModel->Reset();
//    Init(2);
//    _file_size = 0;
//
//    int goPos   = 0;
//    curWritePtr = cache_buf._pAddress;
//    ZwTextLineA textLine2;
//
//    while (goPos < cache_buf._len) {
//      AppendLines(1, TRUE);
//      Last(textLine2);
//      rawLineLen = GET_ADDR_INT(curWritePtr + goPos);
//      textLine2.InitLine(&_trait, rawLineLen - _trait._len_head_pad);
//      textLine2.InitTextLineBuffer(&_trait);
//
//      memcpy(textLine2._p_cur_line->RawBuffer(), curWritePtr + goPos + 4, rawLineLen);
//      SET_ADDR_INT(textLine2._p_cur_line->RawBuffer() + 4, 0);
//      goPos += rawLineLen + 4;
//    }
//  } while (0);
//}

bool TextModel::LoadMapFile(const std::wstring &path, const std::wstring &mapPath, int codePage, int fileSize)
{
  ZWASSERT(codePage == FILE_ENCODE_UTF8);
  if (_file.LoadMapFile(path, mapPath, fileSize, codePage)) {
    PrettyConstBuffer buffer;
    _file.GetFileBuffer(buffer);
    LoadConstBuffer(buffer);
    return true;
  }

  return false;
}

std::string TextModel::DetectLanguage()
{
  PrettyConstBuffer buffer;

  _file.GetFileBuffer(buffer);
  auto len = buffer.Size();
  if (len > 1024) {
    len = 1024;
  }
  std::string text(buffer.CharData(), len);
  text.erase(0, text.find_first_not_of(" \t\r\n"));
  std::transform(text.begin(), text.end(), text.begin(), ::tolower);
  if (text.find("<?xml") == 0) {
    return "XML";
  }

  if (text.find("{") == 0 || text.find("[") == 0) {
    if (nlohmann::json::accept(buffer.CharData())) {
      return "JSON";
    }
  }

  if (text.find("#include") == 0) {
    return "C/C++";
  }

  if (text.find("import") == 0 || text.find("def ") == 0) {
    return "Python";
  }
  return DEFAULT_LANGUAGE;
}

bool TextModel::IsXmlContent()
{
  PrettyConstBuffer buffer;
  if (!_file.GetFileBuffer(buffer) || buffer.Size() <= 0) {
    return false;
  }

  const unsigned char* data = buffer.UCharData();
  const int len             = buffer.Size();
  int pos                   = 0;
  if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
    pos = 3;   // UTF-8 BOM
  }
  while (pos < len && (data[pos] == ' ' || data[pos] == '\t' || data[pos] == '\r' || data[pos] == '\n')) {
    ++pos;
  }
  if (pos + 1 >= len || data[pos] != '<') {
    return false;
  }

  // XML declaration, comment/DOCTYPE, or a root element tag.
  const unsigned char next = data[pos + 1];
  return next == '?' || next == '!' || next == '_' || next == ':' ||
         (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z');
}

bool TextModel::GotoLine(int index, bool computerLogicLine, TextLine &line)
{
  ZWASSERT(index >= 0);
  if (index >= _lines)
  {
    index = _lines - 1;
  }
  int logicLine  = 0;
  auto x         = _root;
  int goline     = index;
  line._textTree = this;
  while (true) {
    if (x == RBTreeNode<EditorRBTreeDelta, EditorRBTreeData>::SENTINEL) {
      return false;
    }
    if (x->leftDelta.GetLines() > index) {
      x = x->left;
    }
    else if (x->leftDelta.GetLines() + x->selfDelta.GetLines() > index) {
      logicLine += x->leftDelta.GetLogicLines();
      line._currentNode = x;
      line._offset      = index - x->leftDelta.GetLines();
      for (int i = 0; i < line._offset; i++) {
        logicLine += x->customData._data[i].GetLogicLines();
      }
      line._line      = goline;
      line._logicLine = logicLine;
      break;
    }
    else {
      logicLine += x->leftDelta.GetLogicLines() + x->selfDelta.GetLogicLines();
      index -= x->leftDelta.GetLines() + x->selfDelta.GetLines();
      x = x->right;
    }
  }
  return true;
}

int TextModel::GetByteOffset(const ZwPoint& lineCol)
{
  TextLine line(this);
  if (!line.GotoLine(lineCol.y, false)) {
    return -1;
  }
  int lineByte = GetLineByteOffset(lineCol.y);
  if (lineByte < 0) {
    return -1;
  }
  int strPos = line.StrPos(lineCol.x);
  if (strPos < 0) {
    strPos = line.GetLengthExcludeEnter();
  }
  return lineByte + strPos;
}

bool TextModel::GetLineColByByteOffset(int byteOffset, ZwPoint& lineCol)
{
  int line = GetLineByByteOffset(byteOffset);
  if (line < 0) {
    return false;
  }
  TextLine textLine(this);
  if (!textLine.GotoLine(line, false)) {
    return false;
  }
  int lineByte = GetLineByteOffset(line);
  if (lineByte < 0) {
    return false;
  }
  int strPos = byteOffset - lineByte;
  if (strPos < 0) {
    strPos = 0;
  }
  if (strPos > textLine.GetLength()) {
    strPos = textLine.GetLength();
  }
  lineCol.y = line;
  lineCol.x = utf8_ch_number(textLine.Buffer(), strPos);
  return true;
}

int TextModel::GetLineByByteOffset(int byteOffset)
{
  if (byteOffset < 0 || _lines <= 0) {
    return -1;
  }
  int lo = 0;
  int hi = _lines - 1;
  while (lo < hi) {
    int mid     = (lo + hi + 1) / 2;
    int midByte = GetLineByteOffset(mid);
    if (midByte >= 0 && midByte <= byteOffset) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return lo;
}

int TextModel::GetLineByteOffset(int line)
{
  ZWASSERT(line >= 0);
  if (line >= _lines)
  {
    line = _lines - 1;
  }

  int byteOffset = 0;
  auto x         = _root;
  while (true) {
    if (x == RBTreeNode<EditorRBTreeDelta, EditorRBTreeData>::SENTINEL) {
      return -1;
    }
    if (x->leftDelta.GetLines() > line) {
      x = x->left;
    }
    else if (x->leftDelta.GetLines() + x->selfDelta.GetLines() > line) {
      byteOffset += x->leftDelta.GetByteOffset();
      int offset = line - x->leftDelta.GetLines();
      for (int i = 0; i < offset; i++) {
        byteOffset += x->customData._data[i].GetByteLen();
      }
      return byteOffset;
    }
    else {
      byteOffset += x->leftDelta.GetByteOffset() + x->selfDelta.GetByteOffset();
      line -= x->leftDelta.GetLines() + x->selfDelta.GetLines();
      x = x->right;
    }
  }
}

bool TextModel::GotoLogicLine(int index, TextLine &line)
{
  ZWASSERT(index >= 0);

  int lines       = 0;
  auto x          = _root;
  int gologicline = index;
  while (true) {
    if (x == RBTreeNode<EditorRBTreeDelta, EditorRBTreeData>::SENTINEL) {
      return false;
    }
    if (x->leftDelta.GetLogicLines() > index) {
      x = x->left;
    }
    else if (x->leftDelta.GetLogicLines() + x->selfDelta.GetLogicLines() > index) {
      lines += x->leftDelta.GetLines();
      line._currentNode = x;

      int offset     = index - x->leftDelta.GetLogicLines();
      int realOffset = 0;

      int lineLogics = 0;
      for (int i = 0; i < x->selfDelta._lines; i++) {
        lineLogics = x->customData._data[i].GetLogicLines();
        if (lineLogics == 0) {
          continue;
        }
        if (offset == 0) {
          realOffset = i;
          break;
        }
        if (offset - lineLogics < 0) {
          realOffset = i;
          // gologicline += offset - lineLogics;
          gologicline -= offset;
          break;
        }
        offset -= lineLogics;
      }

      lines += realOffset;
      line._offset    = realOffset;
      line._logicLine = gologicline;
      line._line      = lines;
      break;
    }
    else {
      lines += x->leftDelta.GetLines() + x->selfDelta.GetLines();
      index -= x->leftDelta.GetLogicLines() + x->selfDelta.GetLogicLines();
      x = x->right;
    }
  }
  return true;
}

int TextModel::GetLogicLineByDocPos(float docPos)
{
  ZWASSERT(IsValid());
  if (docPos < 0)
    docPos = 0;
  auto logicLine = int(0.001f + docPos / GetLineHeight());

  if (logicLine >= _logicLines)
    logicLine = _logicLines - 1;

  return logicLine;
}

std::wstring TextModel::GetMapFileName()
{
  return _file.GetFileMapName();
}

std::wstring TextModel::GetFilePath()
{
  return _file.GetFilePath();
}

void TextModel::SetFilePath(const std::wstring &path)
{
  _file.SetFilePath(path);
}

int TextModel::GetCodepage()
{
  return _file.GetCodepage();
}

void TextModel::SetCodepage(int codepage)
{
  _file.SetCodepage(codepage);
}

void TextModel::ChangeFileSize(int diff)
{
  _file.SetFileSize(_file.GetFileSize() + diff);
}

void TextModel::AddModifyRecord(TextModify *pModifyInfo)
{
  IncModifyIndex();
  _modifyRecords.AddModifyRecord(pModifyInfo);
}

p_record_item *TextModel::NewModifyRecordItem(int textLen)
{
  return _modifyRecords.NewRecordItem(textLen);
}

void TextModel::OnSyncModifyRecordItem(p_record_item *rec, bool applyRecord , bool setWritePos)
{
  return _modifyRecords.OnSyncModifyRecordItem(rec, applyRecord, setWritePos);
}

AbstractObject *TextModel::CreateModifyGroup()
{
  return new ModifyGroup(this);
}

bool TextModel::ModifyText(const TextModifyPara &paras, AbstractObject *context)
{
    std::unique_ptr<ModifyGroup> modifyGroup;
    if (nullptr == context) {
        modifyGroup.reset(new ModifyGroup(this));
        context = modifyGroup.get();
    }
    TextModify textModify(this, (ModifyGroup *)context);
    return textModify.ExecuteModify(paras);
}

bool TextModel::GetTextDocRegion(const ZwPoint &startPos, const ZwPoint &endPos, bool igoreEndPos, rect &region)
{
  LogicLine line(this);
  region.left  = 0;
  region.right = 10000;
  if (line.GotoLineCol(startPos.y, startPos.x)) {
    region.top = line.GetLogicLine() * GetLineHeight();
    if (!igoreEndPos) {
      if (line.GotoLineCol(endPos.y, endPos.x)) {
        region.bottom = (1 + line.GetLogicLine()) * GetLineHeight();
        return true;
      }
    }
    else {
      region.bottom = region.top + 10000;
      return true;
    }
  }
  return false;
}

bool TextModel::GetRegionText(const ZwPoint &startPos, const ZwPoint &endPos, bool colummnMode,
  bool skipHideLine, PrettyBuffer &buffer)
{
  ModifyGroup groupLineModify(this);
  TextModify lineop(this, &groupLineModify);

  if (skipHideLine) {
    lineop._flags.SetStatus(LINE_OPERATE_SKIP_HIDELINE);
  }

  if (!colummnMode) {
    lineop._ptStartRowCol = startPos;
    lineop._ptEndRowCol   = endPos;
   
    lineop.GetTextInRegion();
    buffer.SetBuffer(lineop._textParser._pTxt, lineop._textParser._len);
    return true;
  }
  
 
  lineop._textParser.InitVirtualBuffer(GetFileSize());
  ZwVirtuallLinearMemBuf *pVBuf = lineop._textParser._pVirtualBuf;
  float base_char_width         = 0;
  auto p                        = CreateTextDrawContext();
  LogicLine text_line(this);

  double yPos          = startPos.y;
  unsigned char *pData = pVBuf->_pAddress;
  text_line.GotoLogicLine((int)(yPos / GetLineHeight() + 0.5));
  LineIterator line_iter(&text_line);
  do {
    line_iter.attach(&text_line);

    base_char_width = 0;

    do {
      if (base_char_width >= startPos.x)
        break;
      base_char_width += p->GetLineCharWidth(line_iter,false);
    } while (line_iter.step_next());

    if (pVBuf->_len > 0 && !fast_isenter(*(pData - 1))) {
      pVBuf->CheckValidLenAppend(1);
      memcpy(pData, "\n", 1);
      pData += 1;
    }

    if (!line_iter.is_go_end()) {
      do {
        float chw = p->GetLineCharWidth(line_iter,false);

        if (base_char_width + chw > endPos.x)
          break;

        pVBuf->CheckValidLenAppend(line_iter._ch_len);
        memcpy(pData, line_iter._cur_data, line_iter._ch_len);
        pData += line_iter._ch_len;

        base_char_width += chw;

      } while (line_iter.step_next());
    }

    yPos += GetLineHeight();
    if (yPos > endPos.y + GetLineHeight() * 0.5)
      break;
  } while (text_line.GoNextLogicLine());

  lineop._textParser.UseVirtualBuffer();
  buffer.SetBuffer(lineop._textParser._pTxt, lineop._textParser._len);
  return true;
}

void TextModel::GetLineMetadata(EditorRBTreeNode *x, int from, int to, EditorRBTreeDelta &delta)
{
  ZWASSERT(nullptr != x);
  delta.Reset();
  for (int i = from; i <= to && i < x->customData._itemcount; i++) {
    delta._lines += 1;
    delta._logicLines += x->customData._data[i].GetLogicLines();
    delta._byteOffset += x->customData._data[i].GetByteLen();
  }
}

void TextModel::UpdateLineMetadata(EditorRBTreeNode *x, const EditorRBTreeDelta &delta)
{
  ZWASSERT(x);
  _logicLines += delta._logicLines;
  _lines += delta._lines;
  UpdateTreeMetadata(x, delta);
}

bool TextModel::BackwardRestoreOneEditRecord()
{
  bool ret = _modifyRecords.BackwardRestoreOneRecord();
  if (ret)
  {
    IncModifyIndex();
    if (!_agentMode && DEFAULT_LANGUAGE != GetLanguage())
    {
      RequestHighlight();
    }
  }
  return ret;
}

bool TextModel::ForwardRestoreOneEditRecord()
{
  bool ret = _modifyRecords.ForwardRestoreOneRecord();
  if (ret)
  {
    IncModifyIndex();
    if (!_agentMode && DEFAULT_LANGUAGE != GetLanguage())
    {
      RequestHighlight();
    }
  }
  return ret;
}

void TextModel::AppendTextInNewLine(const unsigned char *data, int len, TextLine &appendline)
{
  ModifyGroup modifyGroup(this);
  TextModify textModify(this, &modifyGroup);

  textModify.AppendTextInNewLine(data, len, appendline);
}

void TextModel::AppendLines(int lines, bool blank)
{
  ModifyGroup modifyGroup(this);
  TextModify textModify(this, &modifyGroup);
  textModify.AppendLines(lines, blank);
}

void TextModel::DeleteLines(int from, int to)
{
    ModifyGroup modifyGroup(this);
    TextModify textModify(this, &modifyGroup);
    textModify.DeleteLines(from, to);
}

void TextModel::AppendLinesBeforeBegin(int lines, bool blank)
{
  ModifyGroup modifyGroup(this);
  TextModify textModify(this, &modifyGroup);
  textModify.AppendLinesBeforeBegin(lines, blank);
}

void TextModel::Reset()
{
  // Release the snapshot and the service cache before the mapping/pool it
  // references goes away (CloseDocument also waits for an in-flight parse).
  syntax::SyntaxService::Instance().CloseDocument(_guid);
  _snapshot.reset();
  // Derived models may cache pointers into the pool (the find highlight trie,
  // for example): let them drop those before the blocks are released.
  OnPoolReset();
  _lines      = 0;
  _logicLines = 0;
  _file.Close();
  _modifyRecords.Reset();
  EditorRBTree::Reset();
  _memPool.Reset();
  _highlightData.Clear();
  _highlightSettled = false;
}

void TextModel::AppendText(unsigned char *data, int len, int insertFlags)
{
  ModifyGroup modifyGroup(this);
  TextModify textModify(this, &modifyGroup);
  textModify.AppendText(data, len, insertFlags);
}

bool TextModel::Format()
{
    if (!CanFormat()) {
        return false;
    }

    PrettyBuffer buffer;
    if (!GetRegionText({0, 0}, {INT_MAX, GetLines() - 1}, false, false, buffer)) {
        return false;
    }

    std::string content((char *)buffer, buffer.Size());
    std::string formatted;
    if (!TextFormatter::Format(GetLanguage(), content, formatted)) {
        return false;
    }

    ModifyGroup group(this);
    TextModifyPara delPara;
    delPara.modifyType = TextModifyType_DeleteRegion;
    delPara.ptStartRowCol = { 0, 0 };
    delPara.ptEndRowCol = { INT_MAX, GetLines() - 1 };

    TextModify delOp(this, &group);
    if (delOp.ExecuteModify(delPara)) {
        TextModifyPara insPara;
        insPara.modifyType    = TextModifyType_Insert;
        insPara.ptStartRowCol = {0, 0};
        insPara.text          = formatted;

        TextModify insOp(this, &group);
        return insOp.ExecuteModify(insPara);
    }

    return false;
}

bool TextModel::CanFormat()
{
    return TextFormatter::CanFormat(GetLanguage());
}

bool TextModel::SaveToFile(const std::wstring &szPath, bool bForceSave)
{
  std::wstring savePath(szPath);
  if (savePath.empty() && _file.GetFilePath().length() > 0) {
    savePath = _file.GetFilePath();
  }

  if ((IsModified() || bForceSave) && savePath.length() > 0) {
    if (_file.SaveFile(savePath.c_str(), this)) {
      _modifyRecords.OnSaveToFile();
      return true;
    }
  }

  return false;
}

bool TextModel::SaveToFile(const std::wstring &szPath, bool bForceSave, int codePage, bool hasBom)
{
  if (FILE_ENCODE_NONE == codePage) {
    return SaveToFile(szPath, bForceSave);
  }

  // A failed write must not leave the document claiming an encoding it was not
  // saved in, otherwise the next Ctrl+S would write the wrong bytes.
  const FileInfo previous = _file.GetFileInfo();

  _file.SetCodepage(codePage);
  _file.SetHasBom(hasBom);
  if (SaveToFile(szPath, bForceSave)) {
    return true;
  }

  _file.SetCodepage(previous.codePage);
  _file.SetHasBom(previous.bHasBom);
  return false;
}

void TextModel::GetTextBuffer(PrettyBuffer &buffer)
{
  int pos     = 0;
  int lineLen = 0;

  buffer.Init(GetFileSize() + 1, FALSE);
  TextLine textline(this, 0, false);
  while (textline.IsValid()) {
    lineLen = textline.GetLength();
    memcpy(buffer.CharData() + pos, textline.Buffer(), lineLen);
    pos += lineLen;

    if (!textline.NextLine()) {
      break;
    }
  }
  buffer[pos] = '\0';
  buffer.SetSize(pos);
}

void TextModel::GetDocumentText(std::string& out)
{
  out.clear();
  const int size = GetFileSize();
  if (size > 0) out.reserve(static_cast<size_t>(size));

  TextLine textline(this, 0, false);
  while (textline.IsValid()) {
    out.append(reinterpret_cast<const char*>(textline.Buffer()),
               static_cast<size_t>(textline.GetLength()));
    if (!textline.NextLine()) {
      break;
    }
  }
}

void TextModel::BuildSnapshot()
{
  // Reuse the current snapshot when the document has not changed since it was
  // built (a language install completing, a repeated debounce fire, ...):
  // rebuilding it is O(lineCount).
  if (_snapshot != nullptr && _snapshot->Version() == _modifyIndex &&
      _snapshot->LineCount() == _lines) {
    return;
  }
  _snapshot.reset();
  if (_lines <= 0) {
    return;
  }

  auto snapshot = std::make_shared<TextSnapshot>(&_memPool);
  snapshot->Reserve(_lines + 1);

  TextLine line(this, 0, false);
  while (line.IsValid()) {
    // Mapping-backed lines are already shareable by offset; pool-backed lines are
    // promoted to a SharedLineText the first time and Retained (no copy) after.
    SharedLineText* shared = line.MakeShareable();
    if (shared != nullptr) {
      snapshot->AddLine(shared->Data(), line.GetLength(), shared);
    } else {
      snapshot->AddLine(line.Buffer(), line.GetLength(), nullptr);
    }
    if (!line.NextLine()) {
      break;
    }
  }

  snapshot->SetVersion(_modifyIndex);
  snapshot->Finish();
  _snapshot = std::move(snapshot);
}

bool TextModel::SaveToBuffer(PrettyBuffer &buffer)
{
  GetTextBuffer(buffer);
  _modifyRecords.OnSaveToFile();
  return true;
}

namespace {

// How long the highlight must stay settled before the bracket match is shown
// again after an edit. Consecutive parses reschedule this timer (debounce), so
// the highlight only appears once input has paused.
constexpr int kBracketMatchDelayMs = 1000;



// Maps a tree-sitter token class onto the editor's existing theme slots. Types
// share the keyword color because the theme has no dedicated type slot yet.
pretty_theme::ColorId TokenTypeToColorId(syntax::TokenType type) {
  using pretty_theme::ColorId;
  switch (type) {
  case syntax::TokenType::Keyword:            return ColorId::EditorKeyword;
  case syntax::TokenType::Function:           return ColorId::EditorFunctionDef;
  case syntax::TokenType::FunctionMethod:     return ColorId::EditorFunctionCall;
  case syntax::TokenType::Constructor:        return ColorId::EditorFunctionDec;
  case syntax::TokenType::Variable:
  case syntax::TokenType::VariableMember:
  case syntax::TokenType::VariableParameter:  return ColorId::EditorVariable;
  case syntax::TokenType::Type:
  case syntax::TokenType::TypeQualifier:      return ColorId::EditorType;
  case syntax::TokenType::Namespace:          return ColorId::EditorVariableKnown;
  case syntax::TokenType::Number:             return ColorId::EditorNumber;
  case syntax::TokenType::String:
  case syntax::TokenType::StringEscape:       return ColorId::EditorString;
  case syntax::TokenType::Comment:            return ColorId::EditorComment;
  case syntax::TokenType::Operator:           return ColorId::EditorOperator;
  case syntax::TokenType::Punctuation:        return ColorId::EditorPunctuation;
  case syntax::TokenType::Preprocessor:       return ColorId::EditorPreprocessor;
  case syntax::TokenType::Constant:           return ColorId::EditorConstant;
  case syntax::TokenType::Attribute:          return ColorId::EditorAttribute;
  default:                                    return ColorId::EditorFront;
  }
}

}  // namespace

void TextModel::RequestHighlight(const std::string& language) {
  if (_agentMode) return;

  const std::string lang = language.empty() ? GetLanguage() : language;
  if (!syntax::SyntaxService::IsLanguageSupported(lang)) {
    // Plain text (or an unknown language): drop any existing syntax data so the
    // document renders unhighlighted. The language is detected once at load
    // time, not here, so an explicit "Text" choice is never overridden.
    if (syntax::SyntaxService::Instance().IsDocumentOpen(_guid)) {
      syntax::SyntaxService::Instance().CloseDocument(_guid);
      _highlightData.Reset(GetLines());
      Redraw();
    }
    return;
  }

  auto weakPtr = GetWeakPtr();
  _highlightDebounceTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
      _highlightDebounceTask, 150, [this, weakPtr, lang]() {
        if (weakPtr.WasInvalidated()) return;
        _highlightDebounceTask = 0;
        if (!syntax::SyntaxService::Instance().Initialize()) return;

        const std::string normalized = syntax::SyntaxService::NormalizeLanguage(lang);
        if (normalized.empty()) return;

        // The grammar may not be installed yet (minimal install). Fetch it in the
        // background without any UI; RequestHighlight runs again once it lands.
        if (syntax::SyntaxService::Instance().GetLanguageStatus(normalized) !=
            syntax::SyntaxService::LanguageStatus::Ready) {
          // Point the service at the new language (this drops the previous
          // grammar's tree) and clear the cached runs, so the old grammar's
          // colors do not linger while the download runs.
          syntax::SyntaxService::Instance().OpenDocument(_guid, normalized);
          _highlightData.Reset(GetLines());
          Redraw();
          RequestBackgroundLanguageInstall(normalized);
          return;
        }

        // Build the read-only snapshot (shares the file mapping and any
        // SharedLineText with the live model, no text copy) and hand it to the
        // service, which parses it directly via TSInput.
        BuildSnapshot();

        const std::string guid = _guid;
        const uint64_t version = _modifyIndex;

        syntax::SyntaxService::Instance().OpenDocument(guid, normalized);
        auto weak = GetWeakPtr();
        std::shared_ptr<const syntax::TextSource> source = _snapshot;
        syntax::SyntaxService::Instance().ParseAsync(
            guid, std::move(source), version,
            [this, weak, guid, version](const std::string& docId, uint64_t) {
              if (docId != guid) return;
              const uint32_t lineCount =
                  syntax::SyntaxService::Instance().GetStats(guid).line_count;
              TaskManager::Singleton().PostUITask([this, weak, version, lineCount]() {
                if (weak.WasInvalidated()) return;
                if (_modifyIndex != version) return;
                // Hidden document: the per-line data was released (or is about to
                // be), so rebuilding it here would only waste memory and CPU. The
                // next foreground switch re-requests a parse.
                if (!_isForeground) return;
                _highlightData.Reset(static_cast<int>(lineCount));
                Redraw();

                // Let the highlight settle for a while before showing the bracket
                // match again, so it is never paired against a stale snapshot.
                TaskManager::Singleton().UpdateOrCreateDelayUITask(
                    _bracketMatchTask, kBracketMatchDelayMs, [this, weak, version]() {
                      if (weak.WasInvalidated()) return;
                      _bracketMatchTask = 0;
                      if (_modifyIndex != version) return;
                      _highlightSettled = true;
                      OnHighlightSettled();
                    });
              });
            });
      });
}

void TextModel::RequestBackgroundLanguageInstall(const std::string& normalized_language) {
  auto weakPtr = GetWeakPtr();
  TaskManager::Singleton().PostWorkerTask([this, weakPtr, normalized_language]() {
    std::string error;
    const bool ready = syntax::SyntaxService::Instance().Initialize() &&
                       syntax::SyntaxService::Instance().EnsureLanguageReady(normalized_language,
                                                                             &error);
    if (!ready) {
      return;  // silent; the manager applies a retry cooldown
    }
    TaskManager::Singleton().PostUITask([this, weakPtr, normalized_language]() {
      if (weakPtr.WasInvalidated()) return;
      RequestHighlight(normalized_language);
    });
  });
}

void TextModel::EnsureHighlightRange(int firstLine, int lastLine, int startChar, int endChar) {
  if (_agentMode) return;
  if (!syntax::SyntaxService::Instance().IsInitialized()) return;
  if (startChar > endChar) return;

  const int lineCount = _highlightData.LineCount();
  if (lineCount <= 0) return;
  if (firstLine < 0) firstLine = 0;
  if (lastLine >= lineCount) lastLine = lineCount - 1;
  if (firstLine > lastLine) return;

  // Query contiguous blocks of lines that still need data instead of one query
  // per line: a scroll step then costs one tree-sitter query per block, not one
  // per newly visible line.
  int blockStart = -1;
  for (int line = firstLine; line <= lastLine + 1; ++line) {
    const bool needed =
        line <= lastLine && !_highlightData.IsLineCovered(line, startChar, endChar);
    if (needed) {
      if (blockStart < 0) blockStart = line;
      continue;
    }
    if (blockStart >= 0) {
      ApplyHighlightBlock(blockStart, line - 1, startChar, endChar);
      blockStart = -1;
    }
  }
}

void TextModel::PrefetchHighlightRange(int firstLine, int lastLine, int maxChars) {
  if (_agentMode) return;
  if (!syntax::SyntaxService::Instance().IsInitialized()) return;
  // Do not mark lines as known while the document is not open yet (debounce or
  // plugin install pending); the draw loop retries cheaply and the parse callback
  // repaints once data is available.
  if (!syntax::SyntaxService::Instance().IsDocumentOpen(_guid)) return;
  if (maxChars <= 0) return;

  const int lineCount = _highlightData.LineCount();
  if (lineCount <= 0) return;
  if (firstLine < 0) firstLine = 0;
  if (lastLine >= lineCount) lastLine = lineCount - 1;
  if (firstLine > lastLine) return;

  int blockStart = -1;
  for (int line = firstLine; line <= lastLine + 1; ++line) {
    const bool needed = line <= lastLine && !_highlightData.IsLineKnown(line);
    if (needed) {
      if (blockStart < 0) blockStart = line;
      continue;
    }
    if (blockStart >= 0) {
      ApplyHighlightBlock(blockStart, line - 1, 0, maxChars);
      blockStart = -1;
    }
  }
}

void TextModel::ApplyHighlightBlock(int firstLine, int lastLine, int startChar, int endChar) {
  const std::vector<syntax::HighlightRun> runs =
      syntax::SyntaxService::Instance().GetHighlightRuns(
          _guid, static_cast<uint32_t>(firstLine), static_cast<uint32_t>(lastLine),
          static_cast<uint32_t>(startChar), static_cast<uint32_t>(endChar));
  const std::vector<syntax::FoldRegion> folds =
      syntax::SyntaxService::Instance().GetFoldRegions(
          _guid, static_cast<uint32_t>(firstLine), static_cast<uint32_t>(lastLine));
  for (const syntax::FoldRegion& fold : folds) {
    _highlightData.SetFold(static_cast<int>(fold.start_line), static_cast<int>(fold.end_line));
  }

  // Runs come back grouped by line in ascending order; distribute them so each
  // line is still cached (and later redraws stay free).
  std::vector<SyntaxHighlightRun> converted;
  size_t next = 0;
  for (int line = firstLine; line <= lastLine; ++line) {
    while (next < runs.size() && static_cast<int>(runs[next].line) < line) ++next;
    converted.clear();
    for (; next < runs.size() && static_cast<int>(runs[next].line) == line; ++next) {
      const pretty_theme::ColorId semColor = TokenTypeToColorId(runs[next].type);
      if (semColor == pretty_theme::ColorId::EditorFront) continue;
      converted.push_back(SyntaxHighlightRun{static_cast<int>(runs[next].start_char),
                                             static_cast<int>(runs[next].end_char), semColor});
    }
    _highlightData.SetLine(line, std::move(converted), startChar, endChar);
  }
}

} // namespace editor_model
