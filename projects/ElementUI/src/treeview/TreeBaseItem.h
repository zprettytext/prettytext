#pragma once
namespace element_ui {

#define TREELIST_INDEX_SKIP 8
  enum TreeViewNotifyType
  {
    TreeViewNotifyType_LButtonDown,
    TreeViewNotifyType_LButtonDoubleClick,
    TreeViewNotifyType_RButtonDown,
    TreeViewNotifyType_GetItemText,
    TreeViewNotifyType_SetitemText,
    TreeViewNotifyType_KeyDown,
    TreeViewNotifyType_SelectItem,
  };

  enum TREEITEM_EFFECT
  {
    TREEITEM_EFFECT_HIGHLIGHT = 1 << 0,
    TREEITEM_EFFECT_SECLECT = 1 << 1,
    TREEITEM_EFFECT_DISABLE = 1 << 2,
  };

  enum TREEITEM_SATTUS
  {
    TREEITEM_SATTUS_HIDE = 1 << 0,
    TREEITEM_SATTUS_WRAPPER_CHILD = 1 << 1,
    TREEITEM_SATTUS_CAN_BESECLECT = 1 << 2,
    TREEITEM_SATTUS_IGNORE_TEXT = 1 << 3,
  };
  class TreeBaseItem;
  class TreeData;
  typedef struct _tagTreeViewNotify {
    int _itemStatus = 0;
    rect _rc;
    point _ptCursor;
    point scroll;
    int _hitTestPos = 0;
    TreeBaseItem* _item = nullptr;
    int _effectFlags = 0;
    WPARAM _wParam = 0;
    LPARAM _lParam = 0;
    void* pUserData = nullptr;
    std::string text;
    const context * ctx = nullptr;
  } TreeViewNotify;

  class TreeItemList;
  class ELEMENTUI_CLASS TreeBaseItem
  {
  public:
    int			 _index;
    union
    {
      struct
      {
        unsigned _flags : 13;
        unsigned _level : 7;
        unsigned _type : 4;
        unsigned _isRefer : 1;
        unsigned _height : 7;
      };
      unsigned   _line_state = 0;
    };

    TreeBaseItem* _ppParentItem;
    TreeItemList* _childList;
    // Cached caption width from TreeViewClient::GetItemDrawRegion(). The indent
    // is added separately. Negative means the cache is not valid yet.
    float _captionWidth = -1.f;
  public:
    friend class TreeData;
    friend class TreeView;
    friend class TreeItemList;
    friend class ZwItemPosCache;

    void  SetFlag(int flag) { _flags |= flag; }
    void  ClearFlag(int flag) { _flags &= ~flag; }
    int   GetFlag() const { return _flags; }
    int   CheckFlag(int flag) const { return _flags & flag; }
    void  SetType(int nType) { _type = nType; }
    int   GetType()const { return _type; }
    int   GetLevel() const { return _level; }
    BOOL  IsRootItem() { return _level == 1; }
    void  SetIsRefer(BOOL isRef) { _isRefer = isRef; }
    BOOL  IsReferItem() const { return _isRefer; }
    TreeBaseItem* GetReferItem();
    void  SetReferItem(TreeBaseItem* item);
    TreeBaseItem* GetRealItem();
    TreeBaseItem* FindItem(bool checkVisable, bool goChild, const std::function<bool(const TreeBaseItem*)>& cbCompare);
    bool  IsAncestor(TreeBaseItem* p1, TreeBaseItem*& parent);
    void  SetHeight(float height);
    float   GetHeight() { return (float)_height; }
    TreeItemList* GetChildList() { return _childList; }
    BOOL  IsVisable();
    BOOL  IsVisableInTree();
    int   GetChildCount();
    float GetAllChildHeight();
    float GetLogicHeight();
    void  ChangeChildParent(TreeBaseItem* pItem);
    void DelAllChildItem();
    void RedrawItem();
    BOOL IsExpanded() { return !(_flags & TREEITEM_SATTUS_WRAPPER_CHILD); }
    BOOL FindItemRecursiveInChilds(TreeBaseItem*);
    TreeBaseItem* GetFirstChildItem(int nType = -1);
    TreeBaseItem* GetLastChildItem(int nType = -1);
    void AdjustChildHeight(float nAdjust);
    static TreeBaseItem* GetNextChildItem(TreeBaseItem* ppItem, int nType = -1);
    static TreeBaseItem* GetNextItem(TreeBaseItem* ppItem, int nType = -1);
    static TreeBaseItem* GetPrevItem(TreeBaseItem* ppItem, int nType = -1);

    static void SwichExpanded(TreeBaseItem* ppItem);
    static void SetExpanded(TreeBaseItem* ppItem, BOOL bExpanded, BOOL bRedraw = TRUE);
    static void SetItemVisbale(TreeBaseItem* ppItem, BOOL bVisable);
    static BOOL IsEqualOrUnderBranch(TreeBaseItem* ppItem, TreeBaseItem* ppParent);
    static void SetLevel(TreeBaseItem* pItem, int val);
    static TreeBaseItem* TakeItem(TreeBaseItem* ppItem);
    static void AddItem(TreeBaseItem* ppItem, TreeBaseItem* ppNeighbourItem, BOOL bAfter);
    static void AddChildItem(TreeBaseItem* ppItem, TreeBaseItem* ppParentItem, TreeBaseItem* ppNeighbourItem, BOOL bAfter);

    //if ppItem is NULL,inset to list head 
    TreeBaseItem* InsertItemBefore(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem);
    //if ppItem is NULL,inset to list tail 
    TreeBaseItem* InsertItemAfter(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem);

    static TreeBaseItem* DeleteItemRetBeforeItem(TreeBaseItem* ppItem, int nType = -1);
    static TreeBaseItem* DeleteItemRetAfterItem(TreeBaseItem* ppItem, int nType = -1);
    //if ppItem is NULL,inset to  head 
    static TreeBaseItem* InsertChildItemBefore(TreeBaseItem* ppParentItem, TreeBaseItem* ppItem, TreeBaseItem* pInsertItem, BOOL bNotify = TRUE);

    //if ppItem is NULL,inset to  tail 
    static TreeBaseItem* InsertChildItemAfter(TreeBaseItem* ppParentItem, TreeBaseItem* ppItem, TreeBaseItem* pInsertItem, BOOL bNotify = TRUE);

    TreeBaseItem()
    {
      _childList = NULL;
      _index = 0;
      _flags = 0;
      _level = 0;
      _height = 0;
      _type = 0;
      _ppParentItem = 0;
    }
    ~TreeBaseItem();
    TreeData* GetTreeData();
  private:
    static void _unwrapperItem(TreeBaseItem* ppItem, BOOL bRedraw);
    static void _wrapperItem(TreeBaseItem* ppItem, BOOL bRedraw);
  };

  class  ELEMENTUI_CLASS TreeReferItem : public TreeBaseItem
  {
  public:
    TreeBaseItem* _pItem;
    TreeReferItem(TreeBaseItem* pItem) : _pItem(pItem)
    {
      _line_state = pItem->_line_state;
      SetIsRefer(TRUE);
    }
    static TreeReferItem* GetItemEx(void* pBuf, TreeBaseItem* pItem);
  };
}
