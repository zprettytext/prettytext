#pragma once
#include "TreeBaseItem.h"
// DROPEFFECT_* for the drag and drop hooks of TreeViewClient.
#include <ObjIdl.h>
namespace element_ui {
  enum TREELISTVIEWSTATUS {
    TREELISTVIEW_STATUS_STARTTIMER = 1 << 1,
    TREELISTVIEW_STATUS_SINGLESEL = 1 << 2,
    TREELISTVIEW_STATUS_SHOWEDITBOX = 1 << 3,
    TREELISTVIEW_STATUS_LBDOWN = 1 << 4,
  };

  constexpr float kTreeItemIndent = 15.f;

  class TreeData;
  class TreeViewClient
  {
  public:
    virtual void OnNeedMoreData(TreeData*, bool isUp) {}
    virtual bool OnSetScrollInfo(int nRange, int nPos, bool isVertical) { return false; }
    virtual bool OnSetScrollPos(int nPos, bool isVertical) { return false; }
    virtual void OnContextMenu(TreeViewNotify& notifyItem) {}
    virtual bool OnItemMessage(TreeViewNotify& notifyItem) { return false; }
    virtual ZwReturn Notify(TreeViewNotifyType notifyType, TreeViewNotify& notifyItem) { return ZwReturn::ZwReturn_Fail; }
    virtual void DrawTreeItem(context const& ctx, const TreeViewNotify& notifyItem) {}
    // Region the client draws the item's caption into, in notifyItem._rc
    // coordinates. TreeView pops a full-text tooltip when it is clipped by the
    // visible region. Defaults to the whole row (no tooltip).
    virtual rect GetItemDrawRegion(const TreeViewNotify& notifyItem) { return notifyItem._rc; }
    // Tooltip text of a row (e.g. the node's full path). When empty, the caption is
    // used and only shown once it is clipped by the visible region.
    virtual std::string GetItemTooltip(TreeBaseItem* item) { return {}; }
    // Called after the view scrolled. Clients that anchor an overlay (e.g. an
    // in-place editor) to a row use it to follow the row.
    virtual void OnTreeScrolled() {}

    // --- File drag and drop ------------------------------------------------
    // Files/folders put on the drag data object when the selection is dragged out of the
    // tree (CF_HDROP, so Explorer and other apps copy or move them). Empty means the
    // current selection is not draggable.
    virtual std::vector<std::wstring> GetDragPaths() { return {}; }
    // Effects the drag source offers. A tree whose files are tracked remotely (and would be
    // restored by the next sync) offers DROPEFFECT_COPY only.
    virtual unsigned long GetDragEffects() { return DROPEFFECT_COPY | DROPEFFECT_MOVE; }
    // Called after the drag-and-drop operation ends. `effect` is 0 when the user dropped
    // nowhere (or pressed Escape); DROPEFFECT_MOVE means the target moved the files, so
    // the source rows are stale.
    virtual void OnDragFinished(unsigned long /*effect*/) {}
    // Folder that a file drop lands in, for `hitItem` being the row under the cursor.
    // Returning nullptr rejects the drop (no highlight, "no drop" cursor).
    virtual TreeBaseItem* GetDropTargetItem(TreeBaseItem* /*hitItem*/,
                                           const std::vector<std::wstring>& /*paths*/) {
      return nullptr;
    }
    // The drop happened: move or copy `paths` into `targetDirItem`'s folder. Returning
    // false leaves the drop unhandled so the shell-wide fallback can still run.
    virtual bool OnDropFiles(TreeBaseItem* /*targetDirItem*/,
                             const std::vector<std::wstring>& /*paths*/, bool /*move*/) {
      return false;
    }
    // Position-aware variants of the two drop hooks for trees that need the cursor
    // position (e.g. before/after an item). Default to the plain hooks.
    virtual TreeBaseItem* GetDropTargetItemAt(TreeBaseItem* hitItem,
                                              const std::vector<std::wstring>& paths,
                                              const rect& /*hitRect*/, const point& /*ptr*/) {
      return GetDropTargetItem(hitItem, paths);
    }
    virtual bool OnDropFilesAt(TreeBaseItem* targetDirItem,
                               const std::vector<std::wstring>& paths, bool move,
                               const rect& /*hitRect*/, const point& /*ptr*/) {
      return OnDropFiles(targetDirItem, paths, move);
    }
  };

  class ELEMENTUI_CLASS TreeView :public scroller_base, public ZwWeakPtr
  {
  protected:
    TreeData* _treeData = nullptr;
    float itemHeight_ = 20.f;
    float _docWidth  = 0.f;
    ZwStatus _status;
    int _curHitPos = -1;
    std::vector<TreeBaseItem*> _selItems;
    TreeBaseItem* _ppHoverItem = nullptr;
    TreeBaseItem* _pTooltipItem = nullptr;         // item whose full-text tooltip is shown
    TreeBaseItem* _pTooltipPendingItem = nullptr;  // item whose delayed tooltip is pending
    TreeBaseItem* _pEditItem = nullptr;
    TreeViewClient* _client = nullptr;
    TreeBaseItem* _dragItem   = nullptr;   // row pressed with the left button
    point         _dragStart  = {};        // its press position (drag threshold)
    bool          _dragActive = false;     // an OLE drag started from that press
    TreeBaseItem* _pDropItem  = nullptr;   // row highlighted as the drop target
    std::vector<std::wstring> _dropPaths;  // file list of the in-flight drop
  public:
    
      
    //overwrite element
    view_limits limits(context const& ctx) const override;
    void draw(context const& ctx) override;
    int mouse_interact() const override { return cycfi::elements::mouse_focus | cycfi::elements::mouse_click; }
    bool click(context const& ctx, mouse_button btn) override;
    // Starts an OLE drag of the selected files once the press moves past the system drag
    // threshold; the drop target (this tree, another app, Explorer) performs the copy.
    void drag(context const& ctx, mouse_button btn) override;
    // Participates in file drops: hit_test only returns an element whose event ability
    // includes event_drop.
    int get_event_ability() override;
    // Drag enter/over/leave plus the drop itself, dispatched by view from the window-level
    // OLE drop target.
    void notify(const event_para& ep, event_out_para& eop) override;
    bool scroll(context const& ctx, point dir, point p) override;
    //void drag(context const& ctx, mouse_button btn) override;
    //void GetLinePointInfo(const point& pos, LinePointInfo& linePointInfo);
    bool cursor(context const& ctx, point p, cursor_tracking  status, cursor_type& cursorType)  override;
    //void begin_focus(focus_request /*req*/)  override;
    //bool end_focus() override;
    std::any  get_cmd(get_cmd_id cmd) const override;
    point get_doc_range() override;
    bool key(context const& ctx, key_info k) override;
    //bool text(context const& ctx, text_info info) override;
    //bool get_ime_input_pos(context const& ctx, point& pos) override;

    point GetScrollPos();
   
    //LRESULT ProcessMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) override;

    void OnDpiChange();


    void set_region(const rect& val) override;

    //void OnPaint(HDC hdc, const ZwRect& invalidRegion) override;
    //void OnScrollView(int toPos,bool isVert) override;
    //void UpdateHScrollOnVScrollChange() override;
    //void ScrollViewToHorzPos(int nPos);
  public:
    friend class TreeData;
    TreeView(TreeViewClient* client);
    virtual ~TreeView();

    void SelectNeighborItem(context const& ctx,BOOL bNextItem);
    int GetClientWidth() { return 0; }
    int GetClientHeight() { return 0; }
    void CreateTreeView(HWND hWndParent, HINSTANCE hInstance);

    void SetLineColHeight();

    ZwReturn Notify(TreeViewNotifyType notifyType, TreeViewNotify& notifyItem);

    void NormalizeSelectItems();
    void DelSelectItem(TreeBaseItem* ppItem);
    BOOL MakeVisable(TreeBaseItem* ppItem);
    void OnInsertItem(TreeBaseItem* pItem) {};
    BOOL DoSelectItem(TreeViewNotify& notifyItem, BOOL clearOther);
    BOOL ClearSelectItem(BOOL redraw);
    void SetTreeData(TreeData* pTreeListData);
    void DoSelectItem(TreeBaseItem* ppItem, BOOL clearOther);
    void ExpandSelectItem(BOOL bExpand);
    TreeData* GetReferTree();
    TreeData* GetOriginTree();
    TreeData* GetDisplayTree() { return _treeData; }
    bool IsDisplayReferTree();
    //LRESULT OnVScroll(WPARAM wParam, LPARAM lParam);
    //LRESULT OnHScroll(WPARAM wParam, LPARAM lParam);
    void UpVertScrollBar(BOOL bRedraw);
    void UpHorzScrollBar(int docWidth);
    //void ScrollViewToPos(int nPos);
    //void ScrollPageDown();
    //void ScrollPageUp();
    void ScrollLineDown();
    void ScrollLineUp();
    float GetDocHeight() const;
    TreeBaseItem* GetFirstSelectItem();

    std::vector<TreeBaseItem*>& GetSelectItems() { return _selItems; }
    BOOL GetNoReferSelectItems(std::vector<TreeBaseItem*>& selItems);
    //void UpdateView(RECT *pRc, BOOL bUpScrolbar);
    void OnDeleteItem(TreeBaseItem* ppItem);
    int  GetEffectFlags(TreeBaseItem* pItem);
    float GetItemHeight() const { return itemHeight_; }
    void SetItemHeight(float val) { itemHeight_ = val; }
    void SetClient(TreeViewClient* client);
    std::vector<TreeBaseItem*>& GetSelItems() { return _selItems; }
    void Invalid();
    // Marks the cached document width dirty so the max is recomputed.
    void InvalidateDocWidth();
    // Invalidates one item's cached caption width (resolves refer items).
    void InvalidateItemWidth(TreeBaseItem* item);
    // Forces the O(n) document-width pass (caption measuring). Exposed so clients
    // can pre-compute or time it; the result is cached as usual.
    float MeasureDocWidth() { return GetDocWidth(); }
  private:
    int _checkScrollPos(BOOL bUp, int len);
    rect _contentRect();
    // Drag enter/over/leave/drop, dispatched from element::notify().
    void HandleDropEvent(const event_para& ep, event_out_para& eop);
    // Highlights `item` as the drop target (nullptr clears it) and repaints.
    void SetDropItem(TreeBaseItem* item);
    float GetDocWidth();
    float MeasureItemCaptionWidth(TreeBaseItem* item);
    void SyncFirstVisibleItem();
    int _getScrollableLines() const;
    bool _scrollHorzPixels(float pixels, context const& ctx);
    void _ensureItemHorzVisible(TreeBaseItem* item);
    // Keeps the selected row inside the viewport; ListView::MakeIndexVisible()
    // does the same for its rows. Horizontal offset is left to the user.
    void _ensureItemVertVisible(TreeBaseItem* item);
    // Schedules/updates the full-text tooltip for the hovered item. An empty `text`
    // (or a null item) hides it; `tipPos` anchors the tip.
    void UpdateItemTooltip(context const& ctx, TreeBaseItem* hoverItem, const std::string& text,
                           point tipPos);
  };
}