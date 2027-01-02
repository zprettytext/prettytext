#ifndef __ZwIndexDoubleList__
#define __ZwIndexDoubleList__

#define DYNAMICARRAY_INDEX_ARRAY_SIZE 256

template <class T>
class ZwIndexDoubleList
{
public:
  ZwIndexDoubleList(int capacity):_elementPool(128*1024*1024)
  {
    _p_index_table = NULL;
    reset(capacity);
  }

  ~ZwIndexDoubleList()
  {
    SAFE_FREE(_p_index_table);
  }

  void reset(int capacity = -1)
  {
    _elementPool.Reset(true);
    _list_item.Reset();
    _size = 0;
    if (capacity > 0)
    {
       _index_capcity = 0;
       SAFE_FREE(_p_index_table);
       int len = 1 + capacity/DYNAMICARRAY_INDEX_ARRAY_SIZE;
       _p_index_table = (T***)malloc(len*sizeof(T***));
       if (_p_index_table)
       {
         memset(_p_index_table, 0, len * sizeof(T***));
         _table_item_size = DYNAMICARRAY_INDEX_ARRAY_SIZE;
         _index_capcity = len;
       }
    }
    else if (nullptr != _p_index_table)
    {
      // Keeping the table (same capacity) must not keep its entries: they point at nodes the
      // Reset just dropped, and DeleteItem()/GetItemAddrByPosition() walk it until a NULL.
      memset(_p_index_table, 0, (size_t)_index_capcity * sizeof(T***));
    }
  }

  void Reverse(int nSize = -1)
  {
    if (nSize == -1) nSize = _size;
    _list_item.Reverse(nSize);

    int nIndex = 0;
    for(T** pp = _list_item.GetFirstItem();pp != NULL && nIndex != nSize; pp = _list_item.GetNextItem(pp))
    {
      if (nIndex%_table_item_size == 0)
      {
        _p_index_table[nIndex/_table_item_size] = pp;
      }
      nIndex++;
    }
  }

  void InsertItem(T *pItem2, int len)
  {
    T* newItem = (T*)_elementPool.CheckValidLenAppend(len);
    memcpy(newItem, pItem2, len);
    T **p = _list_item.NewAndAddItem();
    *p = newItem;

    // The appended node sits at row `_size`; every row multiple of the table size starts a new
    // bucket, so the bucket is filed with the node that starts it. Filing after the increment
    // put the *last* node of the previous bucket there, which made GetItemByPosition() return
    // the row before every 256-row boundary.
    if (_size % _table_item_size == 0 && _size / _table_item_size < _index_capcity)
    {
      _p_index_table[_size / _table_item_size] = p;
    }
    _size++;
  }

  // Inserts a copy of *pItem before row `index`; `index` outside [0, _size) appends instead.
  // The bucket table is kept correct, so GetItemByPosition()/DeleteItem() stay usable.
  // False when the element pool or the node list is exhausted (nothing is inserted then).
  bool InsertItemBefore(int index, T *pItem2, int len)
  {
    if (index < 0 || index >= _size)
    {
      InsertItem(pItem2, len);
      return true;
    }

    T* newItem = (T*)_elementPool.CheckValidLenAppend(len);
    if (nullptr == newItem) return false;
    memcpy(newItem, pItem2, len);

    // Append a node, then unlink it and insert it before the row currently at `index`.
    // DelItemRetNextItem(..., false) only unlinks, so the node stays valid.
    T **node = _list_item.NewAndAddItem();
    if (nullptr == node) return false;
    *node = newItem;

    T **at = GetItemAddrByPosition(index);
    if (nullptr == at)
    {
      _list_item.DelItemRetNextItem(node);
      return false;
    }
    _list_item.DelItemRetNextItem(node, false);
    _list_item.InsertBefore(at, node);
    _size++;

    // Rows from `index` on moved by one node, so every bucket from there is re-filed. Done from
    // the head because that is the cheapest way to be exact (the move shifts whole buckets).
    int pos = 0;
    for (T** p = _list_item.GetFirstItem(); nullptr != p; p = _list_item.GetNextItem(p), ++pos)
    {
      if (pos % _table_item_size == 0 && pos / _table_item_size < _index_capcity)
      {
        _p_index_table[pos / _table_item_size] = p;
      }
    }
    return true;
  }

  void DeleteItem(int index)
  {
    T** pp = GetItemAddrByPosition(index);
    if (pp)
    {
      int start_index = (index + _table_item_size - 1 )/_table_item_size;

      for (int i = start_index; _p_index_table[i] != NULL; i++)
      {
        _p_index_table[i] = _list_item.GetNextItem(_p_index_table[i]);
      }
      _list_item.DelItemRetNextItem(pp);

	  _size--;
    }
  }
  
  void OrderItems(int order_type,int itemCount = -1)
  {
    if (itemCount >= _size || itemCount < 0) itemCount = _size;
    if (itemCount < 2) return;

    if (!_binder_compare_fn.isbinded())
    {
      printf("_binder_compare_fn is null just return\n");
      return;
    }

    int order_pos = 0;
    T **ppTmp = NULL;
    T** pp1 = _list_item.GetFirstItem();
    T** pp2 = NULL;
    T** ppSwap = NULL;
    
   
    int intsert_pos = 0;

    int   swap_start = 0;
    int   swap_end = 0;
    BOOL  bFind = FALSE;
    BOOL  bCountueFind = FALSE;
    
    int temp = 0;
    do 
    {
      pp1 = _list_item.GetNextItem(pp1);
      order_pos = 1;
      while(pp1)
      {
        pp2 = _list_item.GetNextItem(pp1);
        bFind = FALSE;
        temp = 1 + order_pos/_table_item_size;
        for (int i = 0; i < temp && _p_index_table[i] != NULL; i++)
        {
          if (_binder_compare_fn.callfun(order_type,*pp1,*(_p_index_table[i])) <= 0)
          {
            intsert_pos = i*_table_item_size;
            ppSwap = _p_index_table[i];
            bFind = TRUE;
            break;
          }
        }

        bCountueFind = TRUE;
        if (!bFind)
        {
          ppTmp = _list_item.GetPrevItem(pp1);
          if (_binder_compare_fn.callfun(order_type,*pp1,*ppTmp) >= 0)
          {
            intsert_pos = order_pos ;
            ppSwap = pp1;
            bCountueFind = FALSE;
          }
          else
          {
            intsert_pos = order_pos - 1;
            ppSwap = ppTmp;
          }
        }
        if(bCountueFind)
        {
          temp = intsert_pos - 1;
          ppTmp = _list_item.GetPrevItem(ppSwap);
          
          while(ppTmp)
          {
            if (_binder_compare_fn.callfun(order_type,*pp1,*ppTmp) >= 0)
            {
              ppSwap = _list_item.GetNextItem(ppTmp);
              intsert_pos = temp + 1;
              break;
            }

            ppTmp = _list_item.GetPrevItem(ppTmp);
            temp--;
          }
          
          if (ppTmp == NULL)
          {
            ppSwap = _p_index_table[0];
            intsert_pos = 0; 
          }
        }

        if (intsert_pos != order_pos)
        {
          swap_start = intsert_pos;
          swap_end = order_pos;


          if (swap_end%_table_item_size == 0 )
          {
            temp = swap_end/_table_item_size;
            _p_index_table[temp] = _list_item.GetPrevItem(pp1);
            swap_end--;
          }

          _list_item.DelItemRetNextItem(pp1,false);
          _list_item.InsertBefore(ppSwap,pp1);

          for (int i = (swap_start + _table_item_size - 1)/_table_item_size; swap_end > i*_table_item_size && _p_index_table[i] != NULL; i++)
          {
            _p_index_table[i] = _list_item.GetPrevItem(_p_index_table[i]);
          }
        }

        pp1 = pp2;
        order_pos++;

        if (order_pos >= itemCount) break;
#if 0
        int ffff = 0;
        T** pp4;
        BOOL bErr = 0;
        for(T** pp3 = _list_item.GetFirstItem();ffff < order_pos-1; pp3 = _list_item.GetNextItem(pp3))
        {
          pp4 = _list_item.GetNextItem(pp3);
          if ((*pp3)->_file_size > (*pp4)->_file_size)
          {
            bErr = 1;
            break;
          }
          ffff++;
        }
        if (bErr) 
        {
          printf("error: %d\n",order_pos);
          break;
        }
#endif
      }

    } while (0);
  }

  int FilterItems(const std::function<bool(T*)>& callbackFun)
  {
    int ret = 0;

    T** pp = _list_item.GetFirstItem();
    if (pp)
    {
      T* pTmp = NULL;
      for (T** pp1 = _list_item.GetFirstItem(); pp1 != NULL; pp1 = _list_item.GetNextItem(pp1))
      {
        if (callbackFun(*pp1))
        {
          pTmp = *pp;
          *pp = *pp1;
          *pp1 = pTmp;
          pp = _list_item.GetNextItem(pp);
          ret++;
        }
      }
    }

    return ret;
  }


  T* GetItemByPosition(int pos)
  {
      if (pos < 0 || 0 == _size)
      {
          return nullptr;
      }

    T* ret = NULL;
    

    if (pos >= (int)_size) return ret;
    
    int base_index  = pos/_table_item_size;

    if (_p_index_table[base_index] != NULL)
    {
      T **p = _p_index_table[base_index];
      base_index = base_index*_table_item_size;

      for ( ;base_index != pos && p != 0; p = _list_item.GetNextItem(p))
      {
        base_index++;
      }
      if (base_index == pos)
      {
        ret = *p;
      }
    }
    

    return ret;
  }
  T** GetItemAddrByPosition(int pos)
  {
    T** ret = NULL;

    if (pos >= _size) return ret;

    int base_index  = pos/_table_item_size;

    if (_p_index_table[base_index] != NULL)
    {
      T **p = _p_index_table[base_index];
      base_index = base_index*_table_item_size;

      for ( ;base_index != pos && p != 0; p = _list_item.GetNextItem(p))
      {
        base_index++;
      }
      if (base_index == pos)
      {
        ret = p;
      }
    }


    return ret;
  }
	
public:
  int _table_item_size;
  ZwItemList<T *> _list_item;
  int _size;
  T ***_p_index_table;
  int _index_capcity = 0;
  zwbind3<int, int, T *, T *> _binder_compare_fn;
  zwbind3<int, int, T *, void *> _binder_filter_fn;
  ZwVirtuallLinearMemBuf   _elementPool;
};
#endif
