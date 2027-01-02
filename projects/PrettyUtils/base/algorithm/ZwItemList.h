#ifndef  _ZWITEM_LIST_H_
#define  _ZWITEM_LIST_H_
#pragma warning(push)
#pragma warning(disable : 4302)
#pragma warning(disable : 4311)
#pragma warning(disable : 4267)
template <typename T> 
class ZwItemList
{
    typedef struct _tagZwItemList
    {
      struct   list_head list = {nullptr,nullptr}; //链表结构体
        T item;
    }ITEMLIST;



public:
    ZwItemList()
    {
        Init();
    }
    ~ZwItemList()
    {
      Reset();
    }
    void Reset()
    {
      ITEMLIST *pos, *q;
      list_for_each_entry_safe(ITEMLIST, pos, q, &m_itemList, list)
      {
        list_del(&pos->list);
        delete (pos);
      }

      m_nItemNum = 0;
    }

    void Init()
    {
      INIT_LIST_HEAD(&m_itemList);
      m_nItemNum = 0;
    }
    

    int GetItemSize(){return sizeof(ITEMLIST);}
    T* NewAndAddItem(int size = 0, bool bZeroInit = false)
    {
        T* pItem = NewItem(size);
        if(!pItem) return NULL;
        if (bZeroInit)
        {
          memset(pItem,0,sizeof(T));
        }
        ITEMLIST *p = list_entry(pItem,ITEMLIST,item);

        list_add_tail(&p->list,&m_itemList);
        m_nItemNum++;
        return &p->item;
    }
    T* NewAndAddItem(void* pBuffer,bool bZeroInit = false)
    {
      ITEMLIST *ptr = new(pBuffer)ITEMLIST;
 
      T* pItem = &ptr->item;
      if(!pItem) return NULL;
      if (bZeroInit)
      {
        memset(pItem,0,sizeof(T));
      }
      ITEMLIST *p = list_entry(pItem,ITEMLIST,item);

      list_add_tail(&p->list,&m_itemList);
      m_nItemNum++;
      return &p->item;
    }
    T* NewItem()
    {
        ITEMLIST *p = new ITEMLIST; 
        return &p->item;
    }

    T *NewItem(int nSize)
    {
      if (nSize == 0) {
        return NewItem();
      }

      ITEMLIST *p = (ITEMLIST *)malloc(sizeof(list_head) + nSize);
      if (nullptr != p) {
        return &p->item;
      }
      return nullptr;
    }

    T* GetItem(void *pBuf)
    {
      return &((ITEMLIST*)pBuf)->item;
    }

    /*void DeleteItem(T* pItem)
    {
       ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
       delete p;
    }*/
    void AddToHead(T* pItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        list_add(&p->list,&m_itemList);
        
        m_nItemNum++;
    }
    void AddToTail(T* pItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        list_add_tail(&p->list,&m_itemList);
        
        m_nItemNum++;
    }
    void InsertAfter(T* pItem,T* pInsertItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        ITEMLIST  *pInsert = list_entry(pInsertItem,ITEMLIST,item);
        list_add(&pInsert->list,&p->list);
        
        m_nItemNum++;
    }
    void InsertBefore(T* pItem,T* pInsertItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        ITEMLIST  *pInsert = list_entry(pInsertItem,ITEMLIST,item);
        list_add(&pInsert->list,p->list.prev);
        
        m_nItemNum++;
    }
    T* DelItemRetNextItem(T* pItem,bool bfreespace = true)
    {
        T* pRet= GetNextItem(pItem);

        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        list_del(&p->list);
        
        if (bfreespace)
        {
          delete p;
        }
        m_nItemNum--;

        return pRet;
    }

    T* DelItemRetPrevItem(T* pItem, bool bfreespace = true)
    {
      T* pRet = GetPrevItem(pItem);

      ITEMLIST* p = list_entry(pItem, ITEMLIST, item);
      list_del(&p->list);

      if (bfreespace)
      {
        delete p;
      }
      m_nItemNum--;

      return pRet;
    }

    T*  PopLastItem()
    {
        ITEMLIST  *p = list_entry(m_itemList.prev,ITEMLIST,list);

        if (p != (ITEMLIST*)&m_itemList)
        {
            list_del(&p->list);
            m_nItemNum--;
            return &p->item;
        }

        return NULL;
    }
    T*  PopFirstItem()
    {
        ITEMLIST  *p = list_entry(m_itemList.next,ITEMLIST,list);

        if (p != (ITEMLIST*)&m_itemList)
        {
            list_del(&p->list);
            m_nItemNum--;
            return &p->item;
        }

        return NULL;
    }
    void DelItemSafe(T* pItem,bool bfreespace = true)
    {
        ITEMLIST  *pos, *q;

        list_for_each_entry_safe(ITEMLIST,pos,q,&m_itemList,list)
        {
            if (&pos->item == pItem)
            {
                list_del(&pos->list);
                
                if (bfreespace)
                {
                    delete pos;
                }
                m_nItemNum--;
            }
        }
    }
    
    void Reverse()
    {
      list_head  *pos = m_itemList.next;
      list_head *temp = NULL;  

      while(pos != &m_itemList)
      {
          temp = pos->prev; 
          pos->prev = pos->next; 
          pos->next = temp;
          pos = pos->prev; 
      }

      temp = pos->prev; 
      pos->prev = pos->next; 
      pos->next = temp;
    }

    void Reverse(int nSize)
    {
      if (nSize == -1) nSize = m_nItemNum;

      list_head  *pos = &m_itemList;

      int nCount = nSize;
      while(nCount > 0) 
      {
        pos = pos->next; 
        nCount--;
      }

      nCount = nSize - 1;
      list_head *temp = NULL;
      list_head *temp2 = &m_itemList;
      while(nCount > 0) 
      {
        temp = pos->prev;
        list_del(pos);
        list_add(pos,temp2);
        temp2 = pos;
        pos = temp;
        nCount--;
      }

    }

    void PrintItem()
    {
        ITEMLIST  *pos, *q;

        list_for_each_entry_safe(ITEMLIST,pos,q,&m_itemList,list)
        {
            //cout<<*(pos->pItem)<<endl;
        }
    }
    T*  GetFirstItem()
    {
        ITEMLIST  *p = list_entry(m_itemList.next,ITEMLIST,list);
        if (p != (ITEMLIST*)&m_itemList)
        {
            return &p->item;
        }

        return NULL;
    }
    T*  GetLastItem()
    {
        ITEMLIST  *p = list_entry(m_itemList.prev,ITEMLIST,list);
        if (p != (ITEMLIST*)&m_itemList)
        {
            return &p->item;
        }

        return NULL;
    }
    T*  GetNextItem(T* pItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        p = list_entry(p->list.next,ITEMLIST,list);
        if (p != (ITEMLIST*)&m_itemList)
        {
            return &p->item;
        }

        return NULL;
    }
    T*  GetPrevItem(T* pItem)
    {
        ITEMLIST  *p = list_entry(pItem,ITEMLIST,item);
        p = list_entry(p->list.prev,ITEMLIST,list);

        if (p != (ITEMLIST*)&m_itemList)
        {
            return &p->item;
        }
        return NULL;
    }
    T*  GetItemByIndex(int nIndex)
    {
        if (nIndex >= Size() || nIndex < 0) return 0;

        T* pItem = GetFirstItem();
        int nCount = 0;

        while (pItem != NULL)
        {
            if (nCount == nIndex)
            {
                return pItem;
            }
            pItem = GetNextItem(pItem);
            nCount++;
        }

        return 0;
    }
    int Size()
    {
        return m_nItemNum;
    }

	void AdjustPtr(intptr_t diff)
	{
    if (diff == 0) return;
   
		list_head  *pos = &m_itemList;

		int nCount = m_nItemNum;
		while (nCount >= 0)
		{
			pos->next = (struct list_head *)((char*)pos->next + diff) ;
			pos->prev = (struct list_head *)((char*)pos->prev + diff);
			pos = pos->next;
			nCount--;
		}
	}
private:
    list_head m_itemList;
    int m_nItemNum;
};
#pragma warning( pop )
#endif