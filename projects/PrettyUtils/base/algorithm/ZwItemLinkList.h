#ifndef  _ZWITEM_LINKLIST_H_
#define  _ZWITEM_LINKLIST_H_
#pragma warning(push)
#pragma warning(disable : 4302)
#pragma warning(disable : 4311)
#pragma warning(disable : 4267)
typedef void (*cbPoolFree)(void* p,void* pUserData);

template <typename T> 
class ZwItemLinkList
{
    typedef struct _tagZwItemLinkList
    {
        struct   linklist_head list; //链表结构体
        T item;
    }ITEMLINKLIST;



public:
    ZwItemLinkList()
    {
        INIT_LINKLIST_HEAD(&m_itemList);
        m_nItemNum = 0;
    }
    ~ZwItemLinkList()
    {
        Reset();
    }
    void Reset()
    {
        linklist_head* p   = m_itemList.next;
        linklist_head* tmp = NULL;
        while (p) {
          tmp = p;
          p = p->next;
          delete tmp;
        }
        m_itemList.next = NULL;
        m_nItemNum = 0;
    }

    void Reset(std::function<void(void *)>fr)
    {
      linklist_head* p = m_itemList.next;
      linklist_head* tmp = NULL;
      while (p) {
        tmp = p;
        p = p->next;
        fr(tmp);
      }
      m_itemList.next = NULL;
      m_nItemNum = 0;
    }


    void ResetEx()
    {
      ITEMLINKLIST  *pos, *q;

      list_for_each_entry_safe(ITEMLINKLIST, pos, q, &m_itemList, list)
      {
        linklist_del(&m_itemList,&pos->list);
        //pos->~ITEMLINKLIST();
      }

      m_nItemNum = 0;
    }

    void ResetWithMemPool(void *pMemPool,cbPoolFree cbFree)
    {
      ITEMLINKLIST  *pos, *q;

      list_for_each_entry_safe(ITEMLINKLIST,pos,q,&m_itemList,list)
      {
        linklist_del(&m_itemList,&pos->list);

        pos->~ITEMLINKLIST();
        cbFree(pMemPool,pos);
      }

      m_nItemNum = 0;
    }

    int GetItemSize(int tailSize = 0){return sizeof(ITEMLINKLIST) + tailSize;}
    T* NewAndAddItem(bool bZeroInit = false)
    {
        ITEMLINKLIST *p = new ITEMLINKLIST;
        T* pItem = &p->item;
        if(!pItem) return NULL;
        if (bZeroInit)
        {
          memset(pItem,0,sizeof(T));
        }

        linklist_head* pInsert = &m_itemList;
        while (pInsert->next) {
          pInsert = pInsert->next;
        }

        linklist_add(&p->list, pInsert);
        m_nItemNum++;
        return &p->item;
    }
    T* NewAndAddItem(void* pBuffer,bool bZeroInit = true)
    {
      ITEMLINKLIST *ptr = new(pBuffer)ITEMLINKLIST;
 
      T* pItem = &ptr->item;
      if(!pItem) return NULL;
      if (bZeroInit)
      {
        memset(pItem,0,sizeof(T));
      }

      linklist_head* pInsert = &m_itemList;
      while (pInsert->next) {
        pInsert = pInsert->next;
      }

      ITEMLINKLIST *p = list_entry(pItem,ITEMLINKLIST,item);
      linklist_add(&p->list, pInsert);
      m_nItemNum++;
      return &p->item;
    }
    T* NewItem(void* pBuffer, bool bZeroInit = true)
    {
      ITEMLINKLIST *ptr = new(pBuffer)ITEMLINKLIST;

      T* pItem = &ptr->item;
      if (!pItem) return NULL;
      if (bZeroInit)
      {
        memset(pItem, 0, sizeof(T));
      }
      return pItem;
    }
   
    T* NewItem(int nSize)
    {
      ITEMLINKLIST *p = (ITEMLINKLIST *)malloc(sizeof(linklist_head) + nSize);
      return &p->item;
    }

    T* GetItem(void *pBuf)
    {
      return &((ITEMLINKLIST*)pBuf)->item;
    }

    void *GetItemRawBuffer(T* pItem)
    { 
       list_entry(pItem, ITEMLINKLIST, item);
    }
    

    /*void DeleteItem(T* pItem)
    {
       ITEMLINKLIST  *p = list_entry(pItem,ITEMLINKLIST,item);
       delete p;
    }*/
    void AddToHead(T* pItem)
    {
        ITEMLINKLIST  *p = list_entry(pItem,ITEMLINKLIST,item);
        linklist_add(&p->list,&m_itemList);
        
        m_nItemNum++;
    }
   
    void InsertAfter(T* pItem,T* pInsertItem)
    {
        ITEMLINKLIST  *p = list_entry(pItem,ITEMLINKLIST,item);
        ITEMLINKLIST  *pInsert = list_entry(pInsertItem,ITEMLINKLIST,item);
        linklist_add(&pInsert->list,&p->list);
        
        m_nItemNum++;
    }
   
    /*T *DelItem(T *pItem, T *pDeleteItem, bool bfreespace = true) 
    {
      T* ret = NULL;

      ITEMLINKLIST *p = list_entry(pItem, ITEMLINKLIST, item);
      ITEMLINKLIST *pDelete = list_entry(pDeleteItem, ITEMLINKLIST, item);
      ITEMLINKLIST *listRet = linklist_del(p, pDelete);

      if (listRet)
      {
        ret = &listRet->item;
      }

      if (bfreespace) {
        if (m_memPool) {
          pDelete->~ITEMLINKLIST();
          m_memPool->free_buffer(pDelete);
        } else {
          delete pDelete;
        }
      }

      m_nItemNum--;
      return ret;
    }*/
   
    /*T *PopFirstItem() 
    {
      if (p != (ITEMLINKLIST *)&m_itemList) {
        linklist_del(&p->list, &m_itemList);
        m_nItemNum--;
        return &p->item;
      }

      return NULL;
    }*/

    void DelItemSafe(T* pItem,bool bfreespace = true)
    {
        ITEMLINKLIST  *pos, *q;

        linklist_for_each_entry_safe(ITEMLINKLIST, pos, q, &m_itemList, list)
        {
          if (q && &q->item == pItem) {
            list_del(&q->list, pos);

            if (bfreespace) {
              delete pos;
            }
            m_nItemNum--;
          }
        }
    }

    T*  GetFirstItem()
    {
        if (!m_itemList.next) return NULL;
        ITEMLINKLIST  *p = list_entry(m_itemList.next,ITEMLINKLIST,list);
        if (p != (ITEMLINKLIST*)&m_itemList)
        {
            return &p->item;
        }

        return NULL;
    }

    T*  GetLastItem()
    {
      if (!m_itemList.next) return NULL;

      linklist_head* p   = m_itemList.next;
      while (p->next) {
        p = p->next;
      }
      ITEMLINKLIST  *pItem = list_entry(p, ITEMLINKLIST, list);

      return &pItem->item;
    }
   
    T*  GetNextItem(T* pItem)
    {
        ITEMLINKLIST  *p = list_entry(pItem,ITEMLINKLIST,item);
       
        if (p->list.next) {
          p = list_entry(p->list.next, ITEMLINKLIST, list);
          return &p->item;
        }

        return NULL;
    }
    
    T*  GetItemByIndex(int nIndex)
    {
        if (nIndex >= Size() || nIndex < 0) return 0;

        T* pItem = GetFirstItem();
        int nCount = 0;

        while (pItem != NULL) {
          if (nCount == nIndex) {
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

	void AdjustPtr(int diff)
  {
      if (diff == 0)
        return;

      list_head *pos = &m_itemList;

      int nCount = m_nItemNum;
      while (nCount >= 0) {
        pos->next = (struct list_head *)((char *)pos->next + diff);
        pos       = pos->next;
        nCount--;
      }
   }

private:
    linklist_head m_itemList;
    int m_nItemNum;
};
#pragma warning( pop )
#endif