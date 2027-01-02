#include "stdafx.h"
#include <stdio.h>
#include "FindStringMmTrie.h"

FindStringMmTrie::FindStringMmTrie(ZwMemPool *pMemPool):ZwMemTrie(pMemPool)
{
  _cbCompare.bindfun(this,&FindStringMmTrie::_compareTreeNode);
}

BOOL FindStringMmTrie::_compareTreeNode(p_find_str_item* p1,p_find_str_item* p2)
{
  return (p1->trData == p2->trData);
}



p_memmtr_node<p_find_str_item>*
FindStringMmTrie::_find_in_childs(const p_memmtr_node<p_find_str_item>* pNode,unsigned char key)
{
  p_memmtr_node<p_find_str_item>* pRet = NULL;
  
  for (int i = 0; i < pNode->childNumber;i++)
  {
    if (_compare_node(&pNode->pChild[i],key,GetIsCase()))
    {
      pRet = &pNode->pChild[i];
      break;
    }
  }

  return pRet;
}


int FindStringMmTrie::CheckTokenList(unsigned char* pStr,int len)
{
  int nRet = -1;
 
  p_memmtr_node<p_find_str_item>* pNode = &_root;

  for (int i = 0; i < len; i++)
  {
    pNode = _find_in_childs(pNode,pStr[i]);
    if (pNode == NULL) break;
  }

  if (pNode && (pNode->data.trFlag&ZW_FINDSTR_ATTRI_SEQ_END))
  {
    nRet = 1;
  }

  return nRet;
}

unsigned char* FindStringMmTrie::CheckTokenListMaxLength(unsigned char* pStr,
           int len,
           int &patermLen,int &nType,int &nIndex)
{
  unsigned char* pRet = NULL;

  const p_memmtr_node<p_find_str_item>* pNode = &_root;
  const p_memmtr_node<p_find_str_item>* pTmp = NULL,*pFindNode = NULL;
  int nStart = 0;

  for (int i = 0; i < len;)
  {
    pTmp = _find_in_childs(pNode,pStr[i]);
    if (pTmp)
    {
      pNode = pTmp;
      i++;
    }
    else if(!pRet)
    {
      //should not be null, only for fix bug
      ZWASSERT (pNode->pFail);/* {
        CheckFailPtr();
        pNode = &_root;
        break;
      }*/


      pNode = pNode->pFail;
      i = nStart + pNode->depth + 1;
      nStart = i;
      continue;
    }
    else
    {
      break;
    }

    if (pNode->data.trFlag&ZW_FINDSTR_ATTRI_SEQ_END)
    {
      patermLen = pNode->depth;
      nType = pNode->data.trFlag&(ZW_FINDSTR_ATTRI_HEIGHTLIGHT|ZW_FINDSTR_ATTRI_SELECT);
      pRet  = pStr + i - patermLen;
      nIndex = pNode->data.trType;
    }
  }

  return pRet;
}


int FindStringMmTrie::AddItems(const unsigned char*pStr,int len,int flags,int nType)
{
  p_memmtr_node<p_find_str_item>* _pCurNode = &_root; 
  p_memmtr_node<p_find_str_item>* pTmpNode = NULL;

  /*char buf[4096] = {0};
  memcpy(buf,pStr,len);
  printf("AddItems: %s\n",buf);

  char buf2[4096] = {0};
  FILE *pf = fopen("myyy.txt","a+");
  sprintf(buf2,"AddItems: %s\n",buf);
  fwrite(buf2,strlen(buf2),1,pf);
  fclose(pf);*/


  for (int i = 0; i < len; i++)
  {   
    pTmpNode = _find_in_childs(_pCurNode,pStr[i]);          //在child里面搜索
    if (!pTmpNode)
    {
      pTmpNode = _add_child_to_node(_pCurNode,NULL);    //在当前节点里面添加child
      pTmpNode->depth = i + 1;
    }
    ZWASSERT(pTmpNode != NULL);
    _pCurNode = pTmpNode;
    _pCurNode->data.trData = pStr[i];
    _pCurNode->data.ddddd[0] = pStr[i];

  }

  if (len > _maxBranchLen) _maxBranchLen = len;
  _pCurNode->data.trFlag |= (ZW_FINDSTR_ATTRI_SEQ_END|flags);
  _pCurNode->data.trType = nType;
  
  return 0;
}

int FindStringMmTrie::DelBranch(const unsigned char*pStr,int len,int types)
{
  /*char buf[4096] = {0};
  memcpy(buf,pStr,len);*/
 /* printf("DelBranch: %s\n",buf);

  char buf2[4096] = {0};
  FILE *pf = fopen("myyy.txt","a+");
  sprintf(buf2,"DelBranch: %s\n",buf);
  fwrite(buf2,strlen(buf2),1,pf);
  fclose(pf);*/
  

  p_memmtr_node<p_find_str_item>* _pCurNode = &_root; 

  p_memmtr_node<p_find_str_item>** pNodCache = (p_memmtr_node<p_find_str_item>**)_pMemPool->malloc_buffer(
    (len+1)*sizeof(p_memmtr_node<p_find_str_item>*));

  pNodCache[0] = _pCurNode;
  for (int i = 0; i < len; i++)
  {   
    _pCurNode = _find_in_childs(_pCurNode,pStr[i]); //在child里面搜索
    if (!_pCurNode) break;

    pNodCache[i+1] = _pCurNode;
  }

  if (_pCurNode && (_pCurNode->data.trFlag & ZW_FINDSTR_ATTRI_SEQ_END))
  {
    int allFlags = (_pCurNode->data.trFlag & (ZW_FINDSTR_ATTRI_SELECT|ZW_FINDSTR_ATTRI_HEIGHTLIGHT));
    if (allFlags == types)
    {
      int itemLen = sizeof(p_memmtr_node<p_find_str_item>);
      _pCurNode->data.trFlag  &= ~ZW_FINDSTR_ATTRI_SEQ_END;
      for (int i = len; i > 0; i--)
      {
        if (pNodCache[i]->childNumber > 0 ) break;
        if ((pNodCache[i]->data.trFlag&ZW_FINDSTR_ATTRI_SEQ_END) && (pNodCache[i] != _pCurNode)) 
        {
          break;
        }
        if (pNodCache[i-1]->childNumber == 1)
        {
          SAFE_FREE_POOL(_pMemPool,pNodCache[i-1]->pChild);
        }
        else if (pNodCache[i] - pNodCache[i-1]->pChild < pNodCache[i-1]->childNumber-1)
        {
          intptr_t moveItems = pNodCache[i-1]->childNumber - (pNodCache[i] - pNodCache[i-1]->pChild) - 1;
          memmove(pNodCache[i],pNodCache[i] + 1,moveItems*itemLen);
        }
        pNodCache[i-1]->childNumber--;
        
      }
    }
    else
    {
       _pCurNode->data.trFlag  &= ~types;
    }
    
  }
  else
  {
    printf("del branch fail\n");
  }
  _pMemPool->free_buffer(pNodCache);
  _maxBranchLen = GetMaxBranchDepth();
  return 0;
}


void printTree (p_memmtr_node<p_find_str_item> *pNode,int blk)
{
    for(int i = 0; i < blk;i++) printf("    ");
    printf("|—<%02x>\n", pNode->data.trData);
    for (int i = 0; i < pNode->childNumber; ++i)
    {
        printTree(&pNode->pChild[i],blk+1);
    }
}


BOOL TestZwFindString()
{
  
 // ZwEditMemPool    _memPool;
 // ZwFindStringMmTrie strFind(&_memPool);

 //unsigned char* p =  (unsigned char*)_memPool.malloc_buffer(1);
 ////p[1] = '2';
 //_memPool.free_buffer(p );
 return 0;

  /*strFind.AddItems((unsigned char*)"123",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  strFind.AddItems((unsigned char*)"1234",4,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  strFind.DelBranch((unsigned char*)"1234",4);
  ZWASSERT(strFind.CheckTokenList((unsigned char*)"123",3,0) > 0);*/

 
  //strFind.AddItems((unsigned char*)"#",1,ZW_FINDSTR_ATTRI_SELECT);
  //strFind.DelBranch((unsigned char*)"#",1);
  //strFind.AddItems((unsigned char*)"#",1,ZW_FINDSTR_ATTRI_SELECT);
  //strFind.DelBranch((unsigned char*)"#",1);
  //strFind.Print();
  //strFind.BuildACFailPointInfo();

  //strFind.AddItems((unsigned char*)"ENCRYPTION",10,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.Print();
  //strFind.BuildACFailPointInfo();
  //strFind.AddItems((unsigned char*)"13456",5,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.Print();
  //strFind.AddItems((unsigned char*)"654321",6,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.Print();
  //
  //int tttt = strFind.GetMaxBranchDepth();
  //ZWASSERT(strFind.GetMaxBranchDepth() == 6);
  ////strFind.DeleteChild(&strFind._root);
  //strFind.Print();

  //strFind.DelBranch((unsigned char*)"13456",5);
  //strFind.Print();
  //strFind.DelBranch((unsigned char*)"654321",6);
  //strFind.Print();
  //strFind.DelBranch((unsigned char*)"23",2);
  ////strFind.Print();
  //ZWASSERT(strFind.GetMaxBranchDepth() == 3);

  //strFind.DelBranch((unsigned char*)"123",3);
  //ZWASSERT(strFind.CheckTokenList((unsigned char*)"123",3) < 0);
  //ZWASSERT(strFind.CheckTokenList((unsigned char*)"23",2) < 0);
  //ZWASSERT(strFind.CheckTokenList((unsigned char*)"13456",5) < 0);
  //ZWASSERT(strFind.CheckTokenList((unsigned char*)"654321",6) < 0);
  //ZWASSERT(strFind.CheckTokenList((unsigned char*)"654322",6) < 0);
  ////strFind.BuildACFailPointInfo();

  //strFind.AddItems((unsigned char*)"say",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.AddItems((unsigned char*)"she",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.AddItems((unsigned char*)"shr",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.AddItems((unsigned char*)"he",2,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.AddItems((unsigned char*)"her",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  //strFind.DelBranch((unsigned char*)"her",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  //strFind.DelBranch((unsigned char*)"he",2,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  //strFind.DelBranch((unsigned char*)"shr",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  //strFind.DelBranch((unsigned char*)"she",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  //strFind.DelBranch((unsigned char*)"say",3,ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
  //strFind.BuildACFailPointInfo();

  
  return TRUE;
}