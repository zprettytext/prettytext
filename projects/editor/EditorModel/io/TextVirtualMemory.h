#include "stdafx.h"

namespace editor_model {
  using p_text_virual_mem_item = struct _tagTextVirtualMemItem {
    unsigned mem_offet;
    unsigned mem_len;
    //ZwEditorView *p_textview;
  };

  class ZwTextVirtualMemory : public ZwSingleton<ZwTextVirtualMemory>
  {
  public:
    ZwTextVirtualMemory() {}
    void Init(DWORD dwSize)
    {
      _p_base = nullptr;

      SYSTEM_INFO siSysInfo;
      GetSystemInfo(&siSysInfo);

      _dwPageSize = siSysInfo.dwPageSize;
      _dwAllocationGranularity = siSysInfo.dwAllocationGranularity;

      _dw_size = _dwAllocationGranularity * ((dwSize + _dwAllocationGranularity - 1) / _dwAllocationGranularity);
      _p_base = ::VirtualAlloc(nullptr, _dw_size, MEM_RESERVE, PAGE_READWRITE);
    }

    ~ZwTextVirtualMemory()
    {
      if (_p_base) {
        ::VirtualFree(_p_base, 0, MEM_RELEASE);
        _p_base = nullptr;
        _dw_size = 0;
      }
    }

    LPVOID AllocTextMemory(DWORD dwSize);

    void Decommit(PVOID pvAddress)
    {
      intptr_t mem_offset = (char*)pvAddress - (char*)_p_base;

      for (p_text_virual_mem_item* p = _alloc_mem_list.GetFirstItem(); p != nullptr;
        p = _alloc_mem_list.GetNextItem(p)) {
        if (p->mem_offet == mem_offset) {
          ::VirtualFree(pvAddress, p->mem_len, MEM_DECOMMIT);
          _alloc_mem_list.DelItemRetNextItem(p);
          break;
        }
      }
    }

  public:
    PVOID _p_base{};
    DWORD _dw_size{};
    DWORD _dwPageSize{};
    DWORD _dwAllocationGranularity{};
    ZwItemList<p_text_virual_mem_item> _alloc_mem_list;
  };
}
