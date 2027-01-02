#pragma once

enum ZW_FINDSTR_ATTRI
{  
  ZW_FINDSTR_ATTRI_SEQ_END             = 1 << 0,
  ZW_FINDSTR_ATTRI_HEIGHTLIGHT         = 1 << 2,
  ZW_FINDSTR_ATTRI_SELECT              = 1 << 3,
};


typedef struct _tagFindStrItem
{
  unsigned char   trFlag;
  unsigned char   trData;
  unsigned short  trType;
  char            ddddd[4];
}p_find_str_item;



class FindStringMmTrie:public ZwMemTrie<p_find_str_item>
{
private:
  bool _isCase = false;
public:
  FindStringMmTrie(ZwMemPool *pMemPool);
  bool GetIsCase() const { return _isCase; }
  void SetIsCase(bool val) { _isCase = val;}
  int  AddItems(const unsigned char*,int len,int flags,int nType = 0);
  int  DelBranch(const unsigned char*pStr,int len,int types);
  int  CheckTokenList(unsigned char*pToken,int len);
  unsigned char*  CheckTokenListMaxLength(unsigned char* pStr,int len,int &patermLen,int &nType,int &nIndex);
  
  p_memmtr_node<p_find_str_item>*  _find_in_childs(const p_memmtr_node<p_find_str_item>* pNode,
                    unsigned char key);
  inline BOOL _compare_node(const p_memmtr_node<p_find_str_item>* pNode,unsigned char key,bool bCase)
  {
    return bCase ? (pNode->data.trData == key) : (fast_case_equal(pNode->data.trData,key));
  }
  int  _compareTreeNode(p_find_str_item* p1,p_find_str_item* p2);
};