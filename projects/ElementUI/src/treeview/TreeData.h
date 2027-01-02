#pragma once

#include "TreeItemList.h"
#include "TreeItemIterator.h"
namespace element_ui {

  class TreeData;
  class TreeView;

  enum TreeData_Flag {
    TreeData_Flag_Display = 1 << 3,
    TreeData_Flag_DoModify_Callback = 1 << 4,
    TreeData_Flag_MAX = 1 << 15,
  };

  class TreeDataClient
  {
  public:
    virtual const char* GetItemText(const TreeBaseItem* ppItem) = 0;
    virtual bool CheckDragToNewParent(TreeBaseItem* ppItem, TreeBaseItem*& parent) = 0;
    virtual void OnAfterDragItem(TreeBaseItem* ppItem, TreeBaseItem* parent) = 0;
    virtual int ItemHitTest(const TreeViewNotify& notifyItem) = 0;
    virtual void OnNewItem(TreeBaseItem* ppItem) = 0;
  };

  class ELEMENTUI_CLASS TreeData
  {
  public:
    ZwStatus _status;

  protected:
    POINT _viewPort;
    TreeBaseItem _root;
    TreeView* _treeView = nullptr;
    std::unique_ptr<TreeData>      _pReferTree;
    TreeData* _pOriginTree = nullptr;
    TreeDataClient* _treeDataClient = nullptr;
    TreeReferItem* _pCachePrevItem = nullptr; //存储 refer tree 上一个插入节点，加速插入操作。
    ZwVirtualBufList _virtualBuf;

    float _backSubDirChildHeight = 0;
    int _backupLevel = 0;
    TreeBaseItem* _backSubDirTreeItem = nullptr;
    TreeItemList* _backRootchildList = nullptr;
    bool _docWidthDirty = true;
  public:
    TreeItemIterator _itemIter;
    friend class TreeView;
    friend class TreeBaseItem;
    friend class TreeItemBaseIterator;

    TreeData(TreeDataClient* fileDirTreeClient);
    TreeData(TreeDataClient* fileDirTreeClient, TreeData* referTree);
    TreeData* GetReferTree();
    TreeData* GetOriginTree();
    virtual ~TreeData();
    void Reset();
    void DeleteItem(TreeBaseItem* treeItem);
    bool IsReferTree() { return nullptr != _pOriginTree; }
    TreeDataClient* GetTreeDataClient() { return _treeDataClient; }
    TreeItemIterator& GetItemIterator() { return _itemIter; }
    TreeView* GetTreeListView() { return _treeView; }
    void SetTreeView(TreeView* treeView) { _treeView = treeView; }
    void SetDisplay(BOOL bDisplay) { _status.SetStatus(TreeData_Flag_Display, bDisplay); }
    void SetSubFolderAsRoot(TreeBaseItem* pItem, TreeBaseItem* pNewRoot);
    void RestoreOrginRoot();
    bool IsSetSubFolderAsRoot() { return _backSubDirTreeItem != nullptr; }
    TreeBaseItem* NewTreeItemEx(int itemLen);

    TreeItemList* GetItemList();
    TreeBaseItem* GetFirstRootItem(int nType = -1);
    TreeBaseItem* GetLastRootItem(int nType = -1);

    // if ppItem is NULL,inset to list head
    TreeBaseItem* InsertRootItemBefore(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem);
    TreeBaseItem* DeleteRootItemRetBeforeItem(TreeBaseItem* ppItem, int nType = -1);
    TreeBaseItem* DeleteRootItemRetAfterItem(TreeBaseItem* ppItem, int nType = -1);
    // if ppItem is NULL,inset to list tail
    TreeBaseItem* InsertRootItemAfter(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem);

    TreeBaseItem* GetNextItem(TreeBaseItem* ppItem, int nType = -1);
    TreeBaseItem* GetPrevItem(TreeBaseItem* ppItem, int nType = -1);

    int GetRootItemCount() { return _root._childList->Size(); }
    float GetTreeListHeight() { return _root._childList->_childLogicHeight; }
    void MakeItemVisable(TreeBaseItem* ppItem);
    void SeclectItem(TreeBaseItem* ppItem, BOOL clearOther);
    void FilterItems(bool checkVisable, const std::function<ZwReturn(TreeBaseItem*)>& cbFilter);
    void TraversalItemToReferTree(TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare);
    void TraversalToReferTree(const std::function<ZwReturn(TreeBaseItem*)>& cbCompare);
    TreeReferItem* GetReferTreeItemMem(TreeBaseItem* pItem);
    void InsertReferItem(TreeBaseItem* pItem);
    TreeBaseItem* InsertReferChain(TreeBaseItem* item);
    void TraversalItemToSetVisable(TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare);
    void TraversalToSetVisable(const std::function<ZwReturn(TreeBaseItem*)>& cbCompare);
    void SaveToFile(wchar_t* szPath);
    void LoadFromFile(wchar_t* szPath);
    void _adjustListPtr(TreeBaseItem* pItem, intptr_t diff);
    void SetAllItemHeight(float height);
    void _setItemHeight(TreeBaseItem* pItem, float height);
    void GetFullPathW(TreeBaseItem* pInItem, char delimiter, BOOL fullPath, ZwStringW& outPath);
    void GetFullPath(TreeBaseItem* pItem, char delimiter, BOOL fullPath, ZwStringA& outPath);
    int  HitTest(TreeViewNotify& notifyItem);
    BOOL GetItemRect(TreeBaseItem* ppItem, rect& rc);
    void PrintItemInfo();
    virtual void OnInsertItem(TreeBaseItem* ppItem);
    virtual void OnDeleteItem(TreeBaseItem* ppItem);
    void OnWrapperItem(TreeBaseItem* ppItem, BOOL bWrapper);
    void PostWrapperItem(TreeBaseItem* ppItem);
    void UpdateView(rect rc, BOOL bUpScrolbar);
    int CompareItemOrder(TreeBaseItem* pItem1, TreeBaseItem* pItem2);
    TreeBaseItem& GetTopRoot() { return _root; }
    void SetReferTree(TreeData* pReferTree);
    BOOL IsInit();
    ZwReturn FilterOneItem(TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare,
      bool visable, bool goChild);
    std::string GetItemXPath(TreeBaseItem* item, const std::function<std::string(TreeBaseItem*)>& fnXPath);
    TreeBaseItem* FindItemXPathParent(const std::string& path, const std::function<std::string(TreeBaseItem*)>& fnXPath);
    TreeBaseItem* FindItemXPath(const std::string& path, const std::function<std::string(TreeBaseItem*)>& fnXPath);
    TreeBaseItem* FindItem(TreeBaseItem* pItem, bool goChild, const std::function<bool(TreeBaseItem*)>& cbCompare);
    TreeBaseItem* InsertNewItemAfter(TreeBaseItem* pItem, int privPartLen);
    TreeBaseItem* UpdateReallocItem(TreeBaseItem* pItem, int privPartLen);
    bool GetPathItems(TreeBaseItem* pItem, std::list<TreeBaseItem*>& items);
    float GetItemHeight();
    void  InvalidateDocWidth();
    bool  IsDocWidthDirty() const { return _docWidthDirty; }
    void  ClearDocWidthDirty() { _docWidthDirty = false; }
    //int  GetCurrentDocWidth(HDC hdc, int clientWidth, int clientHeight);
  private:
    TreeBaseItem* _findItemXPath(const std::vector<std::string> AStrings, const std::function<std::string(TreeBaseItem*)>& fnXPath);
    void _adjustFirstVisableLineOnMove();
    void _adjustFirstVisableLineOnChangeHeight(TreeBaseItem* ppItem, float nAdjustHeight);
    void _adjustFirstVisableLineOnInsert(TreeBaseItem* pItem);
    void _adjustFirstVisableLineOnDelete(TreeBaseItem* ppItem);
    TreeBaseItem* _insertNewItemAfter(TreeBaseItem* pItem, int itemLen);
    TreeItemList* _getItemList(TreeBaseItem* ppItem);
  };
}