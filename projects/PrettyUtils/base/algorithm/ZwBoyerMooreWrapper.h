#ifndef _BOYER_MOORE_WRAPPER_H
#define _BOYER_MOORE_WRAPPER_H
#include "boyer-moore.h"

class PRETTYTEXT_CLASS ZwBoyerMooreWrapper
{
public:
  unsigned       _alpha_skip_lookup[256] = {0};
  PrettyBuffer   _find_skip_lookup;
  ZwStatus       _searchFlags;
  PrettyBuffer   _searchBuf;
public:
  ZwBoyerMooreWrapper()
  {
    
  }
  ~ZwBoyerMooreWrapper()
  {
    
  }
  void Reset()
  {
    _searchBuf.DeInit();
  }
  void GenSearchArray()
  {
    if (_searchBuf.Size() > 0)
    {
      generate_alpha_skip(_searchBuf,_searchBuf.Size(), _alpha_skip_lookup,
        _searchFlags.GetStatus(STR_SEARCH_FLAG_CASE));
      _find_skip_lookup.Init(_searchBuf.Size()*sizeof(size_t));
      generate_find_skip(_searchBuf, _searchBuf.Size(), (size_t *)_find_skip_lookup.CharData(),
        _searchFlags.GetStatus(STR_SEARCH_FLAG_CASE));
    }
  }
  void SetSearchStr(const char* szStr,int len)
  {
    _searchBuf.Init(szStr,len);
    if (!_searchFlags.GetStatus(STR_SEARCH_FLAG_CASE))
    {
      for(int i = 0; i < _searchBuf.Size();i++)
      {
        _searchBuf[i] = tolower(_searchBuf[i]);
      }
    }
    GenSearchArray();
  }

  const char* Search(const char *szText,intptr_t len)
  {
    const char* ret = szText;
    BOOL bEndSearch = FALSE;
    intptr_t initLen = len;
    do 
    {
      if (!_searchFlags.GetStatus(STR_SEARCH_FLAG_CASE))
      {
        ret = boyer_moore_strncasestr(ret,_searchBuf,len,_searchBuf.Size(),_alpha_skip_lookup,(size_t *)_find_skip_lookup.CharData());
      }
      else
      {
        ret = boyer_moore_strnstr(ret,_searchBuf,len,_searchBuf.Size(),_alpha_skip_lookup,(size_t *)_find_skip_lookup.CharData());
      }

      if (ret)
      {
        if (_searchFlags.GetStatus(STR_SEARCH_FLAG_WORDBOUND))
        {
          do 
          {
            if (!is_word_boundary(*(ret + _searchBuf.Size()))) 
            {
              ret += _searchBuf.Size();
              len = initLen - (ret - szText);
              break;
            }
            if (ret != szText && !is_word_boundary(*(ret-1))) 
            {
              ret += _searchBuf.Size();
              len = initLen - (ret - szText);
              break;
            }
            bEndSearch = TRUE;
          } while (false);
        }
        else
        {
          bEndSearch = TRUE;
        }
      }
    } while (ret && !bEndSearch );
    

    return ret;
  }
};

#endif 