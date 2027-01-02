#pragma  once
#include "PrettyUtils\base\algorithm\boyer-moore.h"
template<class T>
#define  MAX_STATIC_SIZE  1024
#define  FORWARD_SEARCH   0
#define  BACKWARD_SEARCH  1

class ZwKmpSearch
{
public:
  T*        _pPattern;
  int       _pattern_len;
  ZwStatus  _searchFlags;
  int*      _pNext;
  int       _next[MAX_STATIC_SIZE];
  T         _pattern[MAX_STATIC_SIZE];
public:
  ZwKmpSearch()
  {
    Init();
  }
  void Init()
  {
    _pPattern = NULL;
    _pNext    = NULL;
    _pattern_len = 0;
  }
  
  inline BOOL IsCharEqual(unsigned char  a, unsigned char  b)
  {
    if (!_searchFlags.GetStatus(STR_SEARCH_FLAG_CASE))
    {
      return  fast_toupper_char(a) == fast_toupper_char(b);
    }
    else
    {
      return  a == b;
    }
  }

  ZwKmpSearch(T *pPattern, int pattern_len, int search_direction = FORWARD_SEARCH)
  {
    Init();
    SetPattern(pPattern, pattern_len, search_direction);
  }
 
  void SetPattern(const T* pPattern,int pattern_len,int search_direction = FORWARD_SEARCH)
  {
    if (pattern_len <= MAX_STATIC_SIZE)
    {
      _pPattern = _pattern;
      _pNext = _next;
      memcpy(_pattern,pPattern,pattern_len*sizeof(T));
      _pattern_len = pattern_len;

      if (search_direction == FORWARD_SEARCH)
      {
        _get_nextval(_pPattern,_pattern_len,_pNext);
      }
      else
      {
        _reverse_get_nextval(_pPattern,_pattern_len,_pNext);
      }
    }
  }

  int Search(const T* pSearch, int search_len,int pos)
  {
    int nRet = pos;
    BOOL bEndSearch = FALSE;
    do 
    {
      nRet = _kmp_search(pSearch,search_len,_pPattern,_pattern_len,_pNext, nRet);

      if (nRet >= 0)
      {
        if (_searchFlags.GetStatus(STR_SEARCH_FLAG_WORDBOUND))
        {
          do 
          {
            if (!is_word_boundary(pSearch[nRet+_pattern_len])) 
            {
              nRet += _pattern_len;
              break;
            }
            if (nRet && !is_word_boundary(pSearch[nRet - 1])) 
            {
              nRet += _pattern_len;
              break;
            }
            bEndSearch = TRUE;
          } while (0);
        }
        else
        {
          bEndSearch = TRUE;
        }
      }
    } while (nRet >= 0 && !bEndSearch );

    return nRet; 
  }

  int ReverseSearch(const T* pSearch, int search_len,int pos)
  {
    int nRet = pos;
    BOOL bEndSearch = FALSE;
    do 
    {
      nRet = _reverse_kmp_search(pSearch,search_len,_pPattern,_pattern_len,_pNext, nRet);

      if (nRet >= 0)
      {
        if (_searchFlags.GetStatus(STR_SEARCH_FLAG_WORDBOUND))
        {
          do 
          {
            if (!is_word_boundary(pSearch[nRet + _pattern_len])) 
            {
              break;
            }
            if (nRet && !is_word_boundary(pSearch[nRet - 1])) 
            {
              break;
            }
            bEndSearch = TRUE;
          } while (0);
        }
        else
        {
          bEndSearch = TRUE;
        }
      }
    } while (nRet >= 0 && !bEndSearch );

    return nRet; 
  }

  void Reset()
  {
    _searchFlags.Reset();
    if (_pPattern != _pattern)
    {
      free(_pPattern);
      free(_pNext);
    }
    Init();
  }
	
private:
  void _get_nextval(T const* pPattern, int pattern_len,int* nextval)    
  {    
    int i = 0;    
    int j = -1;   

    nextval[i] = -1;    
    while( i < pattern_len-1 )    
    {    
      if( j == -1 || IsCharEqual(pPattern[i] ,pPattern[j]) )    
      {    
        ++i;    
        ++j;    

        if(!IsCharEqual(pPattern[i], pPattern[j]) ) 
          nextval[i] = j;     
        else    
          nextval[i] = nextval[j];    
      }    
      else                                
        j = nextval[j];    
    }    
  } 

  int _kmp_search(T const* src, int slen, T const* patn, int plen, int const* nextval, int pos)    
  {    
    int i = pos;    
    int j = 0;    
    while ( i < slen)    
    {    
      if( j == -1 || IsCharEqual(src[i], patn[j]) )    
      {    
        ++i;    
        ++j;  

        if( j >= plen )  return i-plen;   
      }    
      else    
      {    
        j = nextval[j];              
      }    
    }    

    return -1;    
  }    

  int  _reverse_kmp_search(T const* src, int slen, T const* patn, int plen, int const* nextval, int pos)  
  {
    int i = pos;    
    int j = 0;    
    while ( i >= 0)    
    {    
      if( j == -1 || IsCharEqual(src[i],patn[plen - 1 - j]))    
      {    
        --i;    
        ++j;  

        if( j >= plen )  
        {
          //printf("find pos %d\n",i+1);
          return i + 1;
        }
      }    
      else    
      {    
        j = nextval[plen - 1 - j];              
      }    
    }    

    return -1;    
  }

  void _reverse_get_nextval(T const* pPattern, int pattern_len,int* nextval)    
  {    
    int i = pattern_len-1;    
    int j = -1;    

    nextval[i] = -1;    
    while( i > 0 )    
    {    
      if( j == -1 || IsCharEqual(pPattern[i] , pPattern[pattern_len - 1 - j]) )    
      {    
        --i;    
        ++j;    

        if( !IsCharEqual(pPattern[i] ,pPattern[pattern_len - 1 - j]) ) 
          nextval[i] = j;     
        else    
          nextval[i] = nextval[pattern_len - 1- j];    
      }    
      else                                
        j = nextval[pattern_len - 1 - j];    
    }    
  }  
  
 

};


