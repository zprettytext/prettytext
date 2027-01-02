#pragma once
#include "NormalLine.h"

namespace editor_model
{
class SharedLineText;

class EDITOR_MODEL_EXPORT BufferLine
{
public:
  NormalLine *_head     = nullptr;
  int _len              = 0; // buffer len
  unsigned char *_data  = nullptr;
  // When set, the text bytes are owned by this immutable, reference-counted
  // object and _data points at SharedLineText::MutableRawBase(); _len mirrors
  // SharedLineText::Length(). Used to share a line with a read-only snapshot.
  SharedLineText *_shared = nullptr;
  p_ex_line_item *_p_ex_items = nullptr;

public:
  BufferLine() = default;
  BufferLine(NormalLine *head)
  {
    _head       = head;
  }
  int GetSubLineCount();
  void Init();
  void FreeLineMem(TextLineTrait *pTait);
  void DeInit(TextLineTrait *pTait);
  int  get_max_buf_len(TextLineTrait *pTait);
  void Reset(TextLineTrait *pTait);
  void SyncSharedLength();
  // Clones the shared text when it is referenced by more than one owner, so the
  // caller can mutate. Returns false only on allocation failure.
  bool EnsureUnique(TextLineTrait *pTait);
  void AddExLineItem(p_ex_line_item *p, int nType);
  p_ex_line_item *CheckGetExLineItem(TextLineTrait *pTait, int nType, int extraBytes = 0);
  p_ex_line_item *FindExLineItem(int nType);
  void *FindExLineItemGen(int nType);
  int  GetLogicCharCount(TextLineTrait *pTait);
  bool CheckTabChar(TextLineTrait *pTait);
  bool IsValidLine(TextLineTrait* pTait);
  bool Insert(TextLineTrait* pTait, const unsigned char* pBuffer, int pos, int len);
  bool Delete(TextLineTrait *pTait, int pos, int len);
  bool BufferAppend(TextLineTrait *pTait, unsigned char *pBuffer, int len);
  
  unsigned char *Buffer(TextLineTrait *pTait)
  {
    return (unsigned char *)((char *)_data + pTait->_len_head_pad);
  }

  int RawDataLen(TextLineTrait *pTait) { return pTait->_len_head_pad + _len; }
  unsigned char *RawBuffer() { return (unsigned char *)((char *)_data); }
  unsigned char GetData(TextLineTrait *pTait, int pos)
  {
    unsigned char *data_start = Buffer(pTait);
    return data_start[pos];
  }

  void __cdecl Format(TextLineTrait *pTait, unsigned char *pszFormat, ...);
  bool ReserveLength(TextLineTrait *pTait, int len, bool copyOld = TRUE);


  int GetCharNumber() { return utf8_ch_number(_data, _len); }
  int GetEnterLen(TextLineTrait* pTait);
  unsigned char* GoToPos(TextLineTrait* pTait, int pos, int* real_pos = NULL);

  wchar_t GetChar(TextLineTrait* pTait, int pos);
  bool IsWrappered();
  bool IsCollapsed();

  p_line_collapse_item *CheckGetCollapseItem(TextLineTrait *pTait, int tailBytes = 0);
  p_cache_docpos_info* CheckGetDocCachePosItem(TextLineTrait* pTait);
  p_cache_charpos_info* CheckGetCharCachePosItem(TextLineTrait* pTait);
  p_line_gc_info* CheckGetGcAttri(TextLineTrait* pTait, int count);
  p_line_collapse_item* GetCollapseInfo();
  p_line_wrap_info *GetWrapperInfo();

  bool DeleteCommonExLineItem(TextLineTrait* pTait, int nType);
  bool DeleteCommonExLineItem(TextLineTrait *pTait, p_ex_line_item *pItem);
  void DeleteExLineItem(TextLineTrait *pTait, int nType);
  int  get_wrapper_logic_line_by_chpos(int ch_pos);
  int  GetCharNumber(TextLineTrait *pTait);
  unsigned GetCharacterLengthExcludeEnter(TextLineTrait *pTait);
  bool IsNullLine(TextLineTrait *pTait);
  int  EnterLen(TextLineTrait *pTait);
  bool IsEndWithEnter(TextLineTrait *pTait);
  bool DeleteChar(TextLineTrait *pTait, int pos, int char_count);
};
} // namespace editor_model