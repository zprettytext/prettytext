#include "stdafx.h"
#include "SearchFileList.h"
namespace editor_app 
{
  SearchFileList::SearchFileList() :_orderFileList(100 * 10000)
  {
    _orderFileList._binder_compare_fn.bindfun(this, &SearchFileList::cbListOrder);
    _dwLastUpdateTick = 0;
  }

  int SearchFileList::cbListOrder(int nType, search_file_info_item* p1, search_file_info_item* p2)
  {
    if (nType == 0)
    {
      int pos1 = wcslen(p1->_path) - 1;
      for (; pos1 > 0; pos1--)
      {
        if (p1->_path[pos1] == '\\')
        {
          pos1++;
          break;
        }
      }

      int pos2 = wcslen(p2->_path) - 1;
      for (; pos2 > 0; pos2--) {
        if (p2->_path[pos2] == '\\') {
          pos2++;
          break;
        }
      }

      return _wcsicmp(p1->_path + pos1, p2->_path + pos2);
    }

    if (nType == 1)
    {
      if (p1->_file_size > p2->_file_size) return 1;
      if (p1->_file_size < p2->_file_size) return -1;
      return 0;
    }

    if (nType == 2)
    {
      return CompareFileTime(&p1->_modify_time, &p2->_modify_time);
    }

    ZWASSERT(false);
    return 0;
  }
  void SearchFileList::Reset()
  {
    _orderFileList.reset(-1);
    _curFlashItem = 0;
  }



  //search_file_info_item*  ZwEditorAppFileSearchList::FindSearchFileInfoItem(TCHAR *lpszFilePath,
  //                                                                          TCHAR *lpszSearchPath,
  //                                                                          TCHAR *buffer)
  //{
  //  search_file_info_item* pRet = NULL;
  //  for (search_file_info_item** p = _orderFileList._list_item.GetFirstItem();
  //    p != NULL;p = _orderFileList._list_item.GetNextItem(p))
  //  {
  //    if (wcsstr(lpszFilePath,(*p)->_path.GetBuffer()) != 0)
  //    {
  //      wcscpy(buffer,lpszSearchPath);
  //      wcscat(buffer,(*p)->_path.GetBuffer());
  //      wcscat(buffer,(*p)->_file_name.GetBuffer());
  //
  //      if (wcscmp(lpszFilePath,buffer) == 0)
  //      {
  //        pRet = *p;
  //        break;
  //      }
  //    }
  //  }
  //
  //  return pRet;
  //}


  void SearchFileList::OnFindFile(search_file_info_item* pItem, int itemLen)
  {
    _orderFileList.InsertItem(pItem,itemLen);
  }

  int SearchFileList::UpdateFileList(BOOL forceUpdate)
  {
    int ret = -1;

    if (_orderFileList._size > _curFlashItem)
    {
      _curFlashItem = _orderFileList._size;
      ret = 0;
    }
    return ret;
  }
}

