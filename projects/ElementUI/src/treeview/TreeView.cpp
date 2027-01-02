#include "stdafx.h"
#include "TreeItemIterator.h"
#include "TreeView.h"
#include "TreeData.h"
#include "common/DropHelper.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"

namespace element_ui
{

namespace
{
constexpr float kDocRightPadding = 8.f;
} // namespace

TreeView::TreeView(TreeViewClient *client) : _client(client)
{
    set_on_scroll([this](point, bool /*h*/, bool vertical) {
        if (vertical)
            SyncFirstVisibleItem();
        if (nullptr != _client)
            _client->OnTreeScrolled();
    });
}

TreeView::~TreeView()
{
    _pTooltipPendingItem = nullptr;
    _pTooltipItem        = nullptr;
    cycfi::elements::tooltip::hide(GetId());
    ZwWeakPtr::Cancel();
}

// LRESULT TreeView::ProcessMessage(HWND window, UINT msg, WPARAM wParam, LPARAM lParam)
//{
//  switch (msg) {
//  case WM_MOUSEMOVE:
//    if (GetCaptureWindow())
//    {
//      break;
//    }
//    TrackMouse();
//    {
//      TreeViewNotifyType notifyItem;
//      notifyItem._rcClient = _rcClient;
//      int tmp = 0;
//      if (_treeData && (tmp = _treeData->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), notifyItem)) >= 0) {
//        ZwRect rcInvalid(0, 0, 0, 0);
//        if (_ppHoverItem != notifyItem._item) {
//          ZwRect rc;
//          // printf("_pHoverItem != notifyItem._pItem %x %x\n",_pHoverItem, notifyItem._pItem);
//          if (_ppHoverItem && _treeData->GetItemRect(_ppHoverItem, rc)) {
//            rcInvalid.UnionRect(rcInvalid, rc);
//          }
//          if (notifyItem._item && _treeData->GetItemRect(notifyItem._item, rc)) {
//            rcInvalid.UnionRect(rcInvalid, rc);
//          }
//          _ppHoverItem = notifyItem._item;
//          _curHitPos   = tmp;
//        } else if (_curHitPos != tmp && notifyItem._item) {
//          _curHitPos = tmp;
//          _treeData->GetItemRect(notifyItem._item, rcInvalid);
//        }
//        if (!rcInvalid.IsRectEmpty()) {
//          ::InvalidateRect(_window, rcInvalid, FALSE);
//        }
//      }
//      if (_status.GetStatus(TREELISTVIEW_STATUS_LBDOWN)) {
//        ProcessDragDrop();
//      }
//    }
//    break;
//  case WM_SIZE:
//    _editWidget.SetWidgetRegion(0, 0, 200, 25);
//    UpdateView(NULL, TRUE);
//    break;
//  //case WM_VSCROLL: OnVScroll(wParam, lParam); break;
//  //case WM_HSCROLL: OnHScroll(wParam, lParam); break;
//  case WM_RBUTTONDOWN: {
//    TreeViewNotifyType notifyItem;
//    notifyItem._rcClient = _rcClient;
//    if (_treeData && _treeData->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), notifyItem) >= 0) {
//      if (!(0x80 & ::GetKeyState(VK_CONTROL))) {
//        std::vector<TreeBaseItem *> &selItems = GetSelectItems();
//        auto it = std::find(selItems.begin(), selItems.end(), notifyItem._item);
//        if (it == selItems.end()) {
//          DoSelectItem(notifyItem, true);
//        }
//      }
//      Notify(TreeviewNotify_RButtonDown, notifyItem);
//    }
//  }
//    return 0;
//    break;
//
//  case WM_MOUSELEAVE:
//    if (_ppHoverItem) {
//      ZwRect rc;
//      if (_treeData->GetItemRect(_ppHoverItem, rc)) {
//        ::InvalidateRect(_window, rc, FALSE);
//      }
//      _ppHoverItem = NULL;
//      _curHitPos   = -1;
//    }
//    break;
//
//  case WM_LBUTTONDOWN: {
//    ShowEditBox(FALSE);
//    SetFocus(_window);
//    SetCapture(_window);
//    TreeViewNotifyType notifyItem;
//    notifyItem._rcClient = _rcClient;
//    if (_treeData && _treeData->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), notifyItem) >= 0) {
//      if (!(0x80 & ::GetKeyState(VK_CONTROL))) {
//        DoSelectItem(notifyItem, true);
//      }
//      Notify(TreeviewNotify_LButtonDown, notifyItem);
//      _status.SetStatus(TREELISTVIEW_STATUS_LBDOWN);
//    }
//  } break;
//
//  case ZwBaseWndMsg_DpiChange: {
//    OnDpiChange();
//  } break;
//
//  case WM_LBUTTONUP: {
//    TreeViewNotifyType notifyItem;
//     notifyItem._rcClient = _rcClient;
//    if (_treeData && _treeData->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), notifyItem) >= 0) {
//      if (0x80 & ::GetKeyState(VK_CONTROL)) {
//        DoSelectItem(notifyItem, false);
//      }
//    }
//    ReleaseCapture();
//    _status.UnSetStatus(TREELISTVIEW_STATUS_LBDOWN);
//  } break;
//  case WM_LBUTTONDBLCLK: {
//    ShowEditBox(FALSE);
//    SetFocus(_window);
//    TreeViewNotifyType notifyItem;
//     notifyItem._rcClient = _rcClient;
//    if (_treeData && _treeData->HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), notifyItem) >= 0) {
//      if (!(0x80 & ::GetKeyState(VK_CONTROL))) {
//        DoSelectItem(notifyItem, TRUE);
//      }
//      Notify(TreeviewNotify_LButtonDoubleClick, notifyItem);
//    }
//  } break;
//  case WM_DESTROY: SetWindowLongPtr(_window, GWLP_USERDATA, 0); break;
//
//  case WM_ERASEBKGND: return TRUE; break;
//
//  case WM_KEYDOWN: {
//    TreeViewNotifyType notifyItem;
//    notifyItem._rcClient = _rcClient;
//    if (_treeData) {
//      notifyItem._wParam = wParam;
//      notifyItem._lParam = lParam;
//      if (ZwReturn::ZwReturn_Success == Notify(TreeviewNotify_KeyDown, notifyItem)) {
//        break;
//      }
//    }
//  }
//    switch (wParam) {
//    case VK_PRIOR: ScrollPageUp(); break;
//    case VK_NEXT: ScrollPageDown(); break;
//
//    case VK_UP: SelectNeighborItem(FALSE); break;
//    case VK_DOWN: SelectNeighborItem(TRUE); break;
//
//    case VK_LEFT: ExpandSelectItem(FALSE); break;
//    case VK_RIGHT: ExpandSelectItem(TRUE); break;
//
//    case VK_F2:
//      if (!_selItems.empty()) {
//        SetItemEdit(_selItems[0],true);
//      }
//      break;
//
//    case VK_RETURN:
//      if (GetFocus() == _editWidget._hWnd && _pEditItem) {
//        TreeViewNotifyType notifyItem;
//        wchar_t buffer[1024];
//        GetWindowText(_editWidget._hWnd,buffer, 1023);
//        notifyItem._item = _pEditItem;
//        notifyItem.text = ZW_W2UTF(buffer);
//        if (Notify(TreeviewNotify_SetitemText, notifyItem) > ZwReturn::ZwReturn_Zero) {
//          ShowEditBox(FALSE);
//        }
//      }
//      break;
//    }
//
//    break;
//  case WM_TIMER: {
//    DWORD dwTicket = GetTickCount();
//    std::vector<ZwGifImageTreeItem *>::iterator iter = _vectGifTreeListItem.begin();
//    while (iter != _vectGifTreeListItem.end()) {
//      (*iter)->OnTimer(dwTicket);
//      ++iter;
//    }
//  } break;
//  }
//
//  return DefWindowProc(_window, msg, wParam, lParam);
//}

void TreeView::OnDpiChange()
{
    if (!_treeData)
        return;

    SetLineColHeight();
    _treeData->SetAllItemHeight(itemHeight_);

    // SetScroll(_treeData->GetTreeListHeight(), GetVScrollLine()*itemHeight_, TRUE);
}

void TreeView::set_region(const rect &val)
{
  element::set_region(val);
}

// void TreeView::ShowEditBox(BOOL show)
//{
//  if (show && !_status.GetStatus(TREELISTVIEW_STATUS_SHOWEDITBOX)) {
//    ShowWindow(_editWidget._hWnd, SW_SHOW);
//    ::SendMessage(_editWidget._hWnd, EM_SETSEL, 0, -1);
//    _status.SetStatus(TREELISTVIEW_STATUS_SHOWEDITBOX);
//  }
//  if (!show && _status.GetStatus(TREELISTVIEW_STATUS_SHOWEDITBOX)) {
//    ShowWindow(_editWidget._hWnd, SW_HIDE);
//    _status.UnSetStatus(TREELISTVIEW_STATUS_SHOWEDITBOX);
//  }
//}

void TreeView::CreateTreeView(HWND hWndParent, HINSTANCE hInstance)
{
    // CreateWin(ZMTREEVIEW_CLASS, hWndParent, CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS,
    //  WS_CHILD | WS_CLIPSIBLINGS | WS_VISIBLE /*| WS_VSCROLL | WS_HSCROLL*/, 0, hInstance, nullptr);
    ///*SetMsgProc(std::bind(&TreeView::MessageProcess, this, std::placeholders::_1,
    //  std::placeholders::_2, std::placeholders::_3, std::placeholders::_4));*/

    //_dropTarget = std::make_unique<ZwDropTarget>(_window);

    // SetLineColHeight();

    //_editWidget._text.Empty();
    //_editWidget.CreateWidget(_window, WS_CHILD /*  | WS_VISIBLE*/);
    //_editWidget._msgBinder.bindfun(this, &TreeView::ProcessEditMessage);
}

void TreeView::SetLineColHeight()
{
    ZwSize fontSize;
    /* auto fontFace =
       ZwBaseGetThemeMgr()->GetThemeResourceGdiFont(ZwThemeResourceType_GdiNomalFont, GetScaleFactor());*/
    /* if (nullptr != fontFace) {
       fontSize.cy = fontFace->GetFontLineHeight();
       fontSize.cx = fontFace->GetFontWidth();
     }*/

    // SetItemHeight(fontSize.cy + 1);
    fontSize.cy += 1;
    // SetLineColSize(fontSize);
}

void TreeView::UpVertScrollBar(BOOL bRedraw)
{
    if (!_treeData)
        return;

    SCROLLINFO si = {sizeof(si)};
    si.fMask      = SIF_ALL | SIF_DISABLENOSCROLL;

    /* if (_treeData->GetTreeListHeight() > _rcClient.Height()) {
       if (-_treeData->_viewPort.y + _rcClient.Height() > _treeData->GetTreeListHeight()) {
         _treeData->_viewPort.y = -(_treeData->GetTreeListHeight() - _rcClient.Height());
       }
     } else {
       _treeData->_viewPort.y = 0;
     }

     si.nPos  = -_treeData->_viewPort.y;
     si.nPage = _rcClient.Height();
     si.nMin  = 0;
     si.nMax  = _treeData->GetTreeListHeight() - 1;*/

    /*if (nullptr == _client ||
        !_client->OnSetScrollInfo(_treeData->GetTreeListHeight(), -_treeData->_viewPort.y, TRUE)) {
      SetScrollInfo(_window, SB_VERT, &si, bRedraw);
    }*/
    // SetScroll(_treeData->GetTreeListHeight(), -_treeData->_viewPort.y, TRUE);
    // SetScrollInfo(_window, SB_VERT, &si, bRedraw);
}

void TreeView::UpHorzScrollBar(int docWidth)
{
    if (!_treeData)
        return;

    /* SCROLLINFO si = {sizeof(si)};
     si.fMask      = SIF_ALL | SIF_DISABLENOSCROLL;

     si.nPos  = -_treeData->_viewPort.x;
     si.nPage = _rcClient.Width();
     si.nMin  = 0;
     si.nMax  = _treeData->_docWidth - 1;
     SetScrollInfo(_window, SB_HORZ, &si, bRedraw);
     ::InvalidateRect(_window, _rcClient, FALSE);*/

    // SetScroll(_treeData->_docWidth, -_treeData->_viewPort.x, FALSE);
}

float TreeView::GetDocHeight() const
{
    if (_treeData) {
        return _treeData->GetTreeListHeight();
    }
    return 0.f;
}

TreeBaseItem *TreeView::GetFirstSelectItem()
{
    TreeBaseItem *pRet = nullptr;
    if (!_selItems.empty()) {
        pRet = _selItems[0];
    }

    return pRet;
}

void TreeView::ScrollLineDown()
{
    /* if (!_treeData)
       return;

     TreeBaseItem *ppItem = _treeData->_itemIter.GetCurrentItem();

     int height = ppItem->GetHeight();
     height     = _checkScrollPos(FALSE, height);
     if (height > 0) {
       ScrollViewToPos(height - _treeData->_viewPort.y);
     } else if (nullptr != _client) {
       _client->OnNeedMoreData(_treeData, FALSE);
     }*/
}

void TreeView::ScrollLineUp()
{
    if (!_treeData)
        return;

    /*TreeItemIterator &it2 = _treeData->GetItemIterator();
    TreeItemIterator itemIt(it2);

    TreeBaseItem *ppItem = itemIt.GetPrevLogicItem();
    if (ppItem) {
      int height = ppItem->GetHeight();
      height     = _checkScrollPos(TRUE, height);
      if (height > 0) {
        ScrollViewToPos(-_treeData->_viewPort.y - height);
      }
    } else if (_treeData->_viewPort.y < 0) {
      ScrollViewToPos(0);
    } else if (nullptr != _client) {
      _client->OnNeedMoreData(_treeData, TRUE);
    }*/
}

int TreeView::_checkScrollPos(BOOL bUp, int len)
{
    int ret = 0;
    // if (bUp) {
    //  ret = -_treeData->_viewPort.y;
    //  if (ret > 0) {
    //    if (ret > len)
    //      ret = len;
    //  }
    //} else {
    //  //ret = _treeData->GetTreeListHeight() + _treeData->_viewPort.y - _rcClient.Height() - 1;
    //  if (ret > 0) {
    //    if (ret > len)
    //      ret = len;
    //  }
    //}

    return ret;
}

// void TreeView::ScrollPageDown()
//{
//  if (!_treeData)
//    return;
//
//  int hight = _checkScrollPos(FALSE, _rcClient.Height());
//  if (hight > 0) {
//    _treeData->_viewPort.y -= hight;
//    UpVertScrollBar(TRUE);
//    _treeData->_adjustFirstVisableLineOnMove();
//    ::InvalidateRect(_window, _rcClient, FALSE);
//  }
//}
//
// void TreeView::ScrollPageUp()
//{
//  if (!_treeData)
//    return;
//
//  int hight = _checkScrollPos(TRUE, _rcClient.Height());
//  if (hight > 0) {
//    _treeData->_viewPort.y += hight;
//    UpVertScrollBar(TRUE);
//    _treeData->_adjustFirstVisableLineOnMove();
//    ::InvalidateRect(_window, _rcClient, FALSE);
//  }
//}
// void TreeView::OnScrollView(int toPos, bool isVert)
//{
//  if (isVert) {
//    ScrollViewToPos(toPos);
//  } else {
//    ScrollViewToHorzPos(toPos);
//  }
//  SetItemEdit(_pEditItem, false);
//
//}

// void TreeView::ScrollLines(int lines)
//{
//  if (!_treeData || !_treeData->IsInit())
//    return;
//
//  if (lines < 0) {
//    ScrollLineUp();
//  } else {
//    ScrollLineDown();
//  }
//}

// void TreeView::UpdateHScrollOnVScrollChange()
//{
//  if (nullptr == _treeData) {
//    return;
//  }
//  ZwMemoryDC *p =ZwBaseGetGlobalData()->GetMemDC(_window);
//  if (nullptr != p)
//  {
//    auto fontFace = ZwBaseGetThemeMgr()->GetThemeResourceGdiFont(ZwThemeResourceType_GdiNomalFont,
//    GetScaleFactor()); SelectObject(p->GetHdc(), *fontFace);
//
//    int docWidth = _treeData->GetCurrentDocWidth(p->GetHdc(),_rcClient.Width(), _rcClient.Height());
//    SetScroll(docWidth, -_treeData->_viewPort.x, FALSE);
//    if (!IsScrollBarValid(false))
//    {
//      if (_treeData->_viewPort.x != 0)
//      {
//        _treeData->_viewPort.x = 0;
//        Invalidate(&_rcClient);
//      }
//    }
//  }
//}

// void TreeView::ScrollViewToHorzPos(int nPos)
//{
//  if (nullptr == _treeData) {
//    return;
//  }
//
//  ::InvalidateRect(_window, _rcClient, FALSE);
//  _treeData->_viewPort.x = -nPos;
//  SetScroll(-1, nPos, FALSE);
//}

// void TreeView::ScrollViewToPos(int nPos)
//{
//  if (nullptr == _treeData) {
//    return;
//  }
//  int curScrollPos = GetVScrollPos();
//  int scrollPos = AdjustVScrollPosByLineCol(nPos);
//  if (curScrollPos != scrollPos) {
//    ZwRect rcText = _rcClient;
//    ZwRect rcInvalid;
//    ScrollWindowEx(_window, 0, -(_treeData->_viewPort.y + scrollPos), &rcText, &rcText, NULL, &rcInvalid, 0);
//
//    if (!rcInvalid.IsRectEmpty()) {
//      ::InvalidateRect(_window, rcInvalid, FALSE);
//    }
//    _treeData->_viewPort.y = -scrollPos;
//    _treeData->_adjustFirstVisableLineOnMove();
//  }
//  SetScroll(-1, nPos, TRUE);
//
//  // printf("_viewPort ------ %d -- %d\n",_pTreeListData->GetTreeListHeight(),_pTreeListData->_iter->GetHeight());
//}

// LRESULT TreeView::OnVScroll(WPARAM wParam, LPARAM lParam)
//{
//  int nSBCode = LOWORD(wParam);
//
//  SCROLLINFO si = {sizeof(si), SIF_TRACKPOS};
//  GetScrollInfo(_window, SB_VERT, &si);
//
//  int nPos = si.nTrackPos;
//  if (!_treeData)
//    return 0;
//
//  switch (nSBCode) {
//  case SB_THUMBPOSITION:
//  case SB_THUMBTRACK: ScrollViewToPos(nPos); break;
//  case SB_TOP: break;
//  case SB_BOTTOM: break;
//  case SB_LINEUP: ScrollLineUp(); break;
//  case SB_LINEDOWN: ScrollLineDown(); break;
//  case SB_PAGEDOWN: ScrollPageDown(); break;
//  case SB_PAGEUP: ScrollPageUp(); break;
//  case SB_ENDSCROLL: break;
//  }
//  return 0;
//}
//
// LRESULT TreeView::OnHScroll(WPARAM wParam, LPARAM lParam)
//{
//  int nSBCode = LOWORD(wParam);
//
//  SCROLLINFO si = {sizeof(si), SIF_TRACKPOS};
//  GetScrollInfo(_window, SB_HORZ, &si);
//
//  int nPos = si.nTrackPos;
//  if (!_treeData)
//    return 0;
//
//  switch (nSBCode) {
//  case SB_THUMBPOSITION:
//  case SB_THUMBTRACK:
//    _treeData->_viewPort.x = -nPos;
//    UpHorzScrollBar(TRUE);
//    break;
//  case SB_TOP: break;
//
//  case SB_BOTTOM: break;
//
//  case SB_LINERIGHT:
//    if (-_treeData->_viewPort.x + _rcClient.Width() < _treeData->_docWidth - 1) {
//      _treeData->_viewPort.x -= 10;
//      if (-_treeData->_viewPort.x + _rcClient.Width() > _treeData->_docWidth) {
//        _treeData->_viewPort.x = _rcClient.Width() - _treeData->_docWidth;
//      }
//      UpHorzScrollBar(TRUE);
//    }
//    break;
//
//  case SB_LINELEFT:
//    if (_treeData->_viewPort.x < 0) {
//      _treeData->_viewPort.x += 10;
//      if (_treeData->_viewPort.x > 0) {
//        _treeData->_viewPort.x = 0;
//      }
//      UpHorzScrollBar(TRUE);
//    }
//    break;
//  }
//  return 0;
//}

void TreeView::SetTreeData(TreeData *treeData)
{
    if (_treeData != treeData) {
        if (_treeData) {
            _treeData->SetDisplay(FALSE);
        }
        if (treeData) {
            _treeData = treeData;
            treeData->SetTreeView(this);
            treeData->SetDisplay(TRUE);
        }
    }
    _ppHoverItem         = NULL;
    _pTooltipItem        = NULL;
    _pTooltipPendingItem = NULL;
    _pEditItem           = NULL;
    // The rows the drag state points at belong to the data source being replaced.
    _dragItem            = NULL;
    _pDropItem           = NULL;
    _dropPaths.clear();
    cycfi::elements::tooltip::hide(GetId());
    _selItems.clear();
    halign(0.0);
    InvalidateDocWidth();
    // UpdateView(NULL, TRUE);
}

// void TreeView::UpdateView(RECT *pRc, BOOL bUpScrolbar)
//{
//  if (!pRc)
//    pRc = &_rcClient;
//  ::InvalidateRect(_window, pRc, FALSE);
//  if (_treeData) {
//    if (bUpScrolbar) {
//      UpVertScrollBar(TRUE);
//      UpHorzScrollBar(TRUE);
//    }
//    _treeData->_adjustFirstVisableLineOnMove();
//  }
//  // OutputDebugStringW(L"ZmTreeListView::UpdateView\n");
//}

void TreeView::OnDeleteItem(TreeBaseItem *ppItem)
{
    TreeBaseItem *ppTmp = _ppHoverItem;

    if (TreeBaseItem::IsEqualOrUnderBranch(_ppHoverItem, ppItem)) {
        _ppHoverItem = NULL;
    }
    if (TreeBaseItem::IsEqualOrUnderBranch(_pTooltipPendingItem, ppItem)) {
        _pTooltipPendingItem = NULL;
    }
    if (TreeBaseItem::IsEqualOrUnderBranch(_pTooltipItem, ppItem)) {
        _pTooltipItem = NULL;
        cycfi::elements::tooltip::hide(GetId());
    }

    DelSelectItem(ppItem);
    // Invalidate(nullptr, false);
}

void TreeView::DelSelectItem(TreeBaseItem *ppItem)
{
    std::vector<TreeBaseItem *>::iterator it;

    for (it = _selItems.begin(); it != _selItems.end();) {
        if (TreeBaseItem::IsEqualOrUnderBranch(*it, ppItem)) {
            it = _selItems.erase(it);
        } else {
            it++;
        }
    }
}

BOOL TreeView::MakeVisable(TreeBaseItem *ppItem)
{
    ZwRect rc;
    ZwRect rcInvalid(0, 0, 0, 0);
    BOOL ret = FALSE;

    // if (_treeData->GetItemRect(ppItem, rc)) {
    //  if (rc.top < 0) {
    //    ScrollViewToPos(-_treeData->_viewPort.y + rc.top);
    //    rc.OffsetRect(0, rc.top);
    //    ret = TRUE;
    //  } else if (rc.bottom > _rcClient.bottom && !_rcClient.IsRectEmpty()) {
    //    ScrollViewToPos(-_treeData->_viewPort.y + (rc.bottom - _rcClient.bottom));
    //    rc.OffsetRect(0, _rcClient.bottom - rc.bottom);
    //    ret = TRUE;
    //  }

    //  rcInvalid.UnionRect(rcInvalid, rc);
    //}
    // if (!rcInvalid.IsRectEmpty()) {
    //  // rcInvalid.IntersectRect(rcInvalid, _rcClient);
    //  ::InvalidateRect(_window, rcInvalid, FALSE);
    //}
    return ret;
}

BOOL TreeView::DoSelectItem(TreeViewNotify &notifyItem, BOOL clearOther)
{
    BOOL bRet = FALSE;
    if (!notifyItem._item)
        return bRet;
    if (!(notifyItem._item->_flags & TREEITEM_SATTUS_CAN_BESECLECT))
        return bRet;

    std::vector<TreeBaseItem *>::iterator it;

    bRet = MakeVisable(notifyItem._item);

    if (clearOther) {
        rect rcInvalid;
        rect rc;
        for (it = _selItems.begin(); it != _selItems.end(); it++) {
            if (_treeData->GetItemRect((*it), rc)) {
                rcInvalid = rcInvalid.merge(rc);
            }
        }
        _selItems.clear();
        _selItems.push_back(notifyItem._item);
    } else {
        auto it = std::find(_selItems.begin(), _selItems.end(), notifyItem._item);
        if (it != _selItems.end())
            _selItems.erase(it);
        else {
            _selItems.push_back(notifyItem._item);
        }
    }
    Notify(TreeViewNotifyType_SelectItem, notifyItem);
    Invalid();
    return bRet;
}

BOOL TreeView::ClearSelectItem(BOOL redraw)
{
    rect rc;
    rect rcInvalid;

    for (std::vector<TreeBaseItem *>::iterator it = _selItems.begin(); it != _selItems.end(); it++) {
        if (redraw && _treeData->GetItemRect((*it), rc)) {
            rcInvalid = rcInvalid.merge(rc);
        }
    }
    _selItems.clear();
    if (!rcInvalid.is_empty()) {
        //::InvalidateRect(_window, rcInvalid, FALSE);
    }

    return TRUE;
}

void TreeView::ExpandSelectItem(BOOL bExpand)
{
    if (!_selItems.empty()) {
        TreeBaseItem *ppItem = _selItems[0];

        if (bExpand) {
            TreeBaseItem::SetExpanded(ppItem, bExpand);
        } else {
            if (!ppItem->_childList) {
                if (ppItem->GetLevel() > 0) {
                    ppItem = ppItem->_ppParentItem;
                    TreeBaseItem::SetExpanded(ppItem, FALSE);
                    DoSelectItem(ppItem, TRUE);
                }
            } else {
                TreeBaseItem::SetExpanded(ppItem, bExpand);
            }
        }
    }
}

TreeData *TreeView::GetReferTree()
{
    if (nullptr != _treeData) {
        return _treeData->GetReferTree();
    }
    return nullptr;
}

TreeData *TreeView::GetOriginTree()
{
    if (nullptr != _treeData) {
        return _treeData->GetOriginTree();
    }
    return nullptr;
}

bool TreeView::IsDisplayReferTree()
{
    if (nullptr != _treeData) {
        return _treeData->IsReferTree();
    }
    return false;
}

void TreeView::SelectNeighborItem(context const& ctx,BOOL bNextItem)
{
    TreeViewNotify notifyItem;

    SyncFirstVisibleItem();

    TreeItemIterator &it2 = _treeData->GetItemIterator();
    BOOL viewScrolled     = FALSE;
    TreeItemIterator itemIt(it2);

    if (!_selItems.empty()) {
        TreeBaseItem *ppItem = _selItems[0];
        itemIt.GoToItem(ppItem);

        while (1) {
            if (bNextItem) {
                notifyItem._item = itemIt.GetNextLogicItem();
            } else {
                notifyItem._item = itemIt.GetPrevLogicItem();
            }
            if (!notifyItem._item || (notifyItem._item->_flags & TREEITEM_SATTUS_CAN_BESECLECT))
                break;
        }

        if (notifyItem._item) {
            viewScrolled = DoSelectItem(notifyItem, TRUE);
            // Follow the selection vertically only: scrolling horizontally per
            // row made the bar jump while walking the list.
            _ensureItemVertVisible(notifyItem._item);
        }
    }
    ctx.view.refresh(_region);
}

void TreeView::DoSelectItem(TreeBaseItem *ppItem, BOOL clearOther)
{
    if (!ppItem)
        return;

    TreeViewNotify notifyItem;
    notifyItem._item = ppItem;
    DoSelectItem(notifyItem, clearOther);
}

int TreeView::GetEffectFlags(TreeBaseItem *pItem)
{
    int ret = 0;
    if (pItem == _ppHoverItem) {
        ret |= TREEITEM_EFFECT_HIGHLIGHT;
    }
    if (std::find(_selItems.begin(), _selItems.end(), pItem) != _selItems.end()) {
        ret |= TREEITEM_EFFECT_SECLECT;
    }

    return ret;
}

void TreeView::Invalid()
{
    auto view_ = get_view();
    if (nullptr != view_)
    {
        view_->refresh(_region);
    }
}

// int TreeView::SetItemEdit(TreeBaseItem *pItem, bool changeEditText)
//{
//  if (nullptr == pItem)
//  {
//    return 0;
//  }
//
//  ZwRect rc;
//  TreeViewNotifyType notifyItem;
//  notifyItem._item = pItem;
//  _treeData->GetItemRect(pItem, rc);
//  rc.right = _rcClient.right;
//  Notify(TreeviewNotify_GetItemText, notifyItem);
//  rc.left           = notifyItem._rc.left;
//
//  if (changeEditText)
//  {
//    _editWidget._text = ZW_UTF2W(notifyItem.text);
//    SetWindowText(_editWidget._hWnd, _editWidget._text.GetBuffer());
//  }
//
//  ShowWindow(_editWidget._hWnd, SW_SHOW);
//  _editWidget.SetWidgetRegion(rc.left, rc.top, rc.Width(), rc.Height());
//  ::MoveWindow(_editWidget._hWnd, rc, FALSE);
//  ShowEditBox(TRUE);
//  SetFocus(_editWidget._hWnd);
//  _pEditItem = pItem;
//  return 0;
//}

view_limits TreeView::limits(context const &ctx) const
{
    return full_limits;
}

point TreeView::get_doc_range()
{
    if (!_treeData)
        return {0.0, 0.0};

    double width  = GetDocWidth();
    double height = GetDocHeight();
    const double barWidth = scrollbar_width();

    // A visible scrollbar reduces the space available to the other one. Force
    // the second bar when the content only overflows because of the first.
    const bool hasV = height > _region.height();
    const bool hasH = width > _region.width();
    if (barWidth > 0.0) {
        if (hasV && width > _region.width() - barWidth && width <= _region.width())
            width = _region.width() + 1.0;
        if (hasH && height > _region.height() - barWidth && height <= _region.height())
            height = _region.height() + 1.0;
    }

    return {width, height};
}

void TreeView::InvalidateDocWidth()
{
    if (_treeData)
        _treeData->InvalidateDocWidth();
}

void TreeView::InvalidateItemWidth(TreeBaseItem* item)
{
    if (!item)
        return;
    TreeBaseItem* realItem = item->GetRealItem();
    if (realItem)
        realItem->_captionWidth = -1.f;
    InvalidateDocWidth();
}

void TreeView::SetClient(TreeViewClient* client)
{
    _client = client;
    InvalidateDocWidth();
}

float TreeView::MeasureItemCaptionWidth(TreeBaseItem* item)
{
    if (!item || !_client)
        return 0.f;

    TreeBaseItem* realItem = item->GetRealItem();
    if (!realItem)
        realItem = item;
    if (realItem->_captionWidth >= 0.f)
        return realItem->_captionWidth;

    TreeViewNotify notifyItem;
    notifyItem._item = item;
    notifyItem._rc   = rect{0.0, 0.0, 0.0, itemHeight_};
    const rect itemRegion = _client->GetItemDrawRegion(notifyItem);
    realItem->_captionWidth = static_cast<float>(std::max(0.0, itemRegion.right));
    return realItem->_captionWidth;
}

float TreeView::GetDocWidth()
{
    if (!_treeData)
        return 0.f;
    if (!_treeData->IsDocWidthDirty())
        return _docWidth;

    _docWidth = 0.f;
    if (_client != nullptr) {
        TreeBaseItem* first = _treeData->GetFirstRootItem();
        while (first && (first->_flags & TREEITEM_SATTUS_HIDE))
            first = TreeBaseItem::GetNextItem(first);

        if (first != nullptr) {
            TreeItemIterator it(_treeData->GetItemIterator());
            it.Init(first, 0);
            for (TreeBaseItem* item = it.GetCurrentItem(); item != nullptr;
                 item = it.GetNextLogicItem()) {
                const float right = (item->GetLevel() - 1) * kTreeItemIndent +
                                    MeasureItemCaptionWidth(item) + kDocRightPadding;
                if (right > _docWidth)
                    _docWidth = right;
            }
        }
    }

    _treeData->ClearDocWidthDirty();
    return _docWidth;
}

void TreeView::SyncFirstVisibleItem()
{
    if (!_treeData || _region.height() <= 0.0)
        return;

    TreeBaseItem* first = _treeData->GetFirstRootItem();
    while (first && (first->_flags & TREEITEM_SATTUS_HIDE))
        first = TreeBaseItem::GetNextItem(first);
    if (!first)
        return;

    TreeItemIterator& it = _treeData->GetItemIterator();
    if (!it.IsInit())
        it.Init(first, 0);

    TreeBaseItem* item = it.GetCurrentItem();
    if (!item || !item->IsVisableInTree()) {
        it.Init(first, 0);
        item = first;
    }

    const float targetY = static_cast<float>(GetScrollPos().y);

    while (item) {
        if (it.CurItemHeight() + item->GetHeight() > targetY)
            break;
        TreeBaseItem* next = it.GetNextLogicItem();
        if (!next)
            break;
        item = next;
    }

    while (item && it.CurItemHeight() > targetY) {
        TreeBaseItem* prev = it.GetPrevLogicItem();
        if (!prev)
            break;
        item = prev;
    }
}

rect TreeView::_contentRect()
{
    const double right = std::max<double>(_region.left,
        _region.right - get_v_scroll_width());
    const double bottom = std::max<double>(_region.top,
        _region.bottom - get_h_scroll_width());
    return rect{_region.left, _region.top, right, bottom};
}

int TreeView::_getScrollableLines() const
{
    if (!_treeData)
        return 0;

    const float lineHeight = itemHeight_ > 0.f ? itemHeight_ : 20.f;
    // get_h_scroll_width() is non-const, but only reads the current scroll range.
    const float hBar = const_cast<TreeView*>(this)->get_h_scroll_width();
    const float contentHeight = static_cast<float>(std::max(0.0, _region.height() - hBar));
    const int total = static_cast<int>(std::round(_treeData->GetTreeListHeight() / lineHeight));
    const int page  = static_cast<int>(contentHeight / lineHeight);
    return std::max(0, total - page);
}

bool TreeView::_scrollHorzPixels(float pixels, context const& ctx)
{
    if (pixels == 0.f)
        return false;

    const rect content = _contentRect();
    if (content.width() <= 0.f)
        return false;

    const float span = static_cast<float>(GetDocWidth() - content.width());
    if (span <= 0.f)
        return false;

    double pos = get_h_scroll_pos() + static_cast<double>(pixels) / span;
    pos = std::min(1.0, std::max(0.0, pos));
    if (pos == get_h_scroll_pos())
        return false;

    set_h_position(pos);
    ctx.view.refresh(_region);
    return true;
}

void TreeView::_ensureItemHorzVisible(TreeBaseItem* item)
{
    if (!item || !_client)
        return;

    const rect content = _contentRect();
    const float avail = static_cast<float>(content.width());
    if (avail <= 0.f)
        return;

    const float span = static_cast<float>(GetDocWidth() - avail);
    if (span <= 0.f)
        return;

    const double itemLeft = (item->GetLevel() - 1) * kTreeItemIndent;
    TreeViewNotify notifyItem;
    notifyItem._item = item;
    notifyItem._rc   = rect{itemLeft, 0.0, itemLeft, itemHeight_};
    const rect itemRegion = _client->GetItemDrawRegion(notifyItem);

    const double scrollX = GetScrollPos().x;
    double target = scrollX;
    if (itemLeft < scrollX)
        target = itemLeft;
    else if (itemRegion.right > scrollX + avail)
        target = itemRegion.right - avail;
    else
        return;

    target = std::min<double>(span, std::max(0.0, target));
    if (target == scrollX)
        return;

    set_h_position(target / span);
    Invalid();
}

void TreeView::_ensureItemVertVisible(TreeBaseItem* item)
{
    if (!item || !_treeData)
        return;

    const rect content = _contentRect();
    if (content.height() <= 0.f)
        return;

    rect rc;
    if (!_treeData->GetItemRect(item, rc))
        return;

    // Same span GetScrollPos() maps the vertical position over.
    const float lineHeight = itemHeight_ > 0.f ? itemHeight_ : 20.f;
    const float span = lineHeight * static_cast<float>(_getScrollableLines());
    if (span <= 0.f)
        return;

    const double scrollY = GetScrollPos().y;
    double target = scrollY;
    if (rc.top < scrollY)
        target = rc.top;
    else if (rc.bottom > scrollY + content.height())
        target = rc.bottom - content.height();
    else
        return;

    target = std::min<double>(span, std::max(0.0, target));
    if (target == scrollY)
        return;

    set_v_position(target / span, false);
    Invalid();
}

bool TreeView::scroll(context const& ctx, point dir, point p)
{
    double dx = dir.x;
    // The Windows host reports only the vertical wheel; map Shift+wheel to
    // horizontal scrolling here.
    if (dx == 0.0 && dir.y != 0.0 && ctx.raw_msg != nullptr &&
        ctx.raw_msg->msg == WM_MOUSEWHEEL &&
        (GET_KEYSTATE_WPARAM(static_cast<WPARAM>(ctx.raw_msg->wp)) & MK_SHIFT))
    {
        dx = -dir.y;
    }

    if (dx != 0.0) {
        const float step = (itemHeight_ > 0.f ? itemHeight_ : 20.f) * 3.f;
        return _scrollHorzPixels(static_cast<float>(dx * step), ctx);
    }

    return scroller_base::scroll(ctx, dir, p);
}

bool TreeView::key(context const& ctx, key_info k)
{
    if (k.action == key_action::press || k.action == key_action::repeat)
    {
        if ((k.modifiers & mod_shift) &&
            (k.key == key_code::left || k.key == key_code::right))
        {
            const float step = (itemHeight_ > 0.f ? itemHeight_ : 20.f) * 3.f;
            return _scrollHorzPixels(k.key == key_code::right ? step : -step, ctx);
        }

        if (k.key == key_code::up)
        {
            SelectNeighborItem(ctx,FALSE);
            return true;
        }

        if (k.key == key_code::down)
        {
            SelectNeighborItem(ctx, TRUE);
            return true;
        }

        // Notify on press, not release. The release is delivered to whatever holds
        // the focus by then, so a key that opened an overlay (F2 starting the
        // in-place rename) or one the overlay consumed would otherwise fire twice.
        if (k.action == key_action::press)
        {
            TreeViewNotify notifyItem;
            notifyItem.ctx     = &ctx;
            notifyItem._lParam = (LPARAM)&k;
            Notify(TreeViewNotifyType_KeyDown, notifyItem);
        }
    }
    return true;
}

bool TreeView::cursor(context const &ctx, point p, cursor_tracking status, cursor_type& cursorType)
{
    if (scroller_base::cursor(ctx, p, status, cursorType)) {
        return false;
    }

    if (status == cursor_tracking::leaving) {
        _ppHoverItem = nullptr;
        _curHitPos   = -1;
        _pTooltipItem = nullptr;
        _pTooltipPendingItem = nullptr;
        cycfi::elements::tooltip::hide(GetId());
        /* rect rc;
         if (_ppHoverItem && _treeData->GetItemRect(_ppHoverItem, rc)) {
             _ppHoverItem = nullptr;
             ctx.view.refresh(rc);
         }*/
        return false;
    }
    SyncFirstVisibleItem();
    TreeViewNotify notifyItem;
    notifyItem._rc       = _contentRect();
    notifyItem._ptCursor = p;
    notifyItem.scroll    = GetScrollPos();

    TreeBaseItem* hoverItem = nullptr;
    int tmp = 0;
    if (_treeData && (tmp = _treeData->HitTest(notifyItem)) >= 0) {
        hoverItem = notifyItem._item;
        rect invalid;
        if (_ppHoverItem != notifyItem._item) {
            rect rc;
            if (_ppHoverItem && _treeData->GetItemRect(_ppHoverItem, rc)) {
                invalid = invalid.merge(rc);
            }
            if (notifyItem._item && _treeData->GetItemRect(notifyItem._item, rc)) {
                invalid = invalid.merge(rc);
            }
            _ppHoverItem = notifyItem._item;
            _curHitPos   = tmp;
        } else if (_curHitPos != tmp && notifyItem._item) {
            _curHitPos = tmp;
            _treeData->GetItemRect(notifyItem._item, invalid);
        }
        /*if (!invalid.is_empty()) {
            ctx.view.refresh(invalid);
        }*/
    } else {
        _ppHoverItem = nullptr;
        _curHitPos   = -1;
    }

    // Full-text tooltip. A client that provides its own text (e.g. the node's full
    // path) always gets a tip; otherwise the caption is used, but only while it is
    // clipped by the visible area. The row is drawn translated by -scroll.x, and the
    // vertical scrollbar (when shown) overlays the right edge.
    const rect itemRegion = (hoverItem != nullptr && _client != nullptr)
        ? _client->GetItemDrawRegion(notifyItem)
        : notifyItem._rc;
    const float visibleRight = static_cast<float>(_region.right)
                             - get_v_scroll_width()
                             + static_cast<float>(notifyItem.scroll.x);
    const bool clipped = static_cast<float>(itemRegion.right) > visibleRight;
    // Anchor the tip at the item's bottom-right corner, independent of the mouse.
    const float tipRight = std::min(static_cast<float>(itemRegion.right), visibleRight);

    std::string tipText;
    if (hoverItem != nullptr && _client != nullptr) {
        tipText = _client->GetItemTooltip(hoverItem->GetRealItem());
    }
    if (tipText.empty() && clipped && hoverItem != nullptr) {
        TreeDataClient* dataClient = _treeData ? _treeData->GetTreeDataClient() : nullptr;
        const char* itemText = dataClient ? dataClient->GetItemText(hoverItem->GetRealItem())
                                          : nullptr;
        if (itemText != nullptr) tipText.assign(itemText);
    }

    UpdateItemTooltip(ctx, tipText.empty() ? nullptr : hoverItem, tipText,
                      {tipRight - static_cast<float>(notifyItem.scroll.x) + 2.f,
                       notifyItem._rc.bottom - 12.f});

    cursorType = cursor_type::arrow;
    return false;
}

void TreeView::UpdateItemTooltip(context const& ctx, TreeBaseItem* hoverItem,
                                 const std::string& text, point tipPos)
{
    // Already showing this item, or still waiting for its delayed tip.
    if (hoverItem != nullptr &&
        (hoverItem == _pTooltipItem || hoverItem == _pTooltipPendingItem)) {
        return;
    }

    // A different target (or none): cancel the pending tip and drop the visible one.
    _pTooltipPendingItem = nullptr;
    if (hoverItem != _pTooltipItem) {
        _pTooltipItem = nullptr;
        cycfi::elements::tooltip::hide(GetId());
    }
    if (hoverItem == nullptr || text.empty()) {
        return;
    }

    _pTooltipPendingItem = hoverItem;
    base::WeakPtr<bool> weakPtr = GetWeakPtr();
    TaskManager::Singleton().PostDelayUITask(400,
        [this, weakPtr, hoverItem, text, tipPos, viewPtr = &ctx.view]() {
            if (weakPtr.WasInvalidated() || _pTooltipPendingItem != hoverItem) {
                return;
            }
            _pTooltipItem = hoverItem;
            cycfi::elements::tooltip::show(*viewPtr, GetId(), tipPos, text);
        });
}

void TreeView::draw(context const &ctx)
{
    if (!_treeData || _treeData->GetTreeListHeight() == 0 ||
        !_treeData->_status.GetStatus(TreeData_Flag_Display))
        return;

    SyncFirstVisibleItem();
    const rect content = _contentRect();
    TreeItemIterator it = _treeData->GetItemIterator();
    auto scrollpos      = GetScrollPos();
    rect rc(content.left, it.CurItemHeight(), content.right, it.CurItemHeight() + it.GetCurrentItem()->GetHeight());
    rc = rc.move(0.f, _region.top - scrollpos.y);

    ctx.canvas.save();
    ctx.canvas.ClipRect(content);
    ctx.canvas.Translate({-scrollpos.x, 0.f});

    TreeViewNotify notifyItem;
    notifyItem._hitTestPos = _curHitPos;

    TreeBaseItem *ppItem = it.GetCurrentItem();
    // rc.OffsetRect(0, _treeData->_viewPort.y);

    while (rc.bottom < content.top) {
        if (!(ppItem = it.GetNextLogicItem()))
            break;
        rc.top = rc.bottom;
        rc.bottom += ppItem->GetHeight();
    }

    if (ppItem) {
        // start draw item
        while (rc.top < content.bottom) {
            rc.left = content.left + (ppItem->_level - 1) * kTreeItemIndent;

            notifyItem._rc          = rc;
            notifyItem._item        = ppItem;
            notifyItem._effectFlags = GetEffectFlags(ppItem);

            rect back = rc.move(-2 , 0);
            back.right = content.right + scrollpos.x;

            if (notifyItem._effectFlags & TREEITEM_EFFECT_SECLECT) {
                ctx.canvas.SetColor(rgba(236, 118, 0, 128));
                ctx.canvas.FillRoundRect(back, 2);
            } else if (notifyItem._effectFlags & TREEITEM_EFFECT_HIGHLIGHT) {
                ctx.canvas.SetColor(colors::dark_slate_blue);
                ctx.canvas.FillRoundRect(back, 2);
            }

            // Stroked, not filled, so an item that is both selected and the drop target
            // keeps its selection colour.
            if (ppItem == _pDropItem) {
                ctx.canvas.save();
                ctx.canvas.SetColor(rgba(0, 122, 204, 255));
                ctx.canvas.SetLineWidth(1.f);
                ctx.canvas.DrawRoundRect(back, 2);
                ctx.canvas.restore();
            }

            if (_client != nullptr) {
                _client->DrawTreeItem(ctx, notifyItem);
            }

            if (!(ppItem = it.GetNextLogicItem()))
                break;
            rc.top = rc.bottom;
            rc.bottom += ppItem->GetHeight();
        }
    }
    ctx.canvas.restore();
    scroller_base::draw(ctx);
}

std::any TreeView::get_cmd(get_cmd_id cmd) const
{
    if (get_cmd_id::get_lineheight == cmd) {
        return itemHeight_;
    }
    if (get_cmd_id::get_vscroll_lines == cmd) {
        return _getScrollableLines();
    }
    if (get_cmd_id::scrolllines == cmd) {
        return 3U;
    }

    return element::get_cmd(cmd);
}


point TreeView::GetScrollPos()
{
    point pt;
    if (nullptr != _treeData ) {
        const rect content = _contentRect();
        pt.y = static_cast<float>((itemHeight_ > 0.f ? itemHeight_ : 20.f) *
                                  _getScrollableLines() * get_v_scroll_pos());
        pt.x = static_cast<float>(std::max(0.0, GetDocWidth() - content.width()) *
                                  get_h_scroll_pos());
    }
    return pt;
}

bool TreeView::click(context const &ctx, mouse_button btn)
{
    // A new press always starts without a pending drag: a press on the scroll bar (handled
    // below) must not turn into a drag of the previous selection.
    if (btn.down && mouse_button::left == btn.state) {
        _dragItem = nullptr;
    }

    if (scroller_base::click(ctx, btn)) {
        return true;
    }

    if (!_treeData) {
        return false;
    }

    SyncFirstVisibleItem();
    TreeViewNotify notifyItem;
    notifyItem._ptCursor = btn.pos;
    notifyItem.ctx = &ctx;
    notifyItem.scroll    = GetScrollPos();
    notifyItem._rc       = _contentRect();
    if (_treeData->HitTest(notifyItem) >= 0) {
        if (btn.down)
        {
            if (mouse_button::left == btn.state)
            {
                DoSelectItem(notifyItem, !(btn.modifiers & mod_control));
                // Remember the press (before Notify, which may rebuild rows) so a move past
                // the drag threshold starts an OLE drag of the selection.
                _dragItem  = notifyItem._item;
                _dragStart = btn.pos;
                Notify(btn.num_clicks > 1 ? TreeViewNotifyType_LButtonDoubleClick : TreeViewNotifyType_LButtonDown, notifyItem);
            }
            else if (mouse_button::right == btn.state)
            {
                Notify(TreeViewNotifyType_RButtonDown, notifyItem);
            }
        }
        else if (mouse_button::left == btn.state)
        {
            // Released without reaching the drag threshold.
            _dragItem = nullptr;
        }
     
        return true;
    }
    return false;
}

int TreeView::get_event_ability()
{
    return element::get_event_ability() | element::event_drop;
}

void TreeView::drag(context const &ctx, mouse_button btn)
{
    scroller_base::drag(ctx, btn);   // scrollbar thumb dragging
    // The host passes the move with `indrag` set and `down` clear: `down` only describes
    // the button messages, not the move events that drive the drag.
    if (_dragActive || nullptr == _dragItem || btn.state != mouse_button::left || !btn.indrag) {
        return;
    }

    // A press only becomes a drag once it leaves the system drag rectangle.
    if (std::fabs(btn.pos.x - _dragStart.x) < (float)::GetSystemMetrics(SM_CXDRAG) &&
        std::fabs(btn.pos.y - _dragStart.y) < (float)::GetSystemMetrics(SM_CYDRAG)) {
        return;
    }

    _dragItem = nullptr;
    if (nullptr == _client) return;

    std::vector<std::wstring> paths = _client->GetDragPaths();
    if (paths.empty()) return;

    // A shell data object (CF_HDROP) so Explorer, other apps and this tree can all take the
    // drop without any code on the receiving side. The preferred effect is a move when the
    // source allows one, so a plain drop into Explorer moves the file, like Explorer itself.
    const unsigned long effects = _client->GetDragEffects();
    IDataObject* data = CreateFileDataObject(paths, 0 != (effects & DROPEFFECT_MOVE));
    if (nullptr == data) return;

    IDropSource* source = nullptr;
    if (FAILED(::CreateDropSource(&source)) || nullptr == source) {
        data->Release();
        return;
    }

    _dragActive         = true;
    DWORD       effect  = DROPEFFECT_COPY;
    ::DoDragDrop(data, source, effects, &effect);
    _dragActive = false;

    source->Release();
    data->Release();

    // DoDragDrop runs its own modal loop and swallows the button release, so the host window
    // never sees WM_LBUTTONUP and keeps its "dragging" flag set. Every later mouse move would
    // then be routed to element::drag() instead of the hover path, which kills hover for the
    // whole window. Feed the release back so that flag is cleared.
    view *hostView = get_view();
    if (nullptr != hostView) {
        const HWND hwnd = hostView->GetHostWindow();
        if (nullptr != hwnd) {
            POINT cursor{};
            ::GetCursorPos(&cursor);
            ::ScreenToClient(hwnd, &cursor);
            ::PostMessage(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(cursor.x, cursor.y));
        }
    }

    // A drop outside the tree (or on another element of this window) can end the drag without
    // a drag_leave arriving here, so the highlight is cleared on this path too.
    SetDropItem(nullptr);
    _dropPaths.clear();

    _client->OnDragFinished(effect);
}

void TreeView::SetDropItem(TreeBaseItem *item)
{
    if (_pDropItem == item) return;
    _pDropItem = item;
    // Whole region on purpose: TreeData::GetItemRect() answers in document coordinates (its
    // top is _viewPort.y plus the accumulated row heights), which is not the window space
    // refresh() expects - invalidating with it erases the wrong band and leaves the previous
    // drop frames behind.
    Invalid();
}

void TreeView::notify(const event_para &ep, event_out_para &eop)
{
    switch (ep.event_code) {
    case drag_enter:
    case drag_over:
    case drag_leave:
    case notify_code::drop:
        HandleDropEvent(ep, eop);
        return;
    default: break;
    }
    element::notify(ep, eop);
}

void TreeView::HandleDropEvent(const event_para &ep, event_out_para &eop)
{
    // drag_leave carries no drop parameters (view::on_drag_leave builds the event without
    // one), so it has to be handled before the payload is inspected. Missing it would leave
    // the drop highlight on a row that is no longer a target.
    if (ep.event_code == drag_leave) {
        SetDropItem(nullptr);
        _dropPaths.clear();
        eop.return_code = element_ret_success;
        return;
    }

    auto *params = static_cast<Win32DragDropParams *>(ep.point);
    if (nullptr == params || nullptr == _client || nullptr == _treeData) return;

    if (ep.event_code == drag_enter) {   // extracted once per drag
        _dropPaths = FilePathsFromDataObject(static_cast<IDataObject *>(params->pDataObj));
    }
    if (_dropPaths.empty()) {
        *params->pdwEffect = DROPEFFECT_NONE;
        return;
    }

    // POINTL arrives in screen pixels; the tree works in DIP.
    POINT p{ (LONG)params->pt_x, (LONG)params->pt_y };
    ::ScreenToClient(get_view()->GetHostWindow(), &p);
    const float scale = get_view()->get_scale();

    SyncFirstVisibleItem();
    TreeViewNotify notifyItem;
    notifyItem._ptCursor = { p.x / scale, p.y / scale };
    notifyItem.scroll    = GetScrollPos();
    notifyItem._rc       = _contentRect();
    if (_treeData->HitTest(notifyItem) < 0) {
        notifyItem._item = nullptr;
    }

    TreeBaseItem *target = _client->GetDropTargetItemAt(notifyItem._item, _dropPaths,
                                                       notifyItem._rc, notifyItem._ptCursor);
    SetDropItem(target);

    const DWORD effect = PickDropEffect(*params->pdwEffect, params->grfKeyState);
    if (nullptr == target || 0 == effect) {
        *params->pdwEffect = DROPEFFECT_NONE;
        // Still "handled": the window fallback would accept the drop at window level and
        // the cursor would show a copy for a target that cannot take it.
        eop.return_code = element_ret_success;
        return;
    }

    if (ep.event_code != notify_code::drop) {
        *params->pdwEffect = effect;   // cursor: copy or move
        eop.return_code    = element_ret_success;
        return;
    }

    // The target performs the operation (the source only refreshes), which is what the
    // shell does for its own drops. On failure the effect goes back to NONE and the event
    // stays unhandled so the window fallback can still open the file: leaving the value
    // drag_over set would tell the source that a move it never performed had succeeded.
    if (_client->OnDropFilesAt(target, _dropPaths, 0 != (effect & DROPEFFECT_MOVE),
                              notifyItem._rc, notifyItem._ptCursor)) {
        *params->pdwEffect = effect;
        eop.return_code    = element_ret_success;
    }
    else {
        *params->pdwEffect = DROPEFFECT_NONE;
    }
    _dropPaths.clear();
    SetDropItem(nullptr);
}

BOOL TreeView::GetNoReferSelectItems(std::vector<TreeBaseItem *> &selItems)
{
    if (!_selItems.empty()) {
        for (size_t i = 0; i < _selItems.size(); i++) {
            selItems.push_back(_selItems[i]->GetRealItem());
        }
        return TRUE;
    }
    return FALSE;
}

ZwReturn TreeView::Notify(TreeViewNotifyType notifyType, TreeViewNotify &notifyItem)
{
    auto  vscroll  = GetDocHeight();
    int   line     = get_v_scroll_line();
    ZwReturn ret   = ZwReturn::ZwReturn_Success;

    if (_client != nullptr) {
        ret = _client->Notify(notifyType, notifyItem);
    }

    if (ZwReturn::ZwReturn_Success != ret) {
        if (!notifyItem._item)
            ret = ZwReturn::ZwReturn_NullPtr;

        switch (notifyType) {
        case TreeViewNotifyType_RButtonDown:
            if (nullptr != _client) {
                _client->OnContextMenu(notifyItem);
            }
            break;
        case TreeViewNotifyType_LButtonDown:
        case TreeViewNotifyType_LButtonDoubleClick:
        default: break;
        }
    }

    if (vscroll != GetDocHeight()) {
        set_v_line(line);
    }
    return ret;
}

void TreeView::NormalizeSelectItems()
{
    std::list<TreeBaseItem *> selItems;
    for (auto it : _selItems) {
        if (!selItems.empty()) {
            TreeBaseItem *tmp = nullptr;
            bool insert       = true;
            for (auto it2 = selItems.begin(); it2 != selItems.end();) {
                if ((*it2)->IsAncestor(it, tmp)) {
                    if (tmp == *it2) {
                        insert = false;
                        break;
                    } else {
                        it2 = selItems.erase(it2);
                    }
                } else {
                    it2++;
                }
            }
            if (insert) {
                selItems.push_back(it);
            }
        } else {
            selItems.push_back(it);
        }
    }
    _selItems.clear();
    _selItems.insert(_selItems.begin(), selItems.begin(), selItems.end());
}
} // namespace element_ui
