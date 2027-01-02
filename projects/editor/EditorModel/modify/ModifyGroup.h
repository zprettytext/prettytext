#pragma  once
#pragma warning(disable:4355)
namespace editor_model {
  class TextModel;
  class ModifyGroup:public AbstractObject
  {
  public:
    ModifyGroup(TextModel *textTree);
    ~ModifyGroup();
    void MakeCaretVisable() { _caretVisable = true; }
    bool GetNewRecordFlag(bool clearNewRecFlag = false);
    void OnEndModify(const ZwPoint& oldStartLineCol, const ZwPoint& oldEndLineCol,
      const ZwPoint& newStartLineCol, const ZwPoint& newEndLineCol, BOOL insert);
    TextModel* TextTree() { return _textTree; }
    void SetUpdateHScrollBar() { _updateHScrollBar = true; }
  public:
    int               _insertSize;
    ModifyGroupRange  _range;                 // changed range in pre-edit coordinates
    int               _modifyOpCount = 0;
    ZwPoint           _ptCaret;
    int               _LogicLinesBeforeMod;
    int               _LinesBeforeMod;
    int               _scrollLine;
    ZwStatus          _flags;
    TextModel*        _textTree = nullptr;
    bool              _newModifyRecordFlag;
    bool              _caretVisable = false;
    bool              _modify;
    bool              _updateHScrollBar = false;
  };
}