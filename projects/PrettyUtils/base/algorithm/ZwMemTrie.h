#pragma once

#pragma pack(push, 1)

template<class T> 
struct p_memmtr_node
{
  unsigned char   flags;
  unsigned char   childNumber;
  unsigned short  depth;
  p_memmtr_node<T>*   pChild;
  p_memmtr_node<T>*   pFail;
  T              data;
};

#pragma pack(pop) 

template<class T> 
class ZwMemTrie
{
public:
  ZwMemTrie(ZwMemPool *pMemPool):_pMemPool(pMemPool)
  {
    //_pMemPool = new ZwSystemMemPool; //for test mem pool
    memset(&_root,0,sizeof(_root));
    _maxBranchLen = 0;
  }
  void SetMemPool(ZwMemPool *pMemPool)
  {
    _pMemPool = pMemPool;
  }

  void ResetTree()
  {
	if (_root.childNumber == 0) return;

    std::queue<p_memmtr_node<T>*> tmpQueue;
    std::stack<p_memmtr_node<T>*> tmpStack2;
 
    tmpQueue.push(&_root);
    p_memmtr_node<T> *pNode = NULL;

    while(tmpQueue.size() > 0)
    {
      pNode = tmpQueue.front();
      tmpQueue.pop();
      tmpStack2.push(pNode);

      for (int i = 0; i < pNode->childNumber; i++)
      {
        if (pNode->pChild[i].childNumber > 0)
        {
          tmpQueue.push(&pNode->pChild[i]);
        }
      }
    }

    while(tmpStack2.size() > 0)
    {
       pNode = tmpStack2.top();
       tmpStack2.pop();
       SAFE_FREE_POOL(_pMemPool,pNode->pChild);
    }

    memset(&_root,0,sizeof(_root));
    _maxBranchLen = 0;
  }

  int GetMaxBranchDepth()
  {
    int ret = 0;
    std::stack<p_memmtr_node<T>*> tmpStack;
   
    tmpStack.push(&_root);
    p_memmtr_node<T> *pNode = NULL;

    while(tmpStack.size() > 0)
    {
      pNode = tmpStack.top();
      tmpStack.pop();
    
      for (int i = 0; i < pNode->childNumber; i++)
      {
        if (pNode->pChild[i].depth > ret)
        {
          ret = pNode->pChild[i].depth;
        }
        if (pNode->pChild[i].childNumber > 0)
        {
          tmpStack.push(&pNode->pChild[i]);
        }
      }
    }
    return ret;
  }


  int CheckFailPtr()
  {
    return 0;
    int ret = 0;
    std::stack<p_memmtr_node<T> *> tmpStack;

    tmpStack.push(&_root);
    p_memmtr_node<T> *pNode = NULL;

    while (tmpStack.size() > 0) {
      pNode = tmpStack.top();
      tmpStack.pop();

      for (int i = 0; i < pNode->childNumber; i++) {
        if (pNode->pChild[i].pFail== NULL) {
        }
        if (pNode->pChild[i].childNumber > 0) {
          tmpStack.push(&pNode->pChild[i]);
        }
      }
    }
    return ret;
  }



  int BuildACFailPointInfo()
  {
    int ret = 0;
    std::queue<p_memmtr_node<T>*> tmpQueue;

    tmpQueue.push(&_root);
    p_memmtr_node<T> *pNode = NULL;
    _root.pFail = &_root;
    p_memmtr_node<T> *pTmp  = NULL;
    BOOL bFindinChild = FALSE;

    while(tmpQueue.size() > 0)
    {
      pNode = tmpQueue.front();
      tmpQueue.pop();

      for (int i = 0; i < pNode->childNumber; i++)
      {
        tmpQueue.push(&pNode->pChild[i]);
        pNode->pChild[i].pFail = pNode->pFail;
        
        if (pNode->pFail != pNode)
        {
          bFindinChild = FALSE;
          while(1)
          {
            pTmp = pNode->pChild[i].pFail;
            for (int j = 0; j < pTmp->childNumber; j++)
            {
              if (_cbCompare.quick_callfun(&pTmp->pChild[j].data, &pNode->pChild[i].data))
              {
                bFindinChild = TRUE;
                pNode->pChild[i].pFail = &pTmp->pChild[j];
                break;
              }
            }

            if (bFindinChild || pTmp == &_root) break;
            pNode->pChild[i].pFail = pTmp->pFail;
          }
        }
      }
    }
     CheckFailPtr();
    return ret;
  }

  int AddItems(T *pItem,int len)
  {
    p_memmtr_node<T>* _pCurNode = &_root; 
    p_memmtr_node<T>* pTmpNode = NULL;

    for (int i = 0; i < len; i++)
    {   
      pTmpNode = _find_in_childs(_pCurNode,&pItem[i]);          //在child里面搜索
      if (!pTmpNode)
      {
         pTmpNode = _add_child_to_node(_pCurNode,&pItem[i]);    //在当前节点里面添加child
         pTmpNode->depth = i + 1;
      }
      ZWASSERT(pTmpNode != NULL);
      _pCurNode = pTmpNode;
    }

    if (len > _maxBranchLen) _maxBranchLen = len;
   
    return 0;
  }

  p_memmtr_node<T>* _find_in_childs(p_memmtr_node<T>* pNode,T* pdata)
  {
    p_memmtr_node<T>* pRet = NULL;

    if (pNode->pChild <= 0) return pRet;

    for (int i = 0; i < pNode->childNumber;i++)
    {
      if (_cbCompare.quick_callfun(&pNode->pChild[i].data,pdata))
      {
        pRet = &pNode->pChild[i];
        break;
      }
    }

    return pRet;
  }



  p_memmtr_node<T>* _add_child_to_node(p_memmtr_node<T>* pNode,T *data)
  {
    p_memmtr_node<T>* pRet = NULL;

    if (pNode->childNumber > 0)
    {
      pNode->pChild = (p_memmtr_node<T>*)_pMemPool->realloc_buffer(pNode->pChild,
        (pNode->childNumber + 1)*sizeof(p_memmtr_node<T>),TRUE,(pNode->childNumber)*sizeof(p_memmtr_node<T>));
    }
    else
    {
      pNode->pChild = (p_memmtr_node<T>*)_pMemPool->malloc_buffer(sizeof(p_memmtr_node<T>),TRUE);
    }
    pRet = &pNode->pChild[pNode->childNumber];

    memset(pRet,0,sizeof(p_memmtr_node<T>));
    if (data)
    {
      pNode->pChild[pNode->childNumber].data = *data;
    }
    pNode->childNumber++;
    return pRet;
  }

public:
  int _maxBranchLen;
  p_memmtr_node<T> _root;
  zwbind2<int,T*,T*>_cbCompare;
  ZwMemPool *_pMemPool;
};