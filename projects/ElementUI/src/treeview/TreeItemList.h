#pragma once
#include "TreeBaseItem.h"

namespace element_ui {

  class   TreeItemList : public ZwItemList<TreeBaseItem>
  {
  public:
    float	  _childLogicHeight;
  public:
    friend class TreeBaseItem;
    friend class ZwItemPosCache;
    friend class TreeData;

    void InsertItemAfter(TreeBaseItem* ppItem, TreeBaseItem* ppInsert);
    void InsertItemBefore(TreeBaseItem* ppItem, TreeBaseItem* ppInsertItem);

    TreeBaseItem* _getFirstItem(int nType);
    TreeBaseItem* _getNextItem(TreeBaseItem* ppItem, int nType);
    TreeBaseItem* _getPrevItem(TreeBaseItem* ppItem, int nType);
    TreeBaseItem* _getLastItem(int nType);
    ~TreeItemList();
    TreeItemList()
    {
      _childLogicHeight = 0.f;
    }
    friend class TreeData;
    friend class TreeView;

  private:
    void _delItem(TreeBaseItem* ppItem);
  };
}