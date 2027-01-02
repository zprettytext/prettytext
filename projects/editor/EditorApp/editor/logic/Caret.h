#pragma  once

namespace editor_app {
  class  Caret
  {
  public:
    Caret() = delete;
    Caret(EditorView* pParentView);
    ~Caret();

    BOOL ShowCaretRelativeX(int len, BOOL bLogic, BOOL bWrapper, const UpdateCaretInfo& updateCaretInfo);
    bool IsInScreenRegion();
    bool HandleKey(context const& ctx, key_info k);
    BOOL ShowCaretRelativeY(int len, const UpdateCaretInfo& updateCaretInfo);
    void SetCaretScreenPos(point& ptScreen, const UpdateCaretInfo& updateCaretInfo);
    void MakeCaretPosValid();
    void SetCaretLineCol(const ZwPoint& ptLineCol, const UpdateCaretInfo& updateCaretInfo);
    void UpdateCaretDocPos(const UpdateCaretInfo& updateCaretInfo);
    void SetCaret(const ZwPoint& ptLineCol, const point& ptDoc, const UpdateCaretInfo& updateCaretInfo);
    void UpdateBracketMatch();
    void InvalidateBracketLines();
    void GetBracketMatchInfo(DrawItemInfo* fontItemInfo, int nLine, int startCol);
    void OnClick(const mouse_button& btn, LinePointInfo& linePointInfo);
    void OnFocus(bool hasFocus);
    void MakeVisable();
    void InvalidCaretLineRect();
    rect GetCaretLineRect();
    bool GetImeInputPos(context const& ctx, point& pos);
    void SetImeInputPos();
    void OnInsertText(const ZwPoint& p1, const ZwPoint& p2);
    void OnDeleteText(const ZwPoint& p1, const ZwPoint& p2);
    void OnIdle(int64_t idleCnt);
    void OnActive(bool active);
    void draw_caret(context const& ctx);
    void ShowCaret(bool show);
    void OS_SetCaretPos(BOOL bForceChange = FALSE, BOOL bUpdateStatusBar = TRUE);
    void UpdateStatusBar();
    void SetInsertMode(bool insertMode) { _insertMode = insertMode; }
  public:
    EditorView* _editView = nullptr;
    ZwStatus        _caretSatus;
    float           _upDownPos = 0;
    float           _caretWidth = 0;
    wchar_t         _curChar = 0;
    point           _ptDocPos;
    ZwPoint         _ptLineCol;
    int64_t         _lastBlurTicket = 0;
    ZwPoint         _ptBracketMatchStart;
    ZwPoint         _ptBracketMatchEnd;

    bool            _blurShow = false;
    bool            _show = false;
    bool            _inUpdown = false;
    bool            _inBracketMatch = false;
    bool            _insertMode = false;
  };
}