#include "stdafx.h"
#include "TextVirtualMemory.h"

namespace editor_model {
  LPVOID ZwTextVirtualMemory::AllocTextMemory(DWORD dwSize)
  {
    int need_size = _dwPageSize * ((dwSize + _dwPageSize - 1) / _dwPageSize);

    LPVOID pRet = nullptr;
    BOOL bFind = FALSE;
    int cur_pos = 0;
    for (p_text_virual_mem_item* p = _alloc_mem_list.GetFirstItem(); p != nullptr; p = _alloc_mem_list.GetNextItem(p))
    {
      if (p->mem_offet - cur_pos >= need_size)
      {
        bFind = TRUE;
        break;
      }
      cur_pos = p->mem_offet + p->mem_len;
    }

    if (!bFind && _dw_size - cur_pos > need_size)
    {
      bFind = TRUE;
    }

    if (bFind)
    {
      pRet = ::VirtualAlloc((PVOID)((intptr_t)_p_base + cur_pos), need_size, MEM_COMMIT, PAGE_READWRITE);
      p_text_virual_mem_item* pAddItem = _alloc_mem_list.NewItem();

      pAddItem->mem_len = need_size;
      pAddItem->mem_offet = cur_pos;
      if (_alloc_mem_list.Size() == 0)
      {
        _alloc_mem_list.AddToHead(pAddItem);
      }
      else
      {
        for (p_text_virual_mem_item* p = _alloc_mem_list.GetLastItem(); p != nullptr; p = _alloc_mem_list.GetPrevItem(p))
        {
          if (pAddItem->mem_offet > p->mem_offet)
          {
            _alloc_mem_list.InsertAfter(p, pAddItem);
            break;
          }
          cur_pos = p->mem_offet + p->mem_len;
        }
      }
    }

    return pRet;
  }
}