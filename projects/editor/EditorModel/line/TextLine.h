#pragma once
#include "BufferLine.h"
#include "editor\EditorModel\core\EditorRBTree.h"

enum GOLINE_FLAG {
  GOLINEFLAG_VISABLE         = 1 << 0,
  GOLINEFLAG_INIT_LINEBUFFER = 1 << 1,
  GOLINEFLAG_GetLogicLines   = 1 << 2,
};

namespace editor_model
{
class TextModel;
class SharedLineText;
class EDITOR_MODEL_EXPORT TextLine
{
public:
  friend class TextModel;
  friend class TextModify;
public:
  TextLine() = default;
  TextLine(TextModel *TextTree):_textTree(TextTree){}
  TextLine(TextModel *TextTree,int line, bool computerLogicLine):_textTree(TextTree)
  {
    GotoLine(line, computerLogicLine);
  }

  void Clear()
  {
    _currentNode = nullptr;
    _offset      = 0;
  }

  void SetStatus(int nStatus, BOOL set);
  void SetLogicLines(int lines);
  bool IsValid() { return _currentNode != nullptr; }
  void DeleteLine();
  bool Delete(int pos, int len);
  // Converts this line's owned text into an immutable, reference-counted
  // SharedLineText so it can be shared with a read-only version snapshot.
  // Mapping-backed lines return nullptr (they are already shareable by offset).
  SharedLineText* MakeShareable();
  p_line_wrap_info* GetWrapperInfo();
  bool GotoLine(int line, bool computerLogicLine = false);
  bool GotoLogicLine(int line);
  TextLineTrait* GetTextLineTait();
  bool IsEndWithEnter();
  void RegenHttplinkInfo();
  bool IsWrappered();
  bool IsCollapsed();
  bool CanCollapse();
  int  StrPos(int fromCol);
   int EnterLen();
  BufferLine*  ConvertToBufferLine();
  
 
  bool operator==(const TextLine& C) const { return C._currentNode == _currentNode && C._offset == _offset; }

  int  GetLogicLines();
  int  GetSubLines();

  int GetLineNumber();
  int GetLogicLine();
  bool IsCaretPosValid(TextLineTrait* pTait, int pos);
  int GetCharNumber();
  int GetLength();
  void SetLength(int len);
  p_line_wrap_info* GetHttpItem();
  p_line_gc_info* GetGcAttri();
  p_line_gc_info* CheckGetGcAttri(int count = 0);
  p_line_collapse_item* CheckGetCollapseItem(int tailBytes = 0);
  p_cache_docpos_info* CheckGetDocCachePosItem();
  p_cache_charpos_info* CheckGetCharCachePosItem();
  bool AppendText(const unsigned char* text, int len);
  bool Insert(const unsigned char* pBuffer, int pos, int len);
  bool SetText(const unsigned char *pBuffer, int len);
  bool IsBufLine() { return LineInfo().IsBufLine(); }
  bool IsVisiable() { return LineInfo().IsVisiable(); }
  bool IsComboPreLine() { return LineInfo().IsComboPreLine(); }
  bool NextLine();
  bool PreLine();

  int GetEnterLen();
  bool NextVisableLine();
  bool PreVisableLine();

  unsigned char *Buffer();
  unsigned char *RawBuffer();

  void SetVisiable(bool visiable);
  void SetSublines(int lines);
  bool Init(int len);
  bool GetStatus(int nStatus);
  bool Init(unsigned char *buf, int len);
  int GetText(int fromCol, int toCol, unsigned char *pText);
  int DeleteText(int fromCol, int toCol);
  NormalLine &LineInfo()
  {
    ZWASSERT(IsValid());
    return _currentNode->customData._data[_offset];
  }
  void DeleteWrapperInfo();
  void DeleteLongLinePosCache();
  TextModel* TextTree() { return _textTree; }
  void SetTextTree(TextModel* TextTree) { _textTree = TextTree; }
  bool InsertLinesAfterNoSkipBlock(int count);
  int GetCharCount();
  bool ReserveSpace(int len, bool copyOld);
  TextLineTrait* GetLineTrait();
  int GetLengthExcludeEnter();
  p_line_collapse_item* GetCollapseInfo();
  bool DeleteCommonExLineItem(int nType);
  void GetLastLine();
  void GetFirstLine();
private:
  void FreeLineMemory();
  void GetBufferLine(BufferLine &bufferLine);
  BufferLine* GetBufferLineRef();
protected:
  int _line                      = -1;
  int _logicLine                 = -1;
  int _offset                    = 0;
  EditorRBTreeNode *_currentNode = nullptr;
  TextModel *_textTree       = nullptr;
};
} // namespace editor_model