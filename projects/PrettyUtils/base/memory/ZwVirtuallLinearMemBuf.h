#pragma  once
class PRETTYTEXT_CLASS ZwVirtuallLinearMemBuf
{
public:
  unsigned char *_pAddress = nullptr;
  intptr_t _capacity       = 0;
  intptr_t _len            = 0;
  intptr_t _allocLen       = 0;
  bool _isAttach           = false;

public:
  ZwVirtuallLinearMemBuf(intptr_t capacity);
  ZwVirtuallLinearMemBuf(){};
  ~ZwVirtuallLinearMemBuf();
  unsigned char* GetCurPos(){return _pAddress + _len;}
  void *GetAppendPtr(intptr_t len);
  unsigned char* CheckValidLen(intptr_t len);
  unsigned char* CheckValidLenAppend(intptr_t len);
  void Reset(bool bHard);
  void Init(intptr_t capacity);
  void Attach(void *buffer, int len);
  intptr_t GetLength() { return _len; }
};

class PRETTYTEXT_CLASS ZwVirtualBufList
{
private:
  ZwItemList<ZwVirtuallLinearMemBuf>  _itemList;
  ZwVirtuallLinearMemBuf*             _pCurItem = nullptr;
  intptr_t                            _blockCapacity;
public:
  ZwVirtuallLinearMemBuf* CurItem() { return _pCurItem; }
  ZwVirtualBufList(int blockCapacity)
  {
    _blockCapacity = blockCapacity;
    _pCurItem = _itemList.NewAndAddItem();
    _pCurItem->Init(_blockCapacity);
  }

  void AddMemoryItem(intptr_t capacity)
  {
    if (capacity < _blockCapacity) capacity = _blockCapacity;
    ZwVirtuallLinearMemBuf *p = _itemList.GetNextItem(_pCurItem);
    if (!p || p->_capacity < capacity)
    {
      p =_itemList.NewItem();
      p->Init(capacity);
      _itemList.InsertAfter(_pCurItem,p);
    }
    _pCurItem = p;
  }
  
  void Reset(BOOL bHard)
  {
    for (ZwVirtuallLinearMemBuf *p = _itemList.GetFirstItem();p != NULL; p =  _itemList.GetNextItem(p))
    {
      p->Reset(bHard);
    }
    _pCurItem = _itemList.GetFirstItem();
  }

  size_t GetAllocLen()
  {
    size_t allocLen = 0;
    for (ZwVirtuallLinearMemBuf *p = _itemList.GetFirstItem(); p != NULL; p = _itemList.GetNextItem(p))
    {
      allocLen += p->_len;
    }
    return allocLen;
  }

  unsigned char* CheckValidLenAppend(size_t len)
  {
    unsigned char* pRet = _pCurItem->CheckValidLenAppend(len);
    if (!pRet)
    {
      AddMemoryItem(len);
      pRet = _pCurItem->CheckValidLenAppend(len);
    }

    return pRet;
  }
  ~ZwVirtualBufList()
  {
  }
};