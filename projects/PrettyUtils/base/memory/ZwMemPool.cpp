#include "stdafx.h"
#include "ZwMemPool.h"
#include "ZwEditMemPool.h"
#include "ZwUiObjectPool.h"

namespace
{
  // Shared by every module that allocates UI objects. 16 bytes keeps the pool
  // usable as backing for operator new on x64 (__STDCPP_DEFAULT_NEW_ALIGNMENT__).
  ZwEditMemPool<16>& ui_object_pool()
  {
    static ZwEditMemPool<16>* pool = new ZwEditMemPool<16>();
    return *pool;
  }
}

void* ZwUiObjectPoolMalloc(size_t size)
{
  return ui_object_pool().malloc_buffer(static_cast<int>(size), FALSE);
}

void ZwUiObjectPoolFree(void* p)
{
  if (p != nullptr)
  {
    ui_object_pool().free_buffer(p);
  }
}

void ZwMemPoolFree(void* p,void* pUserData)
{
  ZwMemPool *pPool = (ZwMemPool *)p;
  pPool->free_buffer(pUserData);
}
