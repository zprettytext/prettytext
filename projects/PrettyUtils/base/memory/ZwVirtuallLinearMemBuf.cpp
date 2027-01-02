#include "stdafx.h"
#include "ZwVirtuallLinearMemBuf.h"

static unsigned __dwPageSize = 0;
static unsigned __dwAllocationGranularity = 0;

ZwVirtuallLinearMemBuf::ZwVirtuallLinearMemBuf(intptr_t capacity)
{
  Init(capacity);
}

ZwVirtuallLinearMemBuf::~ZwVirtuallLinearMemBuf()
{
  if (_pAddress) 
  {
    ::VirtualFree(_pAddress, 0, MEM_RELEASE);
  }
}

void ZwVirtuallLinearMemBuf::Init(intptr_t capacity)
{
  _len = 0;
  _allocLen = 0;
  if(__dwPageSize == 0)
  {
    SYSTEM_INFO siSysInfo;
    GetSystemInfo(&siSysInfo); 

    __dwPageSize = siSysInfo.dwPageSize;
    __dwAllocationGranularity = siSysInfo.dwAllocationGranularity;
  }

  _capacity = __dwAllocationGranularity*((capacity + __dwAllocationGranularity -1)/__dwAllocationGranularity);
  _pAddress = (unsigned char*)::VirtualAlloc(NULL, _capacity, MEM_RESERVE, PAGE_READWRITE);
  ZWASSERT(_pAddress);
  CheckValidLen(0);
}
unsigned char* ZwVirtuallLinearMemBuf::CheckValidLenAppend(intptr_t len)
{
  return CheckValidLen(_len + len);
}

void* ZwVirtuallLinearMemBuf::GetAppendPtr(intptr_t len)
{
  void* pRet = GetCurPos();
  if (CheckValidLen(_len + len))
  {
    return pRet;
  }
  return NULL;
}
unsigned char* ZwVirtuallLinearMemBuf::CheckValidLen(intptr_t len)
{
  unsigned char *pRet = _pAddress + _len;
  // A block of `len` bytes occupies [0, len): the caller writes its last byte at len - 1.
  // (The old `len + 1 <= _allocLen` kept one spare byte, which - rounded up to a page -
  // over-committed by a whole page and failed for a block that exactly filled the buffer.)
  if (len <= _allocLen)
  {
     _len = len;
     return pRet;
  }
  if (len > _capacity || _allocLen >= _capacity)  return NULL;

  intptr_t need     = len - _allocLen;
  intptr_t allocLen = __dwPageSize*((need + __dwPageSize - 1)/__dwPageSize);
  // Never ask for more than the reservation holds: the commit used to run one page past it,
  // fail, and still report success - the caller then wrote into uncommitted memory.
  if (allocLen > _capacity - _allocLen) allocLen = _capacity - _allocLen;
  if (allocLen <= 0) return NULL;
  if (!::VirtualAlloc(_pAddress+_allocLen, allocLen, MEM_COMMIT, PAGE_READWRITE)) return NULL;
  _allocLen += allocLen;
  _len = len;

  return pRet;
}

void ZwVirtuallLinearMemBuf::Reset(bool bHard)
{
  _len = 0;
  if (_isAttach)
  {
    return;
  }

  if (bHard)
  {
    _allocLen = 0;
    ::VirtualFree(_pAddress, 0, MEM_DECOMMIT);
  }
  else
  {
    memset(_pAddress,0,_allocLen);
  }
}

void ZwVirtuallLinearMemBuf::Attach(void* buffer, int len)
{
  _pAddress = (unsigned char *)buffer;
  _len      = 0;
  _capacity = len;
  _allocLen = len;
  _isAttach = true;
}

