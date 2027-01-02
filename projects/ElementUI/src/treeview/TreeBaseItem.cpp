#include "stdafx.h"
#include "TreeBaseItem.h"
#include "TreeItemList.h"
#include "TreeData.h"

namespace element_ui {

  TreeBaseItem::~TreeBaseItem()
  {
	if (_childList)
	{
	  delete _childList;
	}
  }


  int TreeBaseItem::GetChildCount()
  {
	int ret = 0;
	if (_childList)
	{
	  ret = _childList->Size();
	}

	return ret;
  }

  TreeBaseItem* TreeBaseItem::GetFirstChildItem(int nType /*= -1*/)
  {
	if (!_childList) return NULL;

	TreeBaseItem* ppItem = _childList->GetFirstItem();
	if (nType >= 0)
	{
	  while (ppItem && ppItem->GetType() != nType) ppItem = _childList->GetNextItem(ppItem);
	}
	return ppItem;
  }

  TreeBaseItem* TreeBaseItem::GetLastChildItem(int nType /*= -1*/)
  {
	if (!_childList) return NULL;

	TreeBaseItem* ppItem = _childList->GetLastItem();
	if (nType >= 0)
	{
	  while (ppItem && ppItem->GetType() != nType) ppItem = _childList->GetPrevItem(ppItem);
	}
	return ppItem;
  }

  TreeBaseItem* TreeBaseItem::GetNextChildItem(TreeBaseItem* ppItem, int nType /*= -1*/)
  {
	if (!ppItem) return NULL;

	TreeItemList* childList = ppItem->_ppParentItem->_childList;
	ppItem = childList->GetNextItem(ppItem);
	if (nType >= 0)
	{
	  while (ppItem && ppItem->GetType() != nType) ppItem = childList->GetNextItem(ppItem);
	}
	return ppItem;
  }

  BOOL TreeBaseItem::FindItemRecursiveInChilds(TreeBaseItem* pItem)
  {
	if (!_childList) return FALSE;

	for (TreeBaseItem* pTmp = _childList->GetFirstItem(); pTmp != NULL; pTmp = _childList->GetNextItem(pTmp))
	{
	  if (pTmp == pItem || pTmp->FindItemRecursiveInChilds(pItem)) return TRUE;
	}

	return FALSE;
  }

  void TreeBaseItem::SetLevel(TreeBaseItem* pItem, int val)
  {
	if (!pItem) return;
	pItem->_level = val;
	TreeItemList* childList = pItem->_childList;
	if (!childList) return;

	TreeBaseItem* p = childList->GetFirstItem();
	{
	  while (p)
	  {
		SetLevel(p, val + 1);
		p = childList->GetNextItem(p);
	  }
	}
  }

  void TreeBaseItem::ChangeChildParent(TreeBaseItem* newParent)
  {
	if (!newParent) return;
	TreeItemList* childList = _childList;
	if (!childList) return;

	TreeBaseItem* p = childList->GetFirstItem();
	{
	  while (p)
	  {
		p->_ppParentItem = newParent;
		p = childList->GetNextItem(p);
	  }
	}
  }

  void TreeBaseItem::DelAllChildItem()
  {
	if (!_childList) return;
	TreeBaseItem* p = _childList->GetFirstItem();
	{
	  while (p)
	  {
		p = p->DeleteItemRetAfterItem(p);
	  }
	}
  }


  TreeBaseItem* TreeBaseItem::DeleteItemRetBeforeItem(TreeBaseItem* ppItem, int nType)
  {
	if (!ppItem) return NULL;

	TreeData* pListData = ppItem->GetTreeData();
	if (pListData) pListData->OnDeleteItem(ppItem);

	TreeItemList* pList = ppItem->_ppParentItem->_childList;

	TreeBaseItem* ppRet = pList->_getPrevItem(ppItem, nType);
	pList->_delItem(ppItem);
	return ppRet;
  }

  TreeBaseItem* TreeBaseItem::DeleteItemRetAfterItem(TreeBaseItem* ppItem, int nType)
  {
	if (!ppItem) return NULL;

	TreeData* pListData = ppItem->GetTreeData();
	if (pListData) pListData->OnDeleteItem(ppItem);

	TreeItemList* pList = ppItem->_ppParentItem->_childList;
	TreeBaseItem* ppRet = pList->_getNextItem(ppItem, nType);
	pList->_delItem(ppItem);
	return ppRet;
  }

  TreeBaseItem* TreeBaseItem::InsertChildItemBefore(TreeBaseItem* ppParentItem, TreeBaseItem* ppItem, TreeBaseItem* pInsertItem, BOOL bNotify)
  {
	TreeBaseItem* pRet = NULL;

	if (!pInsertItem || !ppParentItem) return pRet;

	if (ppParentItem->_childList == NULL) ppParentItem->_childList = new TreeItemList;

	SetLevel(pInsertItem, ppParentItem->_level + 1);
	pInsertItem->_ppParentItem = ppParentItem;

	ppParentItem->_childList->InsertItemBefore(ppItem, pInsertItem);

	if (bNotify)
	{
	  TreeData* pListData = ppParentItem->GetTreeData();
	  if (pListData)
	  {
		pListData->OnInsertItem(pInsertItem);
	  }
	}

	return pInsertItem;
  }


  TreeBaseItem* TreeBaseItem::InsertChildItemAfter(TreeBaseItem* ppParentItem, TreeBaseItem* ppItem, TreeBaseItem* pInsertItem, BOOL bNotify)
  {
	TreeBaseItem* pRet = NULL;

	if (!pInsertItem || !ppParentItem) return pRet;



	if (ppParentItem->_childList == NULL) ppParentItem->_childList = new TreeItemList;
	SetLevel(pInsertItem, ppParentItem->_level + 1);

	pInsertItem->_ppParentItem = ppParentItem;



	ppParentItem->_childList->InsertItemAfter(ppItem, pInsertItem);
	if (bNotify)
	{
	  TreeData* pListData = ppParentItem->GetTreeData();
	  if (pListData)
	  {
		pListData->OnInsertItem(pInsertItem);
	  }
	}

	return pInsertItem;
  }



  float TreeBaseItem::GetAllChildHeight()
  {
	float ret = 0;
	if (_childList)
	{
	  ret = _childList->_childLogicHeight;
	}
	return ret;
  }

  float TreeBaseItem::GetLogicHeight()
  {
	float ret = 0;
	if (IsVisable()) ret += _height;
	if (_childList && !(_flags & TREEITEM_SATTUS_WRAPPER_CHILD)) ret += _childList->_childLogicHeight;

	return ret;
  }

  TreeBaseItem* TreeBaseItem::GetNextItem(TreeBaseItem* ppItem, int nType)
  {
	if (!ppItem) return NULL;
	return ppItem->_ppParentItem->_childList->_getNextItem(ppItem, nType);
  }
  TreeBaseItem* TreeBaseItem::GetPrevItem(TreeBaseItem* ppItem, int nType)
  {
	if (!ppItem) return NULL;
	return ppItem->_ppParentItem->_childList->_getPrevItem(ppItem, nType);
  }

  void TreeBaseItem::AdjustChildHeight(float nAdjust)
  {
	TreeBaseItem* pItem = this;
	while (pItem)
	{
	  pItem->_childList->_childLogicHeight += nAdjust;
	  if (pItem->_level == 0 || (pItem->_flags & (TREEITEM_SATTUS_WRAPPER_CHILD | TREEITEM_SATTUS_HIDE))) break;
	  pItem = pItem->_ppParentItem;
	}
  }


  TreeData* TreeBaseItem::GetTreeData()
  {
	TreeData* pRet = NULL;

	TreeBaseItem* pItem = this;
	while (pItem)
	{
	  if (pItem->_level == 0)
	  {
		pRet = (TreeData*)pItem->_ppParentItem;
		break;
	  }
	  pItem = pItem->_ppParentItem;
	}

	return pRet;
  }

  TreeBaseItem* TreeBaseItem::InsertItemBefore(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem)
  {
	return InsertChildItemBefore(_ppParentItem, ppItem, pInsertItem);
  }
  TreeBaseItem* TreeBaseItem::InsertItemAfter(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem)
  {
	return InsertChildItemAfter(_ppParentItem, ppItem, pInsertItem);
  }
  void TreeBaseItem::SwichExpanded(TreeBaseItem* ppItem)
  {
	if (!ppItem || !ppItem->_childList) return;
	SetExpanded(ppItem, !ppItem->IsExpanded());
  }
  void TreeBaseItem::SetExpanded(TreeBaseItem* ppItem, BOOL bExpanded, BOOL bRedraw)
  {
	if (!ppItem) return;
	if (!bExpanded)
	{
	  _wrapperItem(ppItem, bRedraw);
	}
	else
	{
	  _unwrapperItem(ppItem, bRedraw);
	}
	if (bRedraw) ppItem->RedrawItem();
  }
  void TreeBaseItem::_wrapperItem(TreeBaseItem* ppItem, BOOL bRedraw)
  {
	if (!ppItem) return;
	if (!(ppItem->_flags & TREEITEM_SATTUS_WRAPPER_CHILD) && ppItem->_childList && ppItem->_childList->Size() > 0)
	{
	  TreeData* pListData = ppItem->GetTreeData();
	  if (pListData) pListData->OnWrapperItem(ppItem, TRUE);
	  if (ppItem->IsVisable())
	  {
		ppItem->_ppParentItem->AdjustChildHeight(-ppItem->_childList->_childLogicHeight);
	  }

	  if (bRedraw && pListData) pListData->PostWrapperItem(ppItem);
	}

	ppItem->_flags |= TREEITEM_SATTUS_WRAPPER_CHILD;
  }

  void TreeBaseItem::RedrawItem()
  {
	TreeData* pListData = GetTreeData();
	if (pListData)
	{
	  pListData->UpdateView(rect{}, FALSE);
	}
  }

  void TreeBaseItem::_unwrapperItem(TreeBaseItem* ppItem, BOOL bRedraw)
  {
	if (!ppItem) return;
	if ((ppItem->_flags & TREEITEM_SATTUS_WRAPPER_CHILD) && ppItem->_childList && ppItem->_childList->Size() > 0)
	{
	  TreeData* pListData = ppItem->GetTreeData();
	  if (pListData) pListData->OnWrapperItem(ppItem, FALSE);
	  if (ppItem->IsVisable())
	  {
		ppItem->_ppParentItem->AdjustChildHeight(ppItem->_childList->_childLogicHeight);
	  }

	  if (bRedraw && pListData) pListData->PostWrapperItem(ppItem);
	}

	ppItem->_flags &= ~TREEITEM_SATTUS_WRAPPER_CHILD;
  }


  TreeBaseItem* TreeBaseItem::TakeItem(TreeBaseItem* ppItem)
  {
	if (!ppItem) return NULL;
	TreeData* pListData = ppItem->GetTreeData();
	if (pListData) pListData->OnDeleteItem(ppItem);

	TreeBaseItem* pParentItem = ppItem->_ppParentItem;
	if (pParentItem)
	{
	  pParentItem->AdjustChildHeight(-ppItem->GetLogicHeight());
	  return pParentItem->_childList->DelItemRetNextItem(ppItem, false);
	}

	return NULL;
  }

  void TreeBaseItem::AddChildItem(TreeBaseItem* ppItem, TreeBaseItem* ppParentItem, TreeBaseItem* ppNeighbourItem, BOOL bAfter)
  {
	if (!ppItem || !ppParentItem) return;

	SetLevel(ppItem, ppParentItem->_level + 1);
	ppItem->_ppParentItem = ppParentItem;
	if (bAfter)
	{
	  ppParentItem->_childList->InsertItemAfter(ppNeighbourItem, ppItem);
	}
	else
	{
	  ppParentItem->_childList->InsertItemBefore(ppNeighbourItem, ppItem);
	}

	TreeData* pListData = ppParentItem->GetTreeData();
	if (pListData) pListData->OnInsertItem(ppItem);
  }

  void TreeBaseItem::AddItem(TreeBaseItem* ppItem, TreeBaseItem* ppNeighbourItem, BOOL bAfter)
  {
	if (!ppNeighbourItem || !ppItem) return;

	SetLevel(ppItem, ppNeighbourItem->_level);
	ppItem->_ppParentItem = ppNeighbourItem->_ppParentItem;
	if (bAfter)
	{
	  ppNeighbourItem->_ppParentItem->_childList->InsertItemAfter(ppNeighbourItem, ppItem);
	}
	else
	{
	  ppNeighbourItem->_ppParentItem->_childList->InsertItemBefore(ppNeighbourItem, ppItem);
	}
	TreeData* pListData = ppNeighbourItem->GetTreeData();
	if (pListData) pListData->OnInsertItem(ppItem);
  }

  BOOL TreeBaseItem::IsEqualOrUnderBranch(TreeBaseItem* ppItem, TreeBaseItem* ppTestItem)
  {
	if (!ppItem || !ppTestItem) return FALSE;
	BOOL bRet = FALSE;

	TreeBaseItem* ppTmp = ppItem;
	while (ppTmp && ppTmp->GetLevel() > 0)
	{
	  if (ppTmp == ppTestItem)
	  {
		bRet = TRUE;
		break;
	  }
	  ppTmp = ppTmp->_ppParentItem;
	}

	return bRet;
  }

  void TreeBaseItem::SetItemVisbale(TreeBaseItem* ppItem, BOOL bVisable)
  {
	if (!ppItem) return;
	TreeData* pTreeData = ppItem->GetTreeData();
	if (pTreeData) pTreeData->InvalidateDocWidth();
	TreeBaseItem* parent = ppItem->_ppParentItem;
	if (bVisable && (ppItem->_flags & TREEITEM_SATTUS_HIDE))
	{
	  //display
	  TreeData* pListData = ppItem->GetTreeData();
	  ppItem->_flags &= ~TREEITEM_SATTUS_HIDE;
	  if (pListData) pListData->OnInsertItem(ppItem);
	  parent->AdjustChildHeight(ppItem->GetLogicHeight());
	  if (pListData) pListData->PostWrapperItem(ppItem);

	  if (!parent->IsVisable() && parent->GetLevel() > 0)
	  {
		SetItemVisbale(parent, TRUE);
	  }
	}
	else if (!bVisable && !(ppItem->_flags & TREEITEM_SATTUS_HIDE))
	{
	  //hide
	  TreeData* pListData = ppItem->GetTreeData();
	  if (pListData) pListData->OnDeleteItem(ppItem);
	  parent->AdjustChildHeight(-ppItem->GetLogicHeight());
	  if (pListData) pListData->PostWrapperItem(ppItem);
	  ppItem->_flags |= TREEITEM_SATTUS_HIDE;

	  if (parent->GetLevel() > 0
		&& parent->IsVisable()
		&& parent->_childList->_childLogicHeight == 0)
	  {
		SetItemVisbale(parent, FALSE);
	  }
	}
  }
  BOOL TreeBaseItem::IsVisable()
  {
	return !(_flags & TREEITEM_SATTUS_HIDE);
  }

  BOOL TreeBaseItem::IsVisableInTree()
  {
	BOOL bRet = IsVisable();

	if (bRet)
	{
	  TreeBaseItem* pItem = _ppParentItem;
	  while (pItem)
	  {
		if (pItem->_flags & (TREEITEM_SATTUS_WRAPPER_CHILD | TREEITEM_SATTUS_HIDE))
		{
		  bRet = FALSE;
		  break;
		}
		if (pItem->_level <= 1) break;
		pItem = pItem->_ppParentItem;
	  }
	}

	return bRet;
  }

  TreeBaseItem* TreeBaseItem::GetReferItem()
  {
	if (IsReferItem())
	{
	  return ((TreeReferItem*)this)->_pItem;
	}
	return nullptr;
  }

  void TreeBaseItem::SetReferItem(TreeBaseItem* item)
  {
	if (IsReferItem()) {
	  ((TreeReferItem*)this)->_pItem = item;
	}
  }

  TreeBaseItem* TreeBaseItem::GetRealItem()
  {
	if (IsReferItem()) {
	  return ((TreeReferItem*)this)->_pItem;
	}
	return this;
  }


  TreeBaseItem* TreeBaseItem::FindItem(bool checkVisable, bool goChild, const std::function<bool(const TreeBaseItem*)>& cbCompare)
  {
	if (_childList) {
	  TreeBaseItem* pChildItem = _childList->GetFirstItem();
	  while (pChildItem) {
		if (pChildItem->IsVisable() || !checkVisable) {
		  if (cbCompare(pChildItem)) {
			return pChildItem;
		  }
		}

		if (goChild) {
		  return pChildItem->FindItem(checkVisable, goChild, cbCompare);
		}

		pChildItem = _childList->GetNextItem(pChildItem);
	  }
	}

	return nullptr;
  }


  TreeReferItem* TreeReferItem::GetItemEx(void* pBuf, TreeBaseItem* pItem)
  {
	return  new(((TreeItemList*)0)->GetItem(pBuf))TreeReferItem(pItem);
  }

  bool TreeBaseItem::IsAncestor(TreeBaseItem* p1, TreeBaseItem*& parent)
  {
	bool ret = false;
	TreeBaseItem* tmp = nullptr;
	if (_level < p1->_level) {
	  tmp = p1->_ppParentItem;
	  while (tmp->_level > _level) {
		tmp = tmp->_ppParentItem;
	  }

	  if (tmp == this) {
		ret = true;
		parent = this;
	  }
	}
	else if (_level > p1->_level) {
	  tmp = _ppParentItem;
	  while (tmp->_level > p1->_level) {
		tmp = tmp->_ppParentItem;
	  }
	  if (tmp == p1) {
		ret = true;
		parent = this;
	  }
	}
	else if (p1 == this) {
	  ret = true;
	  parent = this;
	}

	return ret;
  }
}
