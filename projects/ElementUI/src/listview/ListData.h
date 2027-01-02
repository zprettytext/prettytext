#pragma  once
#include <map>
#include <string>

#include "PrettyUtils\base\algorithm\ZwIndexDoubleList.h"
#include "PrettyUtils\base\algorithm\ZwNolockCounter.h"


namespace element_ui {
  enum class SortState {
      None,
      Asc,
      Desc
  };

  typedef struct _tagListHeaderItem {
    float         width;
    std::string   name;
    bool          isPercent;
    float         maxWidth = 0;
    float         calculatedWidth = 0.f;
    SortState     sortState = SortState::None;
    // A hidden column keeps its index (and sort state) but takes no width and is
    // skipped when drawing/hit-testing. Callers must recalculate widths after
    // changing it.
    bool          visible = true;
    // Stable identity for layout save/restore and for row renderers that must keep
    // working when columns are added/removed (the name is localized).
    std::string   key;
  } ListHeaderItem;
  class ListView;
  class ListItemBase {};

  class ELEMENTUI_CLASS ListData
  {
  public:
    ListData():_orderFileList(100 * 10000)
    {
      _orderFileList._binder_compare_fn.bindfun(this, &ListData::cbListOrder);
    }
    virtual ~ListData() {}

    void Reset()
    {
      _orderFileList.reset(-1);
      for(auto &item : _heads) {
          item.sortState = SortState::None; 
      }
    }

    void AddItem(ListItemBase* pItem,int len)
    {
      _orderFileList.InsertItem(pItem,len);
    }

    // Inserts a row at a position instead of appending it. Keeps the attached ListView in
    // sync (selection/hover rows shift down) and does not touch the header sort states.
    void InsertItemAt(int index, ListItemBase* pItem, int len);

    // Deletes one row from the list. Keeps the attached ListView in sync: the row
    // leaves its selection, later selected rows shift down and its hover is moved
    // to the same item (or dropped when the hovered row itself is deleted).
    void DeleteItem(int index);

    int GetHitColumn(const point& p,const rect& rc,float &columnStart) const;
    void CalculateColumnWidths(float totalWidth);
    const std::vector<ListHeaderItem> &GetHeads() const { return _heads; }
    // Mutable access for interactive column resizing (ListHeaderView).
    std::vector<ListHeaderItem>& Heads() { return _heads; }
    void SetHeads(const std::vector<ListHeaderItem>& val) { _heads = val; }

    // Dynamic columns. AddColumn() clamps `index` to [0, size] (-1 = append) and
    // returns the inserted index. Add/Remove do not recalculate widths: call
    // CalculateColumnWidths() (or let the ListView relayout) afterwards.
    int  FindColumn(const std::string& key) const;
    int  AddColumn(const ListHeaderItem& item, int index = -1);
    bool RemoveColumn(int index);
    bool RemoveColumn(const std::string& key);

    // Header width layouts kept in memory, keyed by a caller-chosen name. Only
    // widths are stored, matched by ListHeaderItem::key (falling back to the
    // localized name), so a layout can be restored even if the column order or
    // column set changed. Nothing is persisted across process restarts.
    void SaveHeaderLayout(const std::string& name);
    bool RestoreHeaderLayout(const std::string& name);

    // Drops the divider right of the last visible column. The rows and the header normally
    // draw one after every column, which puts a line exactly on the list's right edge - it
    // reads as a stray pixel when something else (a preview pane splitter) starts there.
    void SetHideEdgeDivider(bool hide) { _hideEdgeDivider = hide; }
    bool HideEdgeDivider() const { return _hideEdgeDivider; }
    void SetListView(ListView *listView) { _listView = listView; }
    ListView* GetListView() const { return _listView; }
    ZwIndexDoubleList<ListItemBase>& GetItemList() { return _orderFileList; }
    int GetItemCount() { return _orderFileList._size; }
    virtual void SortItemByIndex(int index, SortState state);
    int cbListOrder(int nType, ListItemBase* p1, ListItemBase* p2); // Added
  private:
    struct HeaderLayoutColumn {
      std::string key;
      float       width = 0.f;
      bool        isPercent = true;
      float       maxWidth = 0.f;
    };
    static std::string ColumnKey(const ListHeaderItem& item) {
      return item.key.empty() ? item.name : item.key;
    }

    ZwIndexDoubleList<ListItemBase>  _orderFileList;
    std::vector<ListHeaderItem>      _heads;
    bool                             _hideEdgeDivider = false;
    std::map<std::string, std::vector<HeaderLayoutColumn>> _headerLayouts;
    ListView *_listView = nullptr;
  };
}
