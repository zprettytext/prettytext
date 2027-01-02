#include "stdafx.h"
#include "TreeData.h"
#include "TreeItemIterator.h"

namespace element_ui {


  void TreeItemBaseIterator::Init(TreeBaseItem* pCurItem, float height)
  {
	_pCurrentItem = pCurItem;
	_currentItemheight = height;
	_treeData->_viewPort.x = 0;
	_treeData->_viewPort.y = 0;
  }

  TreeBaseItem* TreeItemIterator::GetNextLogicItem(BOOL bEnterIntoChild)
  {
	if (!_pCurrentItem) return NULL;

	TreeBaseItem* ppRet = NULL;

	float height = _pCurrentItem->GetHeight();
	if (!bEnterIntoChild) height = _pCurrentItem->GetLogicHeight();

	while (1)
	{
	  if (bEnterIntoChild && _pCurrentItem->_childList &&
		!(_pCurrentItem->_flags & TREEITEM_SATTUS_WRAPPER_CHILD)
		&& _pCurrentItem->_childList->_childLogicHeight > 0
		)
	  {
		_pCurrentItem = _pCurrentItem->_childList->GetFirstItem();
		while (_pCurrentItem->_flags & TREEITEM_SATTUS_HIDE) _pCurrentItem = _pCurrentItem->_childList->GetNextItem(_pCurrentItem);
		ppRet = _pCurrentItem;
	  }
	  else if (_currentItemheight + _pCurrentItem->GetLogicHeight() < _treeData->GetTreeListHeight())
	  {
		ppRet = _pCurrentItem;

		do
		{
		  ppRet = ppRet->GetNextItem(ppRet);
		} while (ppRet && ppRet->_flags & TREEITEM_SATTUS_HIDE);


		while (!ppRet)
		{
		  ZWASSERT(_pCurrentItem->_level != 1);
		  ppRet = _pCurrentItem = _pCurrentItem->_ppParentItem;
		  ppRet = ppRet->GetNextItem(ppRet);
		  while (ppRet && ppRet->_flags & TREEITEM_SATTUS_HIDE) ppRet = ppRet->GetNextItem(ppRet);
		}
		_pCurrentItem = ppRet;
	  }
	  break;
	}

	if (ppRet) _currentItemheight += height;

	return ppRet;
  }

  TreeBaseItem* TreeItemIterator::GetPrevLogicItem()
  {
	TreeBaseItem* ppRet = NULL;
	if (_currentItemheight == 0) return ppRet;

	while (1)
	{
	  ppRet = _pCurrentItem;
	  do
	  {
		ppRet = ppRet->GetPrevItem(ppRet);
	  } while ((ppRet && ppRet->_flags & TREEITEM_SATTUS_HIDE));


	  while (ppRet)
	  {
		if (!ppRet->_childList
		  || (ppRet->_flags & TREEITEM_SATTUS_WRAPPER_CHILD)
		  || ppRet->_childList->_childLogicHeight == 0
		  ) break;
		ppRet = ppRet->_childList->GetLastItem();
		while (ppRet->_flags & TREEITEM_SATTUS_HIDE) ppRet = ppRet->GetPrevItem(ppRet);
	  }



	  if (ppRet || _pCurrentItem->_level == 1) break;

	  ppRet = _pCurrentItem = _pCurrentItem->_ppParentItem;
	  break;
	}

	if (ppRet)
	{
	  _pCurrentItem = ppRet;
	  _currentItemheight -= _pCurrentItem->GetHeight();
	  return ppRet;
	}
	return NULL;
  }



  float TreeItemIterator::GetHeight()
  {
	float nRet = 0;
	if (_pCurrentItem)
	{
	  nRet = _currentItemheight;
	}
	return nRet;
  }

  void TreeItemIterator::GoToItem(TreeBaseItem* pItem)
  {
	if (_pCurrentItem != pItem) {
	  if (_treeData->CompareItemOrder(_pCurrentItem, pItem) < 0) {
		while (_pCurrentItem != pItem)
		  GetNextLogicItem();
	  }
	  else {
		while (_pCurrentItem != pItem)
		  GetPrevLogicItem();
	  }
	}
  }
}