#pragma once
#include "ListData.h"
namespace element_ui {
  class ListViewClient
  {
  public:
    virtual void DrawListItem(context const& ctx, int column,rect rc,const ListItemBase* item) {}
    virtual std::string GetToottipText(int column, const ListItemBase* item) { return {}; }
    virtual void OnNotify(const event_para&p, ListItemBase* item) {}
    virtual int CompareItem(int column, const ListItemBase* item1, const ListItemBase* item2) { return 0; }

    // --- Virtual row mode -------------------------------------------------
    // When GetRowCount() returns >= 0 the list reads rows by index from the
    // client instead of using materialized ListData item objects. Only visible
    // rows are ever requested, so the owner can expose millions of results
    // without holding one object per row.
    virtual int  GetRowCount() { return -1; }
    virtual void DrawListRow(context const& /*ctx*/, int /*column*/, rect /*rc*/, int /*row*/) {}
    virtual std::string GetRowTooltip(int /*column*/, int /*row*/) { return {}; }
    virtual void OnRowNotify(const event_para& /*p*/, int /*row*/) {}
    virtual int  CompareRow(int /*column*/, int /*row1*/, int /*row2*/) { return 0; }
    // Fired after the selected row set changed (mouse, keyboard or programmatic).
    virtual void OnSelectionChanged() {}
    // Keyboard hook, called for every key press/repeat while the list has focus, before the
    // list handles it. Return true when the key was consumed (e.g. Shift+Delete).
    virtual bool OnKey(const key_info& /*k*/) { return false; }
    // Fired when a mouse button is released, i.e. a scrollbar drag has ended. Lets
    // the owner fetch the page the viewport landed on without waiting for a timer.
    virtual void OnScrollEnd() {}
    // Files/folders to put on the drag-and-drop data object when the selection is dragged
    // out of the list (CF_HDROP, so Explorer and the desktop copy or move them). Empty
    // means the current selection is not draggable.
    virtual std::vector<std::wstring> GetDragPaths() { return {}; }
    // Called after the drag-and-drop operation ends. `effect` is 0 when the user dropped
    // nowhere (or pressed Escape); DROPEFFECT_MOVE means the target moved the files, so
    // the source list should re-read the folder.
    virtual void OnDragFinished(unsigned long /*effect*/) {}

    // --- File drops --------------------------------------------------------
    // Where a file drop would land: `accepted` says whether the drop is allowed at all,
    // `row` is the row to highlight (-1 = the list background). A client may accept a drop
    // on the background (e.g. the folder the list is showing) without highlighting a row.
    struct DropTarget {
      bool accepted = false;
      int  row      = -1;
    };
    virtual DropTarget GetDropTarget(int /*hitRow*/, const std::vector<std::wstring>& /*paths*/) {
      return {};
    }
    // The drop happened: move or copy `paths` into whatever `row` stands for (-1 = the
    // background). Returning false leaves the drop unhandled for the window fallback.
    virtual bool OnDropFiles(int /*row*/, const std::vector<std::wstring>& /*paths*/,
                             bool /*move*/) {
      return false;
    }
  };

  class ELEMENTUI_CLASS ListView:public scroller_base, public ZwWeakPtr
  {
  protected:
    ListData* _listData = nullptr;
    float _itemHeight = 20.f;
    int _curHitPos = -1;
    std::vector<int> _selItems;   // selected rows, kept sorted ascending
    int _selAnchor = -1;          // anchor row of a Shift range (fixed end)
    int _selCursor = -1;          // focus row of a Shift range (moving end)
    int _rowCountSeen = -1;       // row count of the last selection sync
    int _hoverIndex = -1;
    int   _dragRow    = -1;        // row pressed with the left button, -1 when none
    point _dragStart  = {};        // its press position (drag threshold)
    bool  _dragActive = false;     // an OLE drag started from that press
    int   _pDropRow   = -1;        // row highlighted as the drop target
    std::vector<std::wstring> _dropPaths;  // file list of the in-flight drop
    const ListItemBase* _pTooltipItem = nullptr;         // cell whose tooltip is shown
    int _tooltipRow = -1;                                // its row (virtual or materialized)
    int _tooltipColumn = -1;                             // column of the shown tooltip
    const ListItemBase* _pTooltipPendingItem = nullptr;  // cell whose delayed tooltip is pending
    int _tooltipPendingRow = -1;                         // row of the pending tooltip
    int _tooltipPendingColumn = -1;                      // column of the pending tooltip
  public:
    //overwrite element
    view_limits limits(context const& ctx) const override;

    void draw(context const& ctx) override;
    int mouse_interact() const override;
    bool click(context const& ctx, mouse_button btn) override;
    // Starts an OLE drag of the selected files once the press moves past the system
    // drag threshold; the drop target (desktop, Explorer, ...) performs the copy.
    void drag(context const& ctx, mouse_button btn) override;
    // Participates in file drops: hit_test only returns an element whose event ability
    // includes event_drop.
    int  get_event_ability() override;
    void notify(const event_para& ep, event_out_para& eop) override;
    //void GetLinePointInfo(const point& pos, LinePointInfo& linePointInfo);
    bool cursor(context const& ctx, point p, cursor_tracking  status, cursor_type& cursorType)  override;
    //void begin_focus(focus_request /*req*/)  override;
    //bool end_focus() override;
    std::any  get_cmd(get_cmd_id cmd) const override;
    point get_doc_range() override;
    void set_region(const rect& val) override;
    bool key(context const& ctx, key_info k) override;
    //bool text(context const& ctx, text_info info) override;
    //bool get_ime_input_pos(context const& ctx, point& pos) override;
    //void OnPaint(HDC hdc, const ZwRect& invalidRegion) override;
    //void OnScrollView(int toPos,bool isVert) override;
    //void UpdateHScrollOnVScrollChange() override;
    //void ScrollViewToHorzPos(int nPos);
    void SetListData(ListData* treeData) { _listData = treeData; }
    void SetListViewClient(ListViewClient* clent) { _client = clent; }
    // True when rows come from the client (GetRowCount) instead of ListData.
    bool IsVirtualMode() const { return _client != nullptr && _client->GetRowCount() >= 0; }
    // Number of rows to scroll over (virtual or ListData backed).
    int  RowCount() const;
    void InitView(element& parent,bool showHeader = true);
    
  public:
    ListView(ListData* listData);
    virtual ~ListView();
    bool GetItemRect(int index, rect& rc);
    int  GetItemIndex(const point& p);
    void SetLineColHeight();
    float GetScrollRange() const;
    float GetItemHeight() const { return _itemHeight; }
    void SetItemHeight(float val) { _itemHeight = val; }
    void ClearSelection();
    void SetSelection(int index);
    int GetSelection() const;
    // All selected row indexes, ascending (Ctrl/Shift multi-selection).
    const std::vector<int>& GetSelections() const { return _selItems; }
    // Selects rows [first, last] inclusive; `add` keeps the current selection.
    void SelectRange(int first, int last, bool add = false);
    // Re-syncs the selection, hover and tooltip rows after rows were removed
    // from the data source; `first`/`count` describe the removed contiguous block
    // (old row indexes). Removed rows leave the selection, later rows shift down.
    void OnRowsRemoved(int first, int count);
    // Same as above for non-contiguous removals (any order, duplicates allowed).
    void OnRowsRemoved(const std::vector<int>& removedRows);
    // Re-syncs the selection, hover and tooltip rows after `count` rows were
    // inserted at `first`: rows at/after `first` (and the hovered row) shift down.
    void OnRowsInserted(int first, int count);
    void MakeSelectionVisible();
    void MakeIndexVisible(int index);
    ListViewClient* _client = nullptr;
  private:
    void ApplyRangeSelection(int anchor, int cursor, bool add);
    // Drag enter/over/leave/drop, dispatched from element::notify().
    void HandleDropEvent(const event_para& ep, event_out_para& eop);
    // Highlights `row` as the drop target (-1 clears it) and repaints.
    void SetDropRow(int row);
    void ApplyRemovedRows(const std::vector<int>& removedRows);
    // Keeps the selection coherent when the row count changed (rows were
    // deleted): drops stale indexes and keeps a neighbor selected.
    void SyncSelectionState();
    void SortSelection();
    void RefreshRows(context const& ctx, const std::vector<int>& rows);
    // Hides the visible tooltip and cancels the pending one.
    void HideItemTooltip();
    // Schedules/updates the tooltip of the hovered cell. A negative row hides it;
    // virtual rows are addressed by `row` (materialized ones by `hoverItem` too).
    void UpdateItemTooltip(context const& ctx, const ListItemBase* hoverItem, int row, int column,
                           point tipPos);
  };
  class ELEMENTUI_CLASS ListViewCombo :public v_layout
  {

  };
}
