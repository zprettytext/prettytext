#include "stdafx.h"
#include "ModifyRecords.h"
#include "EditorModel/textbuffer/TextModel.h"
#include "TextModify.h"

namespace editor_model {

#define REC_ITEM_START_FLAG 0x76

ModifyRecords::ModifyRecords(TextModel *textTree) : _textTree(textTree)
{
  _recordList.SetMemPool(textTree->GetMemPool());
}

ModifyRecords::~ModifyRecords() {}

void ModifyRecords::OnSyncModifyRecordItem(p_record_item *rec,bool applyRecord, bool setWritePos)
{
  if (applyRecord)
  {
    ModifyGroup groupModify(_textTree);
    PreAddModifyRecord();
    PlaySingleRecord(rec, groupModify);
    AfterAddModifyRecord();
  }
  _recordList.AddToTail(rec);
  if (setWritePos)
  {
    _writePos = rec;
  }
}

void ModifyRecords::PreAddModifyRecord()
{
  if (_writePos) {
    p_record_item *p = _writePos;
    while (p) {
      p_record_item *del = p;
      p                  = _recordList.GetNextItem(p);
      _recordList.DelItem(del);
      if (_savePos == del) {
        _savePos = NULL;
      }
    }
  }
}

void ModifyRecords::AfterAddModifyRecord()
{
  _writePos = NULL;
  if (_savePos == NULL) {
    _savePos = _recordList.GetLastItem();
  }
}

BOOL ModifyRecords::AddModifyRecord(TextModify *pModifyInfo)
{
  ZWASSERT(pModifyInfo != NULL);
  if (pModifyInfo->_textParser._len == 0 || !_textTree->GetStatus().GetStatus(ZwModel_Attri_RecordModify)
      || pModifyInfo->_flags.GetStatus(LINE_OPERATE_PlayRecord)) {
    return FALSE;
  }
  p_record_item *p = nullptr;
  PreAddModifyRecord();

  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_INSERT)) {
    p = ConvertToInsertRecordItem(pModifyInfo);
  }
  else {
    p = ConvertToDeleteRecordItem(pModifyInfo);
  }

  if (_textTree->GetLanguage() != DEFAULT_LANGUAGE)
  {
    // Schedule a highlight reparse; the document text is materialized when the
    // debounced parse runs.
    _textTree->RequestHighlight();
  }
  
  _recordList.AddToTail(p);
  AfterAddModifyRecord();
  ChangeSaveStatus(FALSE);
  return TRUE;
}

p_record_item *ModifyRecords::ConvertToInsertRecordItem(TextModify *pModifyInfo)
{
  auto p = NewRecordItem(pModifyInfo->_textParser._len);

  p->trait      = RECITEM_TRAIT_INSERT;
  p->start_flag = REC_ITEM_START_FLAG;
  if (pModifyInfo->_groupLineModify->GetNewRecordFlag())
    p->trait |= RECITEM_TRAIT_NEW_REC;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_BEFORE_SELECT))
    p->trait |= RECITEM_TRAIT_BEFORE_SELECT;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_END_SELECT))
    p->trait |= RECITEM_TRAIT_END_SELECT;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_BEFORE_BEGIN))
    p->trait |= RECITEM_TRAIT_CARET_BEFORE_BEGIN;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_BEFORE_END))
    p->trait |= RECITEM_TRAIT_CARET_BEFORE_END;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_AFTER_BEGIN))
    p->trait |= RECITEM_TRAIT_CARET_AFTER_BEGIN;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_AFTER_END))
    p->trait |= RECITEM_TRAIT_CARET_AFTER_END;

#ifndef FINAL_RELEASE
  p->before_op_crc = pModifyInfo->_before_mod_crc;
  p->after_op_crc  = pModifyInfo->_textTree->GetAllTextCrc32();
  p->trait |= RECITEM_TRAIT_CHECK_CRC;
#endif
  p->start_line_col = pModifyInfo->_ptStartRowCol;
  p->end_line_col   = pModifyInfo->_ptEndRowCol;
  p->textLen        = pModifyInfo->_textParser._len;
  memcpy(p->data, pModifyInfo->_textParser._pTxt, pModifyInfo->_textParser._len);
  return p;
}

p_record_item *ModifyRecords::NewRecordItem(int textLen)
{
  return _recordList.NewItem((int)(textLen + sizeof(p_record_item)));
}

p_record_item *ModifyRecords::ConvertToDeleteRecordItem(TextModify *pModifyInfo)
{
  p_record_item *p = NewRecordItem(pModifyInfo->_textParser._len);
  p->trait         = RECITEM_TRAIT_DELETE;
  p->start_flag    = REC_ITEM_START_FLAG;
  if (pModifyInfo->_groupLineModify->GetNewRecordFlag())
    p->trait |= RECITEM_TRAIT_NEW_REC;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_BEFORE_SELECT))
    p->trait |= RECITEM_TRAIT_BEFORE_SELECT;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_END_SELECT))
    p->trait |= RECITEM_TRAIT_END_SELECT;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_BEFORE_BEGIN))
    p->trait |= RECITEM_TRAIT_CARET_BEFORE_BEGIN;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_BEFORE_END))
    p->trait |= RECITEM_TRAIT_CARET_BEFORE_END;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_AFTER_BEGIN))
    p->trait |= RECITEM_TRAIT_CARET_AFTER_BEGIN;
  if (pModifyInfo->_flags.GetStatus(LINE_OPERATE_CARET_AFTER_END))
    p->trait |= RECITEM_TRAIT_CARET_AFTER_END;

#ifndef FINAL_RELEASE
  p->before_op_crc = pModifyInfo->_before_mod_crc;
  p->after_op_crc  = pModifyInfo->_textTree->GetAllTextCrc32();
  p->trait |= RECITEM_TRAIT_CHECK_CRC;
#endif
  p->textLen        = pModifyInfo->_textParser._len;
  p->start_line_col = pModifyInfo->_ptStartRowCol;
  p->end_line_col   = pModifyInfo->_ptEndRowCol;
  memcpy(p->data, pModifyInfo->_textParser._pTxt, pModifyInfo->_textParser._len);
  return p;
}

// BOOL ModifyRecords::AddSelectRecord(const ZwPoint &startLineCol, const ZwPoint &endLineCol, bool
// bStartNewRecord, bool bColumnMode, int flags)
//{
//   BOOL bRet = FALSE;
//
//   p_record_item *p = _recordList.NewItem(sizeof(p_record_item));
//   if (p) {
//     PreAddModifyRecord();
//     p->trait = flags;
//     if (bColumnMode) {
//       p->trait |= RECITEM_TRAIT_SEL_COLMOD;
//     }
//     if (bStartNewRecord)
//       p->trait |= RECITEM_TRAIT_NEW_REC;
//     p->start_line_col = startLineCol;
//     p->end_line_col   = endLineCol;
//     p->textLen        = 0;
//     bRet              = TRUE;
//     _recordList.AddToTail(p);
//     AfterAddModifyRecord();
//     ChangeSaveStatus(FALSE);
//   }
//
//   return bRet;
// }

// BOOL ModifyRecords::AddCaretRecord(POINT &ptPoint, BOOL bStartNewRecord, int flags)
//{
//   BOOL bRet = FALSE;
//
//   p_record_item *p = _recordList.NewItem(sizeof(p_record_item));
//
//   if (p) {
//     PreAddModifyRecord();
//     p->trait = flags;
//     if (bStartNewRecord)
//       p->trait |= RECITEM_TRAIT_NEW_REC;
//     p->start_line_col = ptPoint;
//     bRet              = TRUE;
//     _writePos         = NULL;
//     _recordList.AddToTail(p);
//     AfterAddModifyRecord();
//     ChangeSaveStatus(FALSE);
//   }
//
//   return bRet;
// }

BOOL ModifyRecords::BackwardRestoreOneRecord()
{
  DEBUG_OUTPUT_POS

  if (!GoPrevRecord())
    return FALSE;

  p_record_item *p = _writePos;
  if (p == NULL)
    return FALSE;

  ModifyGroup groupModify(_textTree);
  while (p) {
    CancelSingleRecord(p, groupModify);
    if ((p->trait & RECITEM_TRAIT_NEW_REC)) {
      break;
    }

    if (!GoPrevRecord())
      break;
    p = _writePos;
  }

  ChangeSaveStatus(TRUE);
  return TRUE;
}

BOOL ModifyRecords::ForwardRestoreOneRecord()
{
  if (!_writePos || _recordList.Size() == 0)
    return FALSE;

  p_record_item *p = _writePos;
  ModifyGroup groupModify(_textTree);
  
  ZWASSERT(p->trait & RECITEM_TRAIT_NEW_REC);
  while (p) {
    PlaySingleRecord(p, groupModify);
    if (!GoNextRecord())
      break;
    p = _writePos;
    if (p->trait & RECITEM_TRAIT_NEW_REC)
      break;
  }
  ChangeSaveStatus(TRUE);
  return TRUE;
}

void ModifyRecords::CancelSingleRecord(p_record_item *p, ModifyGroup &group)
{
  TextModify lineop(_textTree, &group);
  if (p->trait & RECITEM_TRAIT_SELECT_POS_START) {
    _textTree->SetSelectRegion(p->start_line_col, p->end_line_col, p->trait & RECITEM_TRAIT_SEL_COLMOD);
  }
  else if (p->trait & RECITEM_TRAIT_SELECT_POS_END) {
  }
  else if (p->trait & RECITEM_TRAIT_CARET_POS_START) {
    _textTree->SetCaretPos(ZwPoint(p->start_line_col), true);
  }
  else if (p->trait & RECITEM_TRAIT_CARET_POS_END) {
  }
  else {
    _textTree->SetSelectRegion(ZwPoint(), ZwPoint(), false);
    lineop._textParser.Reset();
    p->GetText(&lineop._textParser._pTxt, &lineop._textParser._len);

    lineop._flags.SetStatus(LINE_OPERATE_PlayRecord);
    if (p->trait & RECITEM_TRAIT_BEFORE_SELECT)
      lineop._flags.SetStatus(LINE_OPERATE_END_SELECT);
    if (p->trait & RECITEM_TRAIT_CARET_BEFORE_BEGIN)
      lineop._flags.SetStatus(LINE_OPERATE_CARET_AFTER_BEGIN);
    if (p->trait & RECITEM_TRAIT_CARET_BEFORE_END)
      lineop._flags.SetStatus(LINE_OPERATE_CARET_AFTER_END);

    lineop._ptStartRowCol = p->start_line_col;
    lineop._ptEndRowCol   = p->end_line_col;

#ifndef FINAL_RELEASE
    if (p->trait & RECITEM_TRAIT_CHECK_CRC) {
      ZWASSERT(p->after_op_crc == _textTree->GetAllTextCrc32());
    }
#endif

    if (p->trait & RECITEM_TRAIT_DELETE) {
      lineop.InsertTextBlock();
    }
    else if (p->trait & RECITEM_TRAIT_INSERT) {
      lineop.DeleteTextBlock();
    }

#ifndef FINAL_RELEASE
    if (p->trait & RECITEM_TRAIT_CHECK_CRC) {
      ZWASSERT(p->before_op_crc == _textTree->GetAllTextCrc32());
    }
#endif
  }
}

void ModifyRecords::PlaySingleRecord(p_record_item *p, ModifyGroup &group)
{
  TextModify lineop(_textTree, &group);
  if (p->trait & RECITEM_TRAIT_SELECT_POS_END) {
    _textTree->SetSelectRegion(p->start_line_col, p->end_line_col, p->trait & RECITEM_TRAIT_SEL_COLMOD);
  }
  else if (p->trait & RECITEM_TRAIT_CARET_POS_END) {
    _textTree->SetCaretPos(ZwPoint(p->start_line_col), true);
  }
  else {
    _textTree->SetSelectRegion(ZwPoint(), ZwPoint(), false);
    p->GetText(&lineop._textParser._pTxt, &lineop._textParser._len);
    lineop._flags.SetStatus(LINE_OPERATE_PlayRecord);
    if (p->trait & RECITEM_TRAIT_END_SELECT)
      lineop._flags.SetStatus(LINE_OPERATE_END_SELECT);
    if (p->trait & RECITEM_TRAIT_CARET_AFTER_BEGIN)
      lineop._flags.SetStatus(LINE_OPERATE_CARET_AFTER_BEGIN);
    if (p->trait & RECITEM_TRAIT_CARET_AFTER_END)
      lineop._flags.SetStatus(LINE_OPERATE_CARET_AFTER_END);
    lineop._ptStartRowCol = p->start_line_col;
    lineop._ptEndRowCol   = p->end_line_col;
#ifndef FINAL_RELEASE
    if (p->trait & RECITEM_TRAIT_CHECK_CRC) {
      auto ddd = _textTree->GetAllTextCrc32();
      ZWASSERT(p->before_op_crc == ddd);
    }
#endif
    if (p->trait & RECITEM_TRAIT_DELETE) {
      lineop.DeleteTextBlock();
    }
    else {
      lineop.InsertTextBlock();
    }
#ifndef FINAL_RELEASE
    if (p->trait & RECITEM_TRAIT_CHECK_CRC) {
      ZWASSERT(p->after_op_crc == _textTree->GetAllTextCrc32());
    }
#endif
  }
}

void ModifyRecords::Reset()
{
  _writePos = nullptr;
  _savePos  = nullptr;
  _recordList.ResetWithMemPool();
}

BOOL ModifyRecords::GoPrevRecord()
{
  if (_recordList.Size() == 0) {
    return FALSE;
  }

  if (!_writePos) {
    _writePos = _recordList.GetLastItem();
    return TRUE;
  }
  else if (_writePos != _recordList.GetFirstItem()) {
    _writePos = _recordList.GetPrevItem(_writePos);
    return TRUE;
  }

  return FALSE;
}

BOOL ModifyRecords::GoNextRecord()
{
  if (_recordList.Size() == 0) {
    return FALSE;
  }

  if (_writePos) {
    _writePos = _recordList.GetNextItem(_writePos);
  }

  return _writePos != NULL;
}

void ModifyRecords::OnSaveToFile()
{
  _savePos = _writePos;
  _textTree->FileStatusChanged(FileStatus_SavedToFile);
  ChangeSaveStatus(FALSE);
}

void ModifyRecords::ChangeSaveStatus(BOOL bUseSeekList)
{
  // bool setModify = !(_savePos == _writePos);
  _textTree->FileStatusChanged(FileStatus_Modify);
}
} // namespace editor_model