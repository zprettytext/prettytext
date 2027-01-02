#pragma once
#include "TreeBaseItem.h"
#include "TreeItemList.h"

namespace element_ui {
  class TreeData;
  class ELEMENTUI_CLASS TreeItemBaseIterator
  {
  public:
    TreeItemBaseIterator() = default;
    float _currentItemheight;
    TreeBaseItem* _pCurrentItem = nullptr;
    TreeData* _treeData = nullptr;

    TreeBaseItem* GetCurrentItem() { return _pCurrentItem; }
    TreeItemBaseIterator(const TreeItemBaseIterator& obj)
    {
      _currentItemheight = obj._currentItemheight;
      _pCurrentItem = obj._pCurrentItem;
      _treeData = obj._treeData;
    }

    BOOL IsInit() { return _pCurrentItem != NULL; }
  public:
    float CurItemHeight() { return _currentItemheight; }
    virtual TreeBaseItem* GetNextLogicItem(BOOL bEnterIntoChild = TRUE) = 0;
    virtual TreeBaseItem* GetPrevLogicItem() = 0;
    virtual void GoToItem(TreeBaseItem* pItem) = 0;

    void Reset()
    {
      _pCurrentItem = NULL;
      _currentItemheight = 0;
    }
    void Init(TreeBaseItem* pCurItem, float height);
    void AdjustHeight(float height) { _currentItemheight += height; }
  };

  class  TreeItemIterator :public TreeItemBaseIterator
  {
  public:
    virtual TreeBaseItem* GetNextLogicItem(BOOL bEnterIntoChild = TRUE);
    virtual TreeBaseItem* GetPrevLogicItem();
    void  GoToItem(TreeBaseItem* pItem);
    float  GetHeight();

    TreeItemIterator() { Reset(); }
  };
}