#include "stdafx.h"
#include "TreeItemList.h"
namespace element_ui {


  TreeItemList::~TreeItemList()
  {

  }
  void TreeItemList::InsertItemAfter(TreeBaseItem* pItem, TreeBaseItem* ppInsert)
  {
	int index = 0;
	if (pItem)
	{
	  index = pItem->_index + 1;
	  TreeBaseItem* ppTmp = GetNextItem(pItem);
	  int tmp = index;
	  while (ppTmp)
	  {
		if (ppTmp->_index > tmp) break;

		tmp++;
		ppTmp->_index = tmp;
		ppTmp = GetNextItem(ppTmp);
	  }
	}
	else
	{
	  pItem = GetLastItem();
	  if (pItem)
	  {
		index = pItem->_index + TREELIST_INDEX_SKIP;
	  }
	}

	if (pItem)
	{
	  InsertAfter(pItem, ppInsert);
	}
	else
	{
	  AddToTail(ppInsert);
	}
	ppInsert->_index = index;
	ppInsert->_ppParentItem->AdjustChildHeight(ppInsert->GetLogicHeight());
  }

  void TreeItemList::InsertItemBefore(TreeBaseItem* pItem, TreeBaseItem* ppInsertItem)
  {
	if (!ppInsertItem) return;

	int index = 0;
	if (pItem)
	{
	  index = pItem->_index - 1;
	  TreeBaseItem* ppTmp = GetPrevItem(pItem);

	  int tmp = index;
	  while (ppTmp)
	  {
		if (ppTmp->_index < tmp) break;

		tmp--;
		ppTmp->_index = tmp;
		ppTmp = GetPrevItem(ppTmp);
	  }
	}
	else
	{
	  if (pItem == NULL) pItem = GetFirstItem();
	  if (pItem)
	  {
		index = pItem->_index - TREELIST_INDEX_SKIP;
	  }
	}

	if (pItem)
	{
	  InsertBefore(pItem, ppInsertItem);
	}
	else
	{
	  AddToHead(ppInsertItem);
	}
	ppInsertItem->_index = index;
	ppInsertItem->_ppParentItem->AdjustChildHeight(ppInsertItem->GetLogicHeight());
  }


  void TreeItemList::_delItem(TreeBaseItem* pItem)
  {
	pItem->_ppParentItem->AdjustChildHeight(-pItem->GetLogicHeight());
	DelItemRetNextItem(pItem, false);
  }


  TreeBaseItem* TreeItemList::_getFirstItem(int nType)
  {
	TreeBaseItem* pItem = GetFirstItem();
	if (nType >= 0)
	{
	  while (pItem && pItem->GetType() != nType) pItem = GetNextItem(pItem);
	}
	return pItem;
  }

  TreeBaseItem* TreeItemList::_getNextItem(TreeBaseItem* pItem, int nType)
  {
	if (!pItem) return NULL;

	pItem = GetNextItem(pItem);
	if (nType >= 0)
	{
	  while (pItem && pItem->GetType() != nType) pItem = GetNextItem(pItem);
	}
	return pItem;
  }
  TreeBaseItem* TreeItemList::_getPrevItem(TreeBaseItem* pItem, int nType)
  {
	if (!pItem) return NULL;

	pItem = GetPrevItem(pItem);
	if (nType >= 0)
	{
	  while (pItem && pItem->GetType() != nType) pItem = GetPrevItem(pItem);
	}
	return pItem;
  }
  TreeBaseItem* TreeItemList::_getLastItem(int nType)
  {
	TreeBaseItem* pItem = GetLastItem();
	if (nType >= 0)
	{
	  while (pItem && pItem->GetType() != nType) pItem = GetPrevItem(pItem);
	}
	return pItem;
  }
}