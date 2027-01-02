#pragma  once
#include <stdio.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#ifndef   FINAL_RELEASE
#define  ZWEDITMEMPOOL_DEBUG
#define  ZWEDITMEMPOOL_FLAG 0x65656565
#endif

// Runtime self-check of the free list. Catches the two failure modes that
// silently corrupt the pool (and later alias two live blocks):
//   * free_buffer() called twice on the same block (double free)
//   * free_buffer() called on a pointer malloc_buffer() never returned
//     (interior / foreign pointer)
// On detection it prints the block and breaks into the debugger so the bad free
// is visible in the stack/dump. Define ZWEDITMEMPOOL_VERIFY=0 to disable.
#ifndef   ZWEDITMEMPOOL_VERIFY
//#define  ZWEDITMEMPOOL_VERIFY 1
#endif

#define  MAX_BLOCK_LINE_LEN ((1<<22) -1)
enum MEM_POOL_STATE  
{  
  MEM_POOL_STATE_IGNORE_FREE    = 1 << 0,  
  MEM_POOL_STATE_HAS_FREE_ITEM  = 1 << 1,  
}; 

typedef struct _tagFreeMemItem{
  int   len;
  _tagFreeMemItem* next;
} p_free_mem_item;

// Align is the payload alignment the pool must guarantee.
//   4  -> byte buffers (the editor's text pool). Keeps the historical layout.
//   16 -> C++ objects created through operator new on x64; the compiler assumes
//         __STDCPP_DEFAULT_NEW_ALIGNMENT__ (16) and may emit aligned moves.
template<int Align>
inline int _zw_align_up(int v)
{
  return (v + Align - 1) / Align * Align;
}

template<int Align = 4>
inline int _getBufferPreLen()
{
#ifdef ZWEDITMEMPOOL_DEBUG
  return _zw_align_up<Align>(8);
#else
  return _zw_align_up<Align>(4);
#endif
}

template<int Align = 4>
inline int _getExtraLen()
{
#ifdef ZWEDITMEMPOOL_DEBUG
  return _getBufferPreLen<Align>() + 4;
#else
  return _getBufferPreLen<Align>();
#endif
}

inline int _getBufferLen(void *rawBuf)
{
  return *((int*)((unsigned char*)rawBuf));
}

template<int Align = 4>
inline int _getValidBufferLen(void *buf)
{
  return _getBufferLen((char*)buf - _getBufferPreLen<Align>()) - _getExtraLen<Align>();
}

template<int Align = 4>
inline void _checkFlags(unsigned char *rawBuf,int len)
{
#ifdef ZWEDITMEMPOOL_DEBUG
  ZWASSERT(*(int*)(rawBuf + _getBufferPreLen<Align>() - 4) == ZWEDITMEMPOOL_FLAG);
  ZWASSERT(*(int*)(rawBuf + len - 4) == ZWEDITMEMPOOL_FLAG);
#endif
}

template<int Align = 4>
inline void _addCheckFlags(unsigned char *pRet,int len)
{
#ifdef ZWEDITMEMPOOL_DEBUG
  if (pRet)
  {
    *(int*)(pRet-4)   = ZWEDITMEMPOOL_FLAG;
    *(int*)(pRet+len) = ZWEDITMEMPOOL_FLAG;
  }
#endif
}

// Index of the lowest set bit of a non-zero mask (0 based).
inline int _zw_lowest_set_bit(unsigned long long mask)
{
#if defined(_M_X64) || defined(_M_ARM64)
  unsigned long index = 0;
  _BitScanForward64(&index, mask);
  return (int)index;
#else
  unsigned long index = 0;
  unsigned long low   = (unsigned long)(mask & 0xFFFFFFFFull);
  if (low != 0) {
    _BitScanForward(&index, low);
    return (int)index;
  }
  _BitScanForward(&index, (unsigned long)(mask >> 32));
  return (int)index + 32;
#endif
}

// Free blocks are filed into fixed size classes, each class being a LIFO stack.
// The pool used to keep one size-sorted list per coarse 16-byte bucket, so every
// free_buffer() walked that list (O(free blocks)) and a bulk delete - clear
// scroll, replace-all, deleting a selection - was O(n^2) pointer chases on
// scattered pool pages. With size classes free_buffer() and malloc_buffer() are
// both O(1) regardless of how many blocks are free.
//
// Trade-off: a block is only reused for a request that fits its class, so a
// request is rounded up to the next class (up to 1.5x for the large classes,
// 16 bytes for the small ones). The old best-fit list could hand a 4 MB block to
// a 300-byte request instead, so peak memory does not get worse in practice.
template<int Align = 4>
class ZwEditMemPool:public ZwMemPool
{
  static_assert(Align >= 4 && (Align & (Align - 1)) == 0, "Align must be a power of two >= 4");

public:
  // Every entry is a multiple of 16, so it stays aligned for Align <= 16.
  // 16-byte steps up to 256, then ~1.5x steps up to 8 MB.
  static constexpr int kClassSizes[] = {
      16,    32,    48,    64,    80,    96,    112,   128,   144,   160,
      176,   192,   208,   224,   240,   256,   384,   512,   768,   1024,
      1536,  2048,  3072,  4096,  6144,  8192,  12288, 16384, 24576, 32768,
      49152, 65536, 98304, 131072, 196608, 262144, 393216, 524288, 786432,
      1048576, 1572864, 2097152, 3145728, 4194304, 6291456, 8388608};

  static constexpr int kClassCount = (int)(sizeof(kClassSizes) / sizeof(kClassSizes[0]));
  static_assert(kClassCount <= 64, "the non-empty class mask is 64 bits");

public:
  ZwItemList<ZwVirtuallLinearMemBuf>  _mem_item_list;
  ZwVirtuallLinearMemBuf*             _p_cur_mem_item = nullptr;
  p_free_mem_item*                    _cache_mem_list[kClassCount] = {};
  unsigned long long                  _nonempty_classes = 0; // bit c: list c is not empty
  p_free_mem_item*                    _oversized_list = nullptr;
  ZwStatus                            _status;

public:
  ZwEditMemPool(int capacity = ZWSIZE_MB)
  {
    AddMemoryItem(capacity);
  }

  void AddMemoryItem(int capacity = ZWSIZE_MB)
  {
    if (capacity < ZWSIZE_MB) capacity = ZWSIZE_MB;
    _p_cur_mem_item =_mem_item_list.NewAndAddItem();
    _p_cur_mem_item->Init(capacity);
  }

  int GetBufferLen(void* buffer)
  {
    if (nullptr != buffer)
    {
      return _getValidBufferLen<Align>(buffer);
    }
    return 0;
  }

  // Smallest class whose capacity can hold `needLen`; kClassCount when the
  // request does not fit any class.
  static int _classForNeed(int needLen)
  {
    int lo = 0;
    int hi = kClassCount;
    while (lo < hi)
    {
      const int mid = (lo + hi) >> 1;
      if (kClassSizes[mid] >= needLen) {
        hi = mid;
      }
      else {
        lo = mid + 1;
      }
    }
    return lo;
  }

  // Class of a block whose length is exactly one of kClassSizes; -1 otherwise
  // (a block larger than the biggest class).
  static int _classOfSize(int len)
  {
    int lo = 0;
    int hi = kClassCount - 1;
    while (lo <= hi)
    {
      const int mid = (lo + hi) >> 1;
      if (kClassSizes[mid] == len) return mid;
      if (kClassSizes[mid] < len) {
        lo = mid + 1;
      }
      else {
        hi = mid - 1;
      }
    }
    return -1;
  }

  void _pushFreeBlock(unsigned char* rawbuf, int cls)
  {
    p_free_mem_item* pItem = (p_free_mem_item *)rawbuf;
    pItem->next            = _cache_mem_list[cls];
    _cache_mem_list[cls]   = pItem;
    _nonempty_classes |= (1ull << cls);
  }

  p_free_mem_item* _popFreeBlock(int cls)
  {
    p_free_mem_item* pItem = _cache_mem_list[cls];
    if (nullptr == pItem) {
      return nullptr;
    }
    _cache_mem_list[cls] = pItem->next;
    if (nullptr == _cache_mem_list[cls]) {
      _nonempty_classes &= ~(1ull << cls);
    }
    return pItem;
  }

  virtual void *realloc_buffer(void *buffer,int exLength,BOOL bCopyData,int nCopyLen)
  {
    int len = _getValidBufferLen<Align>(buffer);
    if (exLength <= len) return buffer;
    ZWASSERT(exLength >= nCopyLen);
    
    void * pRet = malloc_buffer(exLength);
    if (pRet && bCopyData && (pRet != buffer))
    {
      memcpy(pRet, buffer, nCopyLen);
      //memset((unsigned char*)pRet+len,0,exLength - nCopyLen);
    }
    free_buffer(buffer);


    return pRet;
  }
  

  virtual void *malloc_buffer(int len,BOOL bZeroInit = TRUE)
  {
    //if (len == 0) return nullptr;
    if (len < 8) len = 8;
    len = ((len+3)>>2)<<2;                //4 bytes align
    int needLen = _zw_align_up<Align>(len + _getExtraLen<Align>());
    // A freed block doubles as a p_free_mem_item and stores `next` at an offset
    // that may exceed the smallest block, so keep every block large enough to
    // hold the whole node. Otherwise linking a small block writes past its end
    // and clears the header of the following block (then a later free reads a
    // bogus length).
    if (needLen < (int)sizeof(p_free_mem_item))
      needLen = _zw_align_up<Align>((int)sizeof(p_free_mem_item));

    unsigned char *pRet = NULL;
    int blockLen        = 0;
    const int cls       = _classForNeed(needLen);

    if (cls < kClassCount)
    {
      // O(1): the first non-empty class that can hold the request.
      const unsigned long long candidates = _nonempty_classes & (~0ull << cls);
      if (candidates)
      {
        const int useCls   = _zw_lowest_set_bit(candidates);
        p_free_mem_item* p = _popFreeBlock(useCls);
        if (p)
        {
          pRet     = (unsigned char *)p;
          blockLen = p->len;             // == kClassSizes[useCls]
        }
      }
    }
    else if (_oversized_list)
    {
      // Same LIFO rule for the rare block that is larger than every class.
      p_free_mem_item* p = _oversized_list;
      if (p->len >= needLen)
      {
        _oversized_list = p->next;
        pRet            = (unsigned char *)p;
        blockLen        = p->len;
      }
    }

    if (!pRet)
    {
      blockLen = (cls < kClassCount) ? kClassSizes[cls] : needLen;
      pRet     = _p_cur_mem_item->GetCurPos();
      if (!_p_cur_mem_item->CheckValidLenAppend(blockLen))
      {
        //AddBufferToFreeItemList(_p_cur_mem_item->GetCurPos(),_p_cur_mem_item->_allocLen - _p_cur_mem_item->_len,FALSE);
        AddMemoryItem(blockLen);
        pRet = _p_cur_mem_item->GetCurPos();
        if (!_p_cur_mem_item->CheckValidLen(blockLen)) {
          return nullptr;
        }
      }

      *(int*)pRet = blockLen;
    }

    if (pRet)
    {
      len = blockLen - _getExtraLen<Align>();
      pRet += _getBufferPreLen<Align>();
      _addCheckFlags<Align>(pRet,len);
      if(bZeroInit) memset(pRet,0,len);
    }

    return pRet;
  }

  virtual void free_buffer(void *buf)
  {
    if (!_status.GetStatus(MEM_POOL_STATE_IGNORE_FREE)&& buf)
    {
      AddBufferToFreeItemList((unsigned char*)buf - _getBufferPreLen<Align>());
    }
  }

 


  void VerifyFreeBlock(unsigned char* rawbuf, int len)
  {
#if ZWEDITMEMPOOL_VERIFY
    const bool bBadLen = (len < (int)_getExtraLen<Align>() + 8) || ((len & (Align - 1)) != 0) ||
                         (len > (64 << 20));
    bool bDoubleFree = false;
    if (!bBadLen) {
      const int cls = _classOfSize(len);
      p_free_mem_item* item = (cls >= 0) ? _cache_mem_list[cls] : _oversized_list;
      int guard = 0;
      while (item != nullptr && guard < (1 << 20)) {
        if ((unsigned char*)item == rawbuf) {
          bDoubleFree = true;
          break;
        }
        item = item->next;
        ++guard;
      }
    }
    if (bBadLen || bDoubleFree) {
      printf("ZwEditMemPool: %s free raw=%p len=%d\n",
             bDoubleFree ? "double" : "invalid", rawbuf, len);
      fflush(stdout);
      __debugbreak();
    }
#endif
  }

  void AddBufferToFreeItemList(unsigned char* rawbuf)
  {
    int len = _getBufferLen(rawbuf);
    _checkFlags<Align>(rawbuf,len);
    VerifyFreeBlock(rawbuf,len);

    const int cls = _classOfSize(len);
    if (cls < 0)
    {
      // Larger than the biggest class: keep it on the plain LIFO list.
      p_free_mem_item* pItem = (p_free_mem_item *)rawbuf;
      pItem->next     = _oversized_list;
      _oversized_list = pItem;
      return;
    }

    _pushFreeBlock(rawbuf, cls);
  }


  void Reset()
  {
    _mem_item_list.Reset();
    AddMemoryItem();
    memset(_cache_mem_list,0,sizeof(_cache_mem_list));
    _nonempty_classes = 0;
    _oversized_list   = nullptr;
  }
  ~ZwEditMemPool()
  {
  }
};
