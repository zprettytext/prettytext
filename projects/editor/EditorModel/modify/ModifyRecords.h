#pragma  once
#include "editor/EditorModel/common/Range.h"

namespace editor_model {
  enum REC_ITEM_TRAIT
  {
    RECITEM_TRAIT_NEW_REC = 1 << 0,
    RECITEM_TRAIT_DATA = 1 << 1,
    RECITEM_TRAIT_INSERT = 1 << 2,
    RECITEM_TRAIT_DELETE = 1 << 3,
    RECITEM_TRAIT_BEFORE_SELECT = 1 << 6,
    RECITEM_TRAIT_END_SELECT = 1 << 7,
    RECITEM_TRAIT_SELECT_POS_START = 1 << 8,
    RECITEM_TRAIT_SELECT_POS_END = 1 << 9,

    RECITEM_TRAIT_CARET_BEFORE_BEGIN = 1 << 10,
    RECITEM_TRAIT_CARET_BEFORE_END = 1 << 11,
    RECITEM_TRAIT_CARET_AFTER_BEGIN = 1 << 12,
    RECITEM_TRAIT_CARET_AFTER_END = 1 << 13,

    RECITEM_TRAIT_CARET_POS_START = 1 << 14,
    RECITEM_TRAIT_CARET_POS_END = 1 << 15,
    RECITEM_TRAIT_SEL_COLMOD = 1 << 16,
    RECITEM_TRAIT_CHECK_CRC = 1 << 17,
  };

#pragma pack(1) 
  typedef struct  tag_p_record_item {
    unsigned char        start_flag;
    unsigned int         trait : 24;
    POINT                start_line_col;
    POINT                end_line_col;
#ifndef FINAL_RELEASE
    unsigned             before_op_crc;
    unsigned             after_op_crc;
#endif
    int                  textLen;
    unsigned char        data[0];
    void GetText(const unsigned char** pData, int* len)
    {
      *pData = data;
      *len = textLen;
    }
  } p_record_item;
#pragma pack()

  class TextModify;
  class TextModel;
  class ModifyRecords
  {
  public:
    ModifyRecords(TextModel *textTree);
    ~ModifyRecords();
    void OnSyncModifyRecordItem(p_record_item* rec,bool applyRecord, bool setWritePos);
    p_record_item* NewRecordItem(int textLen);
    p_record_item* ConvertToInsertRecordItem(TextModify* pModifyInfo);
    p_record_item* ConvertToDeleteRecordItem(TextModify* pModifyInfo);
    //BOOL AddSelectRecord(const ZwPoint& startLineCol, const ZwPoint& endLineCol, bool bStartNewRecord, bool bColumnMode, int flags);
    //BOOL AddCaretRecord(POINT& ptPoint, BOOL bStartNewRecord, int flags);

    BOOL BackwardRestoreOneRecord();
    BOOL ForwardRestoreOneRecord();
    void CancelSingleRecord(p_record_item* p, ModifyGroup& group);
    void PlaySingleRecord(p_record_item* p, ModifyGroup& group);
    void Reset();
    void OnSaveToFile();
    void ChangeSaveStatus(BOOL bUseSeekList);
    BOOL AddModifyRecord(TextModify* pModifyInfo);
    BOOL GoPrevRecord();
    BOOL GoNextRecord();
    bool IsModified() { return _writePos != _savePos; }

    void PreAddModifyRecord();
    void AfterAddModifyRecord();
    p_record_item* _writePos = nullptr; //_gotoPos point record is not apply
    p_record_item* _savePos = nullptr;  //_savePos point record is not apply
    ZwItemListVirtualMem<p_record_item> _recordList;
    TextModel* _textTree = nullptr;
  };
}