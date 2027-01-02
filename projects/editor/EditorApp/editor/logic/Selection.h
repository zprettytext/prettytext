#pragma  once

#include <functional>

namespace editor_app {
  class Selection
  {
  public:
    Selection(EditorView* pParentView);

    void    OnLButtonUp(const mouse_button& btn, LinePointInfo& linePointInfo);
    void    OnClick(const mouse_button& btn, LinePointInfo& linePointInfo);
    void    ChooseSelectModByCtrlKey();
    LRESULT OnTimer(WPARAM wParam, LPARAM lParam);
    void    OnLButtonDoubleClick(const point& pos, LinePointInfo& linePointInfo);
    void    OnDrag(const point& pos, LinePointInfo& linePointInfo);
    void    OnCursor(const point& pos, LinePointInfo& linePointInfo, cursor_type& cursorType);
    bool    HandleKey(context const& ctx, key_info k);
    LRESULT OnRButtonDown(WPARAM wParam, LPARAM lParam);


    void    OnLeftButtonDown(const point& pos, LinePointInfo& linePointInfo);
    void    GetSelectInfo(DrawItemInfo* fontItemInfo, int nLine, int nCloumn, int chNumber);
    // Marks the draw items covered by the Alt (block/column) selection. In
    // column mode the selection stores document pixels: lineStartDocX is the
    // document x of the first draw item and lineDocY the document y of the line.
    void    GetSelectInfoInColumnMode(DrawItemInfo* fontItemInfo, int chNumber,
                                      double lineStartDocX, double lineDocY, double lineHeight);
    bool    DeleteSelectedText(editor_model::AbstractObject* modifyContext, DWORD dwFlags = LINE_OPERATE_BEFORE_SELECT | LINE_OPERATE_CARET_AFTER_BEGIN | LINE_OPERATE_CARET_BEFORE_END);
    // Replace the selection with `left + selection + right` as ONE undo step
    // and select the inserted text. False when there is no selection. Used for
    // inline markup (bold/italic/...) from the markdown editing toolbar.
    bool    SurroundSelectRegion(const std::string& left, const std::string& right);
    void    SetSingleLineSelecteRegion(POINT& p1, int len, BOOL setCaret, BOOL makeVisable = TRUE);
    BOOL    SelectAll(BOOL bRedraw = TRUE);
    // notify=false for a programmatic set that must not re-enter the
    // selection-changed callback (e.g. the preview driving the source).
    void    SetSelRegion(POINT p1, POINT p2, bool notify = true);
    BOOL    HasSelectRegion();
    int     GetSingleLineSelLength();
    BOOL    InSelect() { return _selSatus.GetStatus(ZWSELECT_SATAUS_PROCESSING); }
    void    CancelSelRegion(bool notify = true);
    // Shift the whole select region by lineDelta model rows and cancel it when it
    // falls completely outside the document. Used when leading rows are removed
    // (console clear screen) so the region keeps pointing at the same text.
    void    OffsetSelectRegion(int lineDelta, bool notify = true);
    BOOL    InSelectRegion(const ZwPoint& ptLineCol, const point& ptDoc);
    void    InitSingelLineSearch();
    void    SwitchColumnMode();
    LRESULT OnSetSelStart();
    bool    GetSelectText(PrettyBuffer& buffer);
    void    ReDrawSelRegion();
    bool    IsSingleLineSel();
    bool    IsInSelectRegion(int line);
    bool    GetSelectRegion(ZwPoint& startPos, ZwPoint& endPos);
    bool    IsColummnMode() { return _selSatus.GetStatus(ZWSELECT_SATAUS_COLUMN_MOD); }
    void    SetSelectionChangedCallback(std::function<void()> fn) { _onSelectionChanged = std::move(fn); }
  public:
    EditorView* _editView;

    //in normal mod,use line col,in column mode use px
    ZwPoint      _ptLBDown;      //first mouse click for select start
    ZwPoint      _ptLastLBDown;  //last  mouse click for select
    ZwPoint      _ptStartColRow;
    ZwPoint      _ptEndColRow;

    ZwStatus      _selSatus;
    int64_t       _dwLButtondownMouseinTime;
    unsigned      _mouse_move_speed_counter;
  private:
    void NotifySelectionChanged();
    void _setSelRegion(POINT p1, POINT p2, BOOL bRedraw = TRUE);
    void InvalidateColumnSelRegion(POINT start, POINT end);
    void DeleteColumnSelectRegion(editor_model::AbstractObject* modifyContext, DWORD dwFlags);
    std::function<void()> _onSelectionChanged;
  };
}