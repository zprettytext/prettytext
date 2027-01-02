#include "stdafx.h"
#include "TreeData.h"
#include "TreeView.h" 

namespace element_ui {

    TreeData::TreeData(TreeDataClient* fileDirTreeClient) :_treeDataClient(fileDirTreeClient)
        , _virtualBuf(ZWSIZE_MB * 4)
    {
        _root._childList = new (_virtualBuf.CheckValidLenAppend(sizeof(TreeItemList))) TreeItemList();
        _root._level = 0;
        _root._ppParentItem = (TreeBaseItem*)this;
        _viewPort.x = 0;
        _viewPort.y = 0;
        _treeView = NULL;
        _itemIter._treeData = this;
    }

    TreeData::TreeData(TreeDataClient* fileDirTreeClient, TreeData* originTree) :TreeData(fileDirTreeClient)
    {
        _pOriginTree = originTree;
    }

    TreeData* TreeData::GetReferTree()
    {
        if (IsReferTree())
        {
            return this;
        }
        return _pReferTree.get();
    }

    TreeData* TreeData::GetOriginTree()
    {
        if (IsReferTree())
        {
            return _pOriginTree;
        }
        return this;
    }

    TreeBaseItem* TreeData::NewTreeItemEx(int itemLen)
    {
        void* buf = _virtualBuf.CheckValidLenAppend(sizeof(list_head) + itemLen);
        if (buf) {
            TreeBaseItem* item = ((TreeItemList*)0)->GetItem(buf);
            item->_captionWidth = -1.f;
            return item;
        }
        return nullptr;
    }

    TreeItemList* TreeData::GetItemList()
    {
        return new (_virtualBuf.CheckValidLenAppend(sizeof(TreeItemList))) TreeItemList();
    }


    void TreeData::InvalidateDocWidth()
    {
        _docWidthDirty = true;
        // Keep the paired refer/origin tree in sync without recursing back.
        if (_pReferTree && !_pReferTree->_docWidthDirty)
            _pReferTree->_docWidthDirty = true;
        if (_pOriginTree && !_pOriginTree->_docWidthDirty)
            _pOriginTree->_docWidthDirty = true;
    }

    void TreeData::Reset()
    {
        _virtualBuf.Reset(TRUE);
        _root._childList = GetItemList();

        _viewPort.x = 0;
        _viewPort.y = 0;
        _itemIter.Reset();
        _docWidthDirty = true;
        if (_treeView) {
            _treeView->InvalidateDocWidth();
            _treeView->set_h_position(0.0);
        }
        /*if (_treeView)
          _treeView->_selItems.clear();*/

        _status.SetStatus(TreeData_Flag_DoModify_Callback);
        if (nullptr != _pReferTree) {
            _pReferTree->Reset();
        }
        _pCachePrevItem = NULL;
    }

    void TreeData::DeleteItem(TreeBaseItem* treeItem)
    {
        if (!treeItem) {
            return;
        }

        TreeBaseItem::TakeItem(treeItem);
    }

    TreeData::~TreeData()
    {
        _root._childList = nullptr;
    }


    TreeBaseItem* TreeData::GetFirstRootItem(int nType)
    {
        if (!_root._childList) return NULL;
        return _root._childList->_getFirstItem(nType);
    }

    TreeBaseItem* TreeData::GetLastRootItem(int nType)
    {
        if (!_root._childList) return NULL;
        return _root._childList->_getLastItem(nType);
    }

    //int TreeData::GetCurrentDocWidth(HDC hdc, int clientWidth,int clientHeight)
    //{
    //  int ret = 0;
    //  ZwRect rc(0, _itemIter.CurItemHeight(), 0, 0);
    //  TreeItemIterator itemIt(_itemIter);
    //
    //  while (_viewPort.y + itemIt.GetHeight() > 0) {
    //	if (nullptr == itemIt.GetPrevLogicItem())
    //	{
    //	  break;
    //	}
    //  }
    //
    //  while (_viewPort.y + itemIt.GetHeight() < clientHeight) {
    //	if (itemIt.GetCurrentItem() == nullptr)
    //	{
    //	  break;
    //	}
    //	int textWidth = 0;
    //    if (nullptr != _treeDataClient) {
    //      ZwStringW text = ZW_UTF2W(_treeDataClient->GetItemText(itemIt.GetCurrentItem()));
    //      if (!text.empty()) {
    //        ZwRect rc;
    //        ::DrawText(hdc, text.c_str(), (int)text.length(), &rc, DT_LEFT | DT_CALCRECT);
    //		textWidth = rc.Width();
    //      }
    //    }
    //	
    //    int curWith = (itemIt.GetCurrentItem()->_level - 1) * 10 + textWidth + 50;
    //    if (curWith > ret) {
    //      ret = curWith;
    //    }
    //    if (nullptr == itemIt.GetNextLogicItem()) {
    //      break;
    //    }
    //  }
    //  return ret;
    //}

    int	TreeData::HitTest(TreeViewNotify& notifyItem)
    {
        point pt = notifyItem._ptCursor;
        int ret = -1;

        if (GetTreeListHeight() == 0) return ret;


        pt.y += notifyItem.scroll.y;

        rect rc(notifyItem._rc.left, notifyItem._rc.top + _itemIter.CurItemHeight(), notifyItem._rc.right, 0);

        TreeItemIterator itemIt(_itemIter);
        TreeBaseItem* pItem = itemIt.GetCurrentItem();
        bool findPos = false;
        if (pItem)
        {
            rc.bottom = rc.top + pItem->GetHeight();
            if (rc.top < pt.y)
            {
                while (rc.top < pt.y)
                {
                    if (rc.includes(pt))
                    {
                        findPos = true;
                        break;
                    }
                    if (!(pItem = itemIt.GetNextLogicItem())) break;
                    rc.top = rc.bottom;
                    rc.bottom += pItem->GetHeight();
                }
            }
            else
            {
                while (rc.top >= pt.y)
                {
                    if (rc.includes(pt) || rc.top <= 0)
                    {
                        findPos = true;
                        break;
                    }
                    if (!(pItem = itemIt.GetPrevLogicItem())) break;
                    rc.bottom = rc.top;
                    rc.top -= pItem->GetHeight();
                }
            }

            if (findPos)
            {
                notifyItem._item = pItem;
                // Report the whole item rect in view coordinates: the local `rc`
                // is offset by the scroll that was added to `pt` above.
                notifyItem._rc.left   += (pItem->_level - 1) * kTreeItemIndent;
                notifyItem._rc.top     = rc.top - notifyItem.scroll.y;
                notifyItem._rc.bottom  = rc.bottom - notifyItem.scroll.y;
                if (nullptr != _treeDataClient) {
                    // ItemHitTest works on on-screen coordinates, while _rc keeps
                    // the unscrolled view coordinates used for drawing.
                    TreeViewNotify hitNotify = notifyItem;
                    hitNotify._rc.left  -= notifyItem.scroll.x;
                    hitNotify._rc.right -= notifyItem.scroll.x;
                    notifyItem._hitTestPos = ret = _treeDataClient->ItemHitTest(hitNotify);
                }
            }
        }
        return ret;
    }

    BOOL TreeData::GetItemRect(TreeBaseItem* pItem, rect& rc)
    {
        BOOL bRet = FALSE;
        if (!pItem->IsVisableInTree()) return FALSE;

        TreeItemIterator itemIt(_itemIter);


        TreeBaseItem* pTmp = itemIt.GetCurrentItem();
        float height = itemIt.CurItemHeight();

        int nOrder = CompareItemOrder(pTmp, pItem);
        if (nOrder > 0)
        {
            while (pTmp != pItem)
            {
                pTmp = itemIt.GetPrevLogicItem();
                if (!pTmp) break;
                height -= pTmp->GetHeight();
            }
        }
        else if (nOrder < 0)
        {
            while (pTmp)
            {
                height += pTmp->GetHeight();
                pTmp = itemIt.GetNextLogicItem();
                if (!pTmp || pTmp == pItem) break;
            }
        }

        if (pTmp)
        {
            height += _viewPort.y;
            rc.left = 0;
            rc.top = height;
            rc.right = 4096;
            rc.bottom = rc.top + pTmp->GetHeight();
            bRet = TRUE;
        }
        else
        {
            printf("err:GetItemRect can't find index\n");
        }
        return bRet;
    }



    void TreeData::PrintItemInfo()
    {
        printf("---item count:%d-----------\n", GetRootItemCount());
    }



    //ZmTreeListBaseItem*  ZmTreeListData::InsertChildItemBefore(ZmTreeListBaseItem* ppParentItem,ZmTreeListBaseItem* ppChildItem,ZmTreeListBaseItem *pInsertItem)
    //{
    //	if (!(ppParentItem||ppChildItem) || !pInsertItem) return NULL;
    //
    //	ZmTreeListBaseItem* pRet = NULL;
    //	if (!ppParentItem) ppParentItem = (*ppChildItem)->_ppParentItem;
    //	if ((*ppParentItem)->_childList == NULL) 
    //	{
    //		(*ppParentItem)->_childList = new ZwTreeItemList;
    //	}
    //
    //
    //	pInsertItem->_level = (*ppParentItem)->_level + 1;
    //	pInsertItem->_ppParentItem = ppParentItem;
    //	ZmTreeListBaseItem* pTmp = (*ppParentItem)->_childList->NewItem();
    //	*pTmp = pInsertItem;
    //
    //	pRet = _insertItemBefore(ppChildItem,pTmp,(*ppParentItem)->_childList,!((*ppParentItem)->_flags&TREEITEM_SATTUS_WRAPPER_CHILD));
    //
    //	return pRet;
    //}
    //
    //
    //ZmTreeListBaseItem*  ZmTreeListData::InsertChildItemAfter(ZmTreeListBaseItem* ppParentItem,ZmTreeListBaseItem* ppChildItem, ZmTreeListBaseItem *pInsertItem)
    //{
    //	if (!(ppParentItem||ppChildItem) || !pInsertItem) return NULL;
    //
    //	ZmTreeListBaseItem* pRet = NULL;
    //	if (!ppParentItem) ppParentItem = (*ppChildItem)->_ppParentItem;
    //	if ((*ppChildItem)->_childList == NULL) 
    //	{
    //		(*ppParentItem)->_childList = new ZwTreeItemList;
    //	}
    //
    //	pInsertItem->_level = (*ppParentItem)->_level + 1;
    //	pInsertItem->_ppParentItem = ppParentItem;
    //	ZmTreeListBaseItem* pTmp = (*ppParentItem)->_childList->NewItem();
    //	*pTmp = pInsertItem;
    //
    //	pRet = _insertItemAfter(ppChildItem,pTmp,(*ppParentItem)->_childList,!((*ppParentItem)->_flags&TREEITEM_SATTUS_WRAPPER_CHILD));
    //	return pRet;
    //}

    TreeBaseItem* TreeData::DeleteRootItemRetBeforeItem(TreeBaseItem* ppItem, int nType)
    {
        TreeBaseItem* ppRet = NULL;
        if (ppItem)
        {
            ppRet = ppItem->DeleteItemRetBeforeItem(ppItem);
        }

        return ppRet;
    }
    TreeBaseItem* TreeData::DeleteRootItemRetAfterItem(TreeBaseItem* ppItem, int nType)
    {
        TreeBaseItem* ppRet = NULL;
        if (ppItem)
        {
            ppRet = ppItem->DeleteItemRetAfterItem(ppItem);
        }

        return ppRet;
    }

    TreeBaseItem* TreeData::InsertRootItemBefore(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem)
    {
        return _root.InsertChildItemBefore(&_root, ppItem, pInsertItem);
    }

    TreeBaseItem* TreeData::InsertRootItemAfter(TreeBaseItem* ppItem, TreeBaseItem* pInsertItem)
    {
        return _root.InsertChildItemAfter(&_root, ppItem, pInsertItem);
    }

    TreeBaseItem* TreeData::GetNextItem(TreeBaseItem* ppItem, int nType)
    {
        if (!ppItem) return NULL;
        return ppItem->_ppParentItem->_childList->_getNextItem(ppItem, nType);

    }
    TreeBaseItem* TreeData::GetPrevItem(TreeBaseItem* ppItem, int nType)
    {
        if (!ppItem) return NULL;
        return ppItem->_ppParentItem->_childList->_getPrevItem(ppItem, nType);
    }

    void TreeBaseItem::SetHeight(float height)
    {
        /*if (height != 24)
        {
          printf("ddddd\n");
        }*/
        if (_height != height)
        {
            TreeBaseItem* parentItem = _ppParentItem;
            if (parentItem)
            {
                if (IsVisable()) parentItem->AdjustChildHeight(height - _height);


                TreeData* pListData = GetTreeData();
                if (pListData)
                {
                    pListData->_adjustFirstVisableLineOnChangeHeight(this, height - _height);
                }
            }

            _height = height;
        }
    }


    void TreeData::_adjustFirstVisableLineOnInsert(TreeBaseItem* pItem)
    {
        if (!pItem->IsVisableInTree()) return;
        if (GetRootItemCount() == 0)
        {
            _itemIter.Reset();
        }
        else if (!_itemIter.IsInit())
        {
            TreeBaseItem* pRootItem = GetFirstRootItem();

            while (pRootItem && !pRootItem->IsVisable())
            {
                pRootItem = GetNextItem(pRootItem);
            }
            _itemIter.Init(pRootItem, 0);
        }
        else
        {
            if (CompareItemOrder(pItem, _itemIter.GetCurrentItem()) < 0)
            {
                //printf("on insert _iter->_height %d\n",_iter->_height);
                _itemIter.AdjustHeight(pItem->GetLogicHeight());
            }
        }
    }





    void TreeData::_adjustFirstVisableLineOnDelete(TreeBaseItem* ppItem)
    {
        if (!ppItem->IsVisableInTree()) return;
        TreeBaseItem* pTmp = _itemIter.GetCurrentItem();


        if (pTmp)
        {
            if (TreeBaseItem::IsEqualOrUnderBranch(pTmp, ppItem))
            {
                if (ppItem != pTmp)
                {
                    _itemIter.GoToItem(ppItem);
                    pTmp = ppItem;
                }
            }

            if (ppItem == pTmp)
            {
                if (!_itemIter.GetPrevLogicItem())
                {
                    if (_itemIter.GetNextLogicItem(FALSE))
                    {
                        _itemIter.AdjustHeight(-ppItem->GetLogicHeight());
                    }
                    else
                    {
                        _itemIter.Reset();
                    }
                }
            }
            else
            {
                if (CompareItemOrder(pTmp, ppItem) > 0)
                {
                    _itemIter.AdjustHeight(-ppItem->GetLogicHeight());
                }
            }
        }
    }

    void TreeData::_adjustFirstVisableLineOnChangeHeight(TreeBaseItem* pItem, float nAdjustHeight)
    {
        TreeBaseItem* pTmp = _itemIter.GetCurrentItem();

        if (CompareItemOrder(pItem, pTmp) < 0) {
            _itemIter.AdjustHeight(nAdjustHeight);
        }
    }


    void TreeData::_adjustFirstVisableLineOnMove()
    {
        TreeBaseItem* ppItem = _itemIter.GetCurrentItem();

        if (ppItem)
        {
            while (_itemIter.CurItemHeight() + ppItem->GetHeight() + _viewPort.y < 0)
            {
                ppItem = _itemIter.GetNextLogicItem();
            }

            while (_itemIter.CurItemHeight() + _viewPort.y > 0)
            {
                ppItem = _itemIter.GetPrevLogicItem();
                ZWASSERT(nullptr != ppItem);
            }
        }

    }


    int TreeData::CompareItemOrder(TreeBaseItem* pItem1, TreeBaseItem* pItem2)
    {
        int ret = 0;
        if (pItem1 != pItem2)
        {
            static TreeBaseItem* stack1[2048];
            static TreeBaseItem* stack2[2048];
            int i = 0;
            int j = 0;

            while (1)
            {
                stack1[i++] = pItem1;
                pItem1 = pItem1->_ppParentItem;
                if (pItem1->_level == 0) break;
            }

            while (1)
            {
                stack2[j++] = pItem2;
                pItem2 = pItem2->_ppParentItem;
                if (pItem2->_level == 0) break;
            }

            while (1)
            {
                pItem1 = stack1[i - 1];
                pItem2 = stack2[j - 1];

                if (pItem2->_index > pItem1->_index)
                {
                    ret = -1;
                    break;
                }
                else if (pItem2->_index < pItem1->_index)
                {
                    ret = 1;
                    break;
                }
                else
                {

                    if (--i == 0)
                    {
                        ret = -1;
                        break;
                    }

                    if (--j == 0)
                    {
                        ret = 1;
                        break;
                    }

                    pItem1 = stack1[i - 1];
                    pItem2 = stack2[j - 1];
                }
            }
        }

        return ret;
    }


    TreeItemList* TreeData::_getItemList(TreeBaseItem* ppItem)
    {
        return  ppItem->_ppParentItem->_childList;
    }



    void TreeData::OnWrapperItem(TreeBaseItem* ppItem, BOOL bWrapper)
    {
        InvalidateDocWidth();
        if (ppItem->IsVisableInTree() && CompareItemOrder(_itemIter.GetCurrentItem(), ppItem) > 0)
        {
            _itemIter.GoToItem(ppItem);
        }
    }

    void TreeData::PostWrapperItem(TreeBaseItem* ppItem)
    {
        if (_status.GetStatus(TreeData_Flag_Display))
        {
            //_treeView->UpdateView(NULL, TRUE);
        }
    }


    void TreeData::OnInsertItem(TreeBaseItem* ppItem)
    {
        InvalidateDocWidth();
        if (_status.GetStatus(TreeData_Flag_DoModify_Callback))
        {
            _adjustFirstVisableLineOnInsert(ppItem);
            /* if (_status.GetStatus(TreeData_Flag_Display))
              _treeView->OnInsertItem(ppItem);*/
        }
    }
    void TreeData::OnDeleteItem(TreeBaseItem* ppItem)
    {
        InvalidateDocWidth();
        if (_status.GetStatus(TreeData_Flag_DoModify_Callback))
        {
            _adjustFirstVisableLineOnDelete(ppItem);
            /* if (_status.GetStatus(TreeData_Flag_Display ))
               _treeView->OnDeleteItem(ppItem);*/
        }
    }
    void TreeData::UpdateView(rect rc, BOOL bUpScrolbar)
    {
        InvalidateDocWidth();
        /* if (_status.GetStatus(TreeData_Flag_Display ))
           _treeView->UpdateView(pRc, bUpScrolbar);*/
    }


    void TreeData::MakeItemVisable(TreeBaseItem* ppItem)
    {
        if (!_status.GetMutiStatusAnd(TreeData_Flag_Display) || !ppItem)  return;

        rect rc;
        if (GetItemRect(ppItem, rc))
        {
            /*if (rc.top < 0)
            {
                _treeView->ScrollViewToPos(-_viewPort.y + rc.top);
                rc.OffsetRect(0, rc.top);
            }
            else if (rc.bottom > _treeView->_rcClient.bottom)
            {
                _treeView->ScrollViewToPos(-_viewPort.y + (rc.bottom - _treeView->_rcClient.bottom));
                rc.OffsetRect(0, _treeView->_rcClient.bottom - rc.bottom);
            }*/
        }
    }

    void TreeData::SeclectItem(TreeBaseItem* ppItem, BOOL clearOther)
    {
        if (!_status.GetMutiStatusAnd(TreeData_Flag_Display))  return;
        _treeView->DoSelectItem(ppItem, clearOther);
    }

    TreeBaseItem* TreeData::_insertNewItemAfter(TreeBaseItem* pItem, int itemLen)
    {
        TreeBaseItem* newItem = NewTreeItemEx(itemLen);
        if (!newItem)
            return nullptr;

        if (nullptr != _treeDataClient)
        {
            _treeDataClient->OnNewItem(newItem);
        }
        if (!pItem->_childList) {
            pItem->_childList = GetItemList();
            if (!pItem->_childList)
                return nullptr;
        }
        TreeBaseItem::InsertChildItemAfter(pItem, NULL, newItem, FALSE);

        return newItem;
    }

    TreeBaseItem* TreeData::InsertNewItemAfter(TreeBaseItem* pItem, int privPartLen)
    {
        if (!pItem) return nullptr;
        if (pItem->IsReferItem())
        {
            if (!_pReferTree) return nullptr;

            TreeReferItem* newItem = (TreeReferItem*)_insertNewItemAfter(pItem, sizeof(TreeReferItem));
            if (newItem)
            {
                newItem->SetIsRefer(TRUE);
                TreeBaseItem* realNewItem = _pReferTree->InsertNewItemAfter(pItem->GetReferItem(), privPartLen);
                newItem->SetReferItem(realNewItem);
            }

            return newItem;
        }
        else
        {
            return _insertNewItemAfter(pItem, privPartLen);
        }
    }

    TreeBaseItem* TreeData::UpdateReallocItem(TreeBaseItem* pItem, int privPartLen)
    {
        if (!pItem || pItem->IsReferItem()) return nullptr;

        TreeBaseItem* parentItem = pItem->_ppParentItem;
        TreeBaseItem* pNewItem = NewTreeItemEx(privPartLen);
        if (!pNewItem) return nullptr;

        if (nullptr != _treeDataClient) {
            _treeDataClient->OnNewItem(pNewItem);
        }


        memcpy(pNewItem, pItem, sizeof(TreeBaseItem));
        pNewItem->_captionWidth = -1.f;
        TreeBaseItem* pPrevItem = pItem->GetPrevItem(pItem);
        TreeBaseItem::TakeItem(pItem);
        if (pPrevItem) {
            TreeBaseItem::InsertChildItemAfter(parentItem, pPrevItem, pNewItem, TRUE);
        }
        else {
            TreeBaseItem::InsertChildItemBefore(parentItem, pPrevItem, pNewItem, TRUE);
        }

        TreeBaseItem* pTmp = pNewItem->GetFirstChildItem();
        while (pTmp) {
            pTmp->_ppParentItem = pNewItem;
            pTmp = pItem->GetNextChildItem(pTmp);
        }

        return pNewItem;
    }

    bool TreeData::GetPathItems(TreeBaseItem* pItem, std::list<TreeBaseItem*>& items)
    {
        if (nullptr == pItem) {
            return false;
        }

        do {
            items.push_front(pItem);
            pItem = pItem->_ppParentItem;
        } while (pItem->_level > 0);

        return true;

    }

    float TreeData::GetItemHeight()
    {
        /* if (_treeView)
         {
           return _treeView->GetItemHeight();
         }*/

        return 20.f;
    }

    void TreeData::SetReferTree(TreeData* pReferTree)
    {
        _pReferTree.reset(pReferTree);
        if (pReferTree)
            _pReferTree->_pOriginTree = this;
    }

    BOOL TreeData::IsInit()
    {
        return _itemIter.IsInit();
    }

    ZwReturn TreeData::FilterOneItem(TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare, bool checkVisable,
        bool goChild)
    {
        if (pItem->_childList) {
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (pChildItem) {
                if (pChildItem->IsVisable() || !checkVisable) {
                    if (cbCompare(pChildItem) == ZwReturn::ZwReturn_ExitRecur) {
                        return ZwReturn::ZwReturn_ExitRecur;
                    }
                }

                if (goChild) {
                    if (FilterOneItem(pChildItem, cbCompare, checkVisable, goChild) == ZwReturn::ZwReturn_ExitRecur) {
                        return ZwReturn::ZwReturn_ExitRecur;
                    }
                }

                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }

        return ZwReturn::ZwReturn_Zero;
    }

    std::string TreeData::GetItemXPath(TreeBaseItem* item, const std::function<std::string(TreeBaseItem*)>& fnXPath)
    {
        std::vector<std::string> AStrings;
        while (item->_level >= 1)
        {
            std::string strs = fnXPath(item->GetRealItem());
            item = item->_ppParentItem;
            AStrings.push_back(strs);
        }
        std::string ret;
        for (int i = AStrings.size() - 1; i >= 0; i--)
        {
            ret += AStrings[i];
            if (i > 0)
            {
                ret += "/";
            }
        }
        return ret;
    }

    TreeBaseItem* TreeData::FindItemXPathParent(const std::string& path, const std::function<std::string(TreeBaseItem*)>& fnXPath)
    {
        std::vector<std::string> AStrings;
        SplitString(path, "/", AStrings);
        if (AStrings.size() == 0)
        {
            return nullptr;
        }
        AStrings.pop_back();
        return _findItemXPath(AStrings, fnXPath);
    }

    TreeBaseItem* TreeData::FindItemXPath(const std::string& path, const std::function<std::string(TreeBaseItem*)>& fnXPath)
    {

        std::vector<std::string> AStrings;
        SplitString(path, "/", AStrings);
        return _findItemXPath(AStrings, fnXPath);
    }

    TreeBaseItem* TreeData::_findItemXPath(const std::vector<std::string> AStrings, const std::function<std::string(TreeBaseItem*)>& fnXPath)
    {
        TreeBaseItem* pItem = &_root;

        for (auto& str : AStrings)
        {
            if (!pItem->_childList)
            {
                return nullptr;
            }

            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            bool bFind = false;
            while (pChildItem) {
                std::string strs = fnXPath(pChildItem->GetRealItem());
                if (strs == str) {
                    pItem = pChildItem;
                    bFind = true;
                    break;
                }
                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
            if (!bFind)
            {
                return nullptr;
            }
        }

        return pItem;
    }

    TreeBaseItem* TreeData::FindItem(TreeBaseItem* pItem, bool goChild, const std::function<bool(TreeBaseItem*)>& cbCompare)
    {
        if (pItem == nullptr)
        {
            pItem = &_root;
        }
        if (pItem->_childList) {
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (pChildItem) {
                if (cbCompare(pChildItem)) {
                    return pChildItem;
                }

                if (goChild)
                {
                    TreeBaseItem* ret = FindItem(pChildItem, goChild, cbCompare);
                    if (ret)
                    {
                        return ret;
                    }
                }

                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }

        return nullptr;
    }


    void TreeData::FilterItems(bool checkVisable, const std::function<ZwReturn(TreeBaseItem*)>& cbFilter)
    {
        FilterOneItem(&_root, cbFilter, checkVisable, true);
    }

    void TreeData::TraversalItemToReferTree(
        TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare)
    {
        if (!_pReferTree || !pItem)
            return;

        if (pItem->IsVisable()) {
            if (cbCompare(pItem) > ZwReturn::ZwReturn_Zero) {
                _pReferTree->InsertReferItem(pItem);
            }
        }

        if (nullptr != pItem->_childList) {
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (nullptr != pChildItem) {
                TraversalItemToReferTree(pChildItem, cbCompare);
                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }
    }

    void TreeData::TraversalToReferTree(const std::function<ZwReturn(TreeBaseItem*)>& cbCompare)
    {
        if (!_pReferTree)
            return;

        _pReferTree->Reset();
        ZWASSERT(_pCachePrevItem == nullptr);
        TraversalItemToReferTree(&_root, cbCompare);

        TreeBaseItem* item = _pReferTree->GetFirstRootItem();
        if (nullptr != item) {
            _pReferTree->_itemIter.Init(item, 0);
            while (item->_childList)
                item = item->GetFirstChildItem();
            _pReferTree->SeclectItem(item, TRUE);
        }
    }

    TreeReferItem* TreeData::GetReferTreeItemMem(TreeBaseItem* pItem)
    {
        if (IsReferTree())
        {
            return TreeReferItem::GetItemEx(
                _virtualBuf.CheckValidLenAppend(sizeof(TreeReferItem) + sizeof(list_head)), pItem);
        }
        return nullptr;
    }

    void TreeData::InsertReferItem(TreeBaseItem* pItem)
    {
        static TreeReferItem* cacheArr[128] = { 0 };

        int itemCount = 0;

        if (_pCachePrevItem) {
            while (_pCachePrevItem->GetLevel() > pItem->GetLevel())
                _pCachePrevItem = (TreeReferItem*)_pCachePrevItem->_ppParentItem;

            while (pItem->GetLevel() > 0) {
                if (pItem->GetLevel() > _pCachePrevItem->GetLevel()) {
                    cacheArr[itemCount++] = GetReferTreeItemMem(pItem);
                }
                else {
                    if (pItem == _pCachePrevItem->_pItem)
                        break;
                    cacheArr[itemCount++] = GetReferTreeItemMem(pItem);
                    _pCachePrevItem = (TreeReferItem*)_pCachePrevItem->_ppParentItem;
                }
                pItem = pItem->_ppParentItem;
            }
            for (int i = itemCount - 1; i >= 0; i--) {
                if (!_pCachePrevItem->_childList) {
                    _pCachePrevItem->_childList =
                        new (_virtualBuf.CheckValidLenAppend(sizeof(TreeItemList))) TreeItemList();
                }
                _pCachePrevItem =
                    (TreeReferItem*)_pCachePrevItem->InsertChildItemAfter(_pCachePrevItem, NULL, cacheArr[i], FALSE);
                _pCachePrevItem->SetExpanded(_pCachePrevItem, TRUE, FALSE);
            }
        }
        else {
            while (pItem->GetLevel() > 0) {
                cacheArr[itemCount++] = TreeReferItem::GetItemEx(
                    _virtualBuf.CheckValidLenAppend(sizeof(TreeReferItem) + sizeof(list_head)), pItem);
                pItem = pItem->_ppParentItem;
            }

            pItem = InsertRootItemAfter(NULL, cacheArr[itemCount - 1]);
            for (int i = itemCount - 2; i >= 0; i--) {
                if (!pItem->_childList) {
                    pItem->_childList = new (_virtualBuf.CheckValidLenAppend(sizeof(TreeItemList))) TreeItemList();
                }
                pItem = pItem->InsertChildItemAfter(pItem, NULL, cacheArr[i], FALSE);
                pItem->SetExpanded(pItem, TRUE, FALSE);
            }
            if (itemCount > 0)
            {
              _pCachePrevItem = cacheArr[0];
            }
        }
    }

    TreeBaseItem* TreeData::InsertReferChain(TreeBaseItem* item)
    {
        if (item == nullptr) {
            return nullptr;
        }

        std::list<TreeBaseItem*> items;
        GetPathItems(item, items);

        TreeBaseItem* parent = &_root;
        while (!items.empty()) {
            TreeBaseItem* findItem = nullptr;
            FilterOneItem(
                parent,
                [this, &items, &findItem](TreeBaseItem* p) {
                    if (p->GetRealItem() == *items.begin()) {
                        findItem = p;
                        return ZwReturn::ZwReturn_ExitRecur;
                    }
                    return ZwReturn::ZwReturn_Zero;
                },
                false, false);
            if (nullptr == findItem)
                break;
            parent = findItem;
            items.pop_front();
        }

        TreeReferItem* referItem = nullptr;
        if (parent && !items.empty()) {
            for (auto it : items) {
                referItem = TreeReferItem::GetItemEx(
                    _virtualBuf.CheckValidLenAppend(sizeof(TreeReferItem) + sizeof(list_head)), it);
                parent->InsertChildItemAfter(parent, NULL, referItem, TRUE);
                parent->SetExpanded(parent, TRUE);
                parent = referItem;
            }
        }

        return referItem;
    }

    void TreeData::TraversalItemToSetVisable(TreeBaseItem* pItem, const std::function<ZwReturn(TreeBaseItem*)>& cbCompare)
    {
        if (!pItem->_childList) {
            pItem->SetItemVisbale(pItem, cbCompare(pItem) > ZwReturn::ZwReturn_Zero);
        }
        else {
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (pChildItem) {
                TraversalItemToSetVisable(pChildItem, cbCompare);
                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }
    }

    void TreeData::TraversalToSetVisable(const std::function<ZwReturn(TreeBaseItem*)>& cbCompare)
    {
        _status.UnSetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);
        TraversalItemToSetVisable(&_root, cbCompare);
        _root.SetItemVisbale(GetFirstRootItem(), TRUE);
        _itemIter.Init(GetFirstRootItem(), 0);
        _status.SetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);
    }

    void TreeData::SaveToFile(wchar_t* szPath)
    {
        ZwFile file(szPath, L"wb");

        file.write(&_virtualBuf.CurItem()->_pAddress, 8);
        file.write(_virtualBuf.CurItem()->_pAddress, _virtualBuf.CurItem()->_len);
    }

    void TreeData::LoadFromFile(wchar_t* szPath)
    {
        _virtualBuf.Reset(FALSE);
        ZwFile file(szPath);
        intptr_t dddd;
        int fileLen = file.get_len();
        file.read(&dddd, 8);

        intptr_t diff = intptr_t(_virtualBuf.CurItem()->_pAddress - dddd);

        file.read(_virtualBuf.CheckValidLenAppend(fileLen - 4), fileLen - 4);
        _root._childList = (TreeItemList*)_virtualBuf.CurItem()->_pAddress;
        _root._childList->AdjustPtr(diff);
        TreeBaseItem* pChildItem = _root._childList->GetFirstItem();
        while (pChildItem) {
            pChildItem->_ppParentItem = &_root;
            _adjustListPtr(pChildItem, diff);
            pChildItem = _root._childList->GetNextItem(pChildItem);
        }

        _itemIter.Init(GetFirstRootItem(), 0);
        InvalidateDocWidth();
    }

    void TreeData::_adjustListPtr(TreeBaseItem* pItem, intptr_t diff)
    {
        pItem->_captionWidth = -1.f;
        if (pItem->_childList) {
            pItem->_childList = (TreeItemList*)((char*)pItem->_childList + diff);
            pItem->_childList->AdjustPtr(diff);
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (pChildItem) {
                pChildItem->_ppParentItem = pItem;
                _adjustListPtr(pChildItem, diff);
                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }
    }

    void TreeData::SetAllItemHeight(float height)
    {
        _setItemHeight(&_root, height);
        _itemIter.Init(GetFirstRootItem(), 0);
    }

    void TreeData::_setItemHeight(TreeBaseItem* pItem, float height)
    {
        int diff = height - pItem->_height;
        pItem->_height = height;
        if (pItem->IsVisable() && pItem->_level > 0)
        {
            pItem->_ppParentItem->AdjustChildHeight(diff);
        }
        if (pItem->_childList) {
            TreeBaseItem* pChildItem = pItem->_childList->GetFirstItem();
            while (pChildItem) {
                _setItemHeight(pChildItem, height);
                pChildItem = pItem->_childList->GetNextItem(pChildItem);
            }
        }
    }

    void TreeData::GetFullPathW(TreeBaseItem* pInItem, char delimiter, BOOL fullPath, ZwStringW& outPath)
    {
        ZwStringA outPathA;
        GetFullPath(pInItem, delimiter, fullPath, outPathA);
        outPath = ZW_UTF2W(outPathA);
    }

    void TreeData::GetFullPath(TreeBaseItem* pInItem, char delimiter, BOOL fullPath, ZwStringA& outPath)
    {
        if (!pInItem || pInItem->GetLevel() == 0)
        {
            outPath = {};
            return;
        }

        const TreeBaseItem* pItem = pInItem->GetRealItem();
        if (!_treeDataClient)
            return;

        std::stack<const TreeBaseItem*> itemStack;
        while (pItem) {
            if (pItem->GetLevel() == 0)
                break;
            itemStack.push(pItem);
            pItem = pItem->_ppParentItem;
        }
        while (itemStack.size() > 1) {
            if (!(itemStack.top()->GetFlag() & TREEITEM_SATTUS_IGNORE_TEXT))
            {
                if (!outPath.empty())
                {
                    outPath += delimiter;
                }
                outPath.append(_treeDataClient->GetItemText(itemStack.top()));
            }
            itemStack.pop();
        }
        if (fullPath)
        {
            if (!outPath.empty())
            {
                outPath += delimiter;
            }
            outPath.append(_treeDataClient->GetItemText(itemStack.top()));
        }
    }

    void TreeData::SetSubFolderAsRoot(TreeBaseItem* pItem, TreeBaseItem* pNewRoot)
    {
        if (!pItem || nullptr == pNewRoot)
            return;
        RestoreOrginRoot();
        _status.UnSetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);

        _backSubDirTreeItem = pItem;
        _backSubDirChildHeight = pItem->GetAllChildHeight();
        _backRootchildList = _root._childList;
        _backupLevel = pItem->GetLevel();


        pNewRoot->_childList = pItem->_childList;
        pNewRoot->_line_state = pItem->_line_state;
        pNewRoot->_level = 1;
        pNewRoot->ChangeChildParent(pNewRoot);

        TreeItemList* _childList = GetItemList();
        _root._height = 0;
        _root._childList = _childList;
        _root.InsertChildItemAfter(&_root, nullptr, pNewRoot);
        _root.SetItemVisbale(GetFirstRootItem(), TRUE);
        _status.SetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);
        _itemIter.Init(GetFirstRootItem(), 0);
        InvalidateDocWidth();
        if (_treeView)
            _treeView->InvalidateItemWidth(pNewRoot);
    }

    void TreeData::RestoreOrginRoot()
    {
        if (!_backSubDirTreeItem || !_backRootchildList)
            return;
        _status.UnSetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);

        _backSubDirTreeItem->_flags = GetFirstRootItem()->GetFlag();
        _backSubDirTreeItem->ChangeChildParent(_backSubDirTreeItem);
        _backSubDirTreeItem->SetLevel(_backSubDirTreeItem, _backupLevel);

        _root._childList = _backRootchildList;
        _backSubDirTreeItem->_ppParentItem->AdjustChildHeight(
            _backSubDirTreeItem->GetAllChildHeight() - _backSubDirChildHeight);
        _root.SetItemVisbale(GetFirstRootItem(), TRUE);
        _status.SetStatus(TreeData_Flag_DoModify_Callback | TreeData_Flag_Display);
        _itemIter.Init(GetFirstRootItem(), 0);
        InvalidateDocWidth();
        if (_treeView)
            _treeView->InvalidateItemWidth(_backSubDirTreeItem);

        _backSubDirTreeItem = nullptr;
        _backRootchildList = nullptr;
    }
}