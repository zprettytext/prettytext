#include <stdarg.h>
#include <ctype.h>

template <typename T>
class ZwExScanfFormat
{
public:
  ZwExScanfFormat()
  {
  }
  virtual ~ZwExScanfFormat(){};
  virtual int GetLength() = 0;
  virtual int CheckFoarmat(const T *szStr,T *strPara, int fixParaLen, va_list &args) = 0;

};

template <typename T>
class ZwExScanfFormatInt:public ZwExScanfFormat<T>
{
private:
    int _len = 0;
public:
  int GetLength()
  {
    return _len;
  }
  ZwExScanfFormatInt()
  {
   
  }
  virtual  int CheckFoarmat(const T *szStr,T *strPara,int fixParaLen, va_list &args)
  {
    int ret = -1;
    char buffer[64] = {0};

    int index = 0;
    if (fixParaLen > 0)
    {
      _len = fixParaLen;
      for (; *szStr != 0 && index < _len; index++)
      {
        if (!isdigit(*szStr))
        {
          break;
        }
        buffer[index] = *szStr++;
      }

      if (index != _len) return ret;
      
      ret = 0;
    }
    else
    {
      for (; *szStr != 0; index++)
      {
        if (!isdigit(*szStr))
        {
          break;
        }
        buffer[index] = *szStr++;
        _len++;
      }

      ret = 0;
    }

    if (_len > 0 && !ret)
    {
      int *p = va_arg(args, int*);
      *p = atoi(buffer);
    }

    return ret;
  }
};


template <typename T>
class ZwExScanfFormatChar:public ZwExScanfFormat<T>
{
private:
  int _len = 0;
public:
  int GetLength()
  {
    return _len;
  }
  ZwExScanfFormatChar()
  {

  }
  virtual  int CheckFoarmat(const T *szStr,T *strPara,int fixParaLen, va_list &args)
  {
    int ret = -1;
    T  ch;

    int index = 0;

    _len = 1;
    if (1 > 0)
    {
      if (*szStr != 0)
      {
        ch = *szStr;
        ret = 0;
      }
    }
    else
    {
      if (*szStr != 0)
      {
        ch = *szStr;
        ret = 0;
      }
    }

    if (_len > 0 && !ret)
    {
      T *p = va_arg(args, T*);
      *p = ch;
    }

    return ret;
  }
};


template <typename T>
class ZwExScanfFormatString:public ZwExScanfFormat<T>
{
private:
  T       *_strPara;
  const T *_szStr;
  int      _strLen;
  T       _mode[16][32];
  int     _modeLen;
  int     _bOrMode;
  int     _len = 0;

public:
  int GetLength()
  {
    return _len;
  }

  ZwExScanfFormatString()
  {

  }

  T _getFormatCharNormal(BOOL &bStartMode)
  {
    T ch = *_strPara++;
    bStartMode = FALSE;

    if (ch == '[')
    {
      if (*_strPara== '[')
      {
         _strPara++;
      }
      else
      {
         bStartMode = TRUE;
      }
    }
    else if (ch == '^' )
    {
      if (*_strPara== '^')
      {
        _strPara++;
      }
      else
      {
        bStartMode = TRUE;
      }
    }
    
    return ch;
  }

  T _getFormatCharInMode(BOOL &bEndMode)
  {
    T ch = *_strPara++;
    bEndMode = FALSE;

    if (ch == '|')
    {
      if (*_strPara== '|')
      {
        _strPara++;
      }
      else
      {
        bEndMode = TRUE;
      }
    }
    else if (ch == ']' )
    {
      if (*_strPara != ']')
      {
        bEndMode = TRUE;
      }
    }

    return ch;
  }
  BOOL ParseModeString()
  {
     _modeLen = 0;
     memset(_mode,0,sizeof(_mode));

     BOOL bEndMode;
     T    curFormatChar;

     int index = 0;
     while(*_strPara)
     {
       curFormatChar = _getFormatCharInMode(bEndMode);

       if (!bEndMode)
       {
         if (index >= 32) 
         {
           break;
         }

         if (index == 1 && curFormatChar == '-' && (_strPara[1] == '|' || _strPara[1] == ']')) // from-to mode 
         {
           _mode[_modeLen][1] = 1;
           _mode[_modeLen][0] = 1;
           _mode[_modeLen][2 + index] = *_strPara;
           _strPara += 2;
           _modeLen++;
           index = 0;
           continue;
         }

         _mode[_modeLen][2 + index++] = curFormatChar;
       }
       else
       {
         _mode[_modeLen][0] = index;
         _modeLen++;
         index = 0;
       }
     }

     return TRUE;
  }

  BOOL DoModeCompare()
  {
    BOOL bRet = TRUE;
    if (_bOrMode)
    {
      BOOL bFind = FALSE;
      while(*_szStr)
      {
        bFind = FALSE;
        for (int i = 0; i < _modeLen; i++)
        {
          if (CompareModeItem(_mode[i],_szStr,_strLen))
          {
            _len  += _mode[i][0];
            _szStr+= _mode[i][0];
            _strLen -= _mode[i][0];
            bFind = TRUE;
            break;
          }
        }
        if (!bFind) break;
      }
    }
    else
    {
      BOOL bFind = FALSE;
      while(*_szStr)
      {
        bFind = FALSE;
        for (int i = 0; i < _modeLen; i++)
        {
          if (CompareModeItem(_mode[i],_szStr,_strLen))
          {
            bFind = TRUE;
            break;
          }
        }

        if (bFind) break;
        _szStr++;
        _len++;
        _strLen--;
      }
    }

    return bRet;
  }

  BOOL CompareModeItem(T* mode,const T *str,int strLen)
  {
    BOOL bRet = FALSE;
    do 
    {
      if (_strLen < mode[0]) break;
      if (mode[1] == 0 &&  memcmp(&mode[2],str,mode[0]*sizeof(T)) == 0)
      {
        bRet = TRUE;
      }
      else
      {
        for (T ch = mode[2]; ch < mode[3]; ch++)
        {
          if (*str == ch)
          {
            bRet = TRUE;
            break;
          }
        }
      }

    } while (0);

    return bRet;
  }

  virtual  int CheckFoarmat(const T *szStr,T *strPara,int fixParaLen, va_list &args)
  {
    int ret = -1;

    _szStr = szStr;
    _strPara = strPara;

    if (fixParaLen > 0)
    {
      _len = fixParaLen;

      T *p = va_arg(args, T*);
      
      int len = fixParaLen;
     
      while(len > 0 && *szStr)
      {
        *p++ = *szStr++;
        len--;
      }
      *p = 0;
      if (len == 0) ret = 0;

      return ret;
    }

    T    curFormatChar;
    BOOL bStartMode;
    _strLen = (int)strlen(szStr);
    ret = 0;
    while(*_strPara)
    {
      bStartMode = FALSE;
      curFormatChar = _getFormatCharNormal(bStartMode);

      if (!bStartMode)
      {
        if (curFormatChar != *_szStr++)
        {
          break;
        }
        _strLen--;
      }
      else
      {
        if (curFormatChar == '^')
        {
          if (*_strPara != '[') 
          { 
            ret = -1;
            break;
          }
          _bOrMode = FALSE;
          _strPara++;
        }

        if (!ParseModeString()|| !DoModeCompare())
        {
          ret = -1;
          break;
        }
        
      }
    }

  
    if (_len > 0 && !ret)
    {
      T *p = va_arg(args, T*);
      memcpy(p,szStr,_len*sizeof(T));
      p[_len] = 0;
    }

    return ret;
  }
};




 //type va_arg( va_list arg_ptr, type );
template <typename T>
class ZwExScanf
{
private:
  const T* _szStr;
    T* _pszFormat;

public:
  T _getFormatCharNormal(BOOL &bStartFormat)
  {
    T ch = *_pszFormat++;
    bStartFormat = FALSE;

    if (ch == '%')
    {
      if (*_pszFormat== '%')
      {
         _pszFormat++;
      }
      else
      {
         bStartFormat = TRUE;
      }
    }
    /*else if (ch == '\\' && *_pszFormat== ')')
    {
      ch = *_pszFormat++;
    }*/
    
    return ch;
  }


  int _getParaString(T* szStrPara,int &fixParaLen,T &formatChar)
  {
    int nRet = -1;
    char buffer[32] = {0};

    do 
    {
      for (int i = 0; *_pszFormat; )
      {
        if (!isdigit(*_pszFormat)) break;
        buffer[i++] = *_pszFormat++;
      }

      fixParaLen = atoi(buffer);
      formatChar = *_pszFormat++;
      
      if (*_pszFormat == '(')
      {
        _pszFormat++;

        while(*_pszFormat)
        {
          if (*_pszFormat == ')')
          {
            if (*(_pszFormat+1) != ')')
            {
              _pszFormat++;
              nRet = 0;
              break;
            }
            else
            {
              *szStrPara++ = *_pszFormat++;
            }
          }
          else
          {
            *szStrPara++ = *_pszFormat++;
          }
        }

      }
      else
      {
        nRet = 0;
      }

    } while (0);

    
    return nRet;
  }

  intptr_t __cdecl do_scanf(const T* szStr,  T* pszFormat,va_list args )
  {
    _szStr = szStr;
    _pszFormat = pszFormat;

    intptr_t ret = -1;
    ZwExScanfFormat<T> *pFormat = NULL;
   
  
    do 
    {
      BOOL bStartFormat = FALSE;
      BOOL bError = FALSE;
      T curFormatChar;

      while(*_pszFormat)
      {
        curFormatChar = _getFormatCharNormal(bStartFormat);
        
        if (!bStartFormat)
        {
          if (curFormatChar != *_szStr++)
          {
            bError = TRUE;
          }
        }
        else
        {
          char strPara[1024]= {0};
          int fixParaLen = 0;
          T formatChar;
          bError = _getParaString(strPara,fixParaLen,formatChar);
          if (bError) break;
          
          switch(formatChar)
          {
          case 'd':
          case 'D':
            pFormat = new ZwExScanfFormatInt<T>;
            break;
          case 'c':
          case 'C':
            pFormat = new ZwExScanfFormatChar<T>;
            break;

          case 's':
          case 'S':
            pFormat = new ZwExScanfFormatString<T>;
            break;

          default:
            bError = TRUE;
            break;
          }

          if (!bError)
          {
           
            bError = pFormat->CheckFoarmat(_szStr,strPara,fixParaLen,args);
            _szStr += pFormat->GetLength();
            SAFE_DELETE(pFormat);
          }
        }
        if (bError) break;
      }

      if (bError) break;
    
      ret = (_szStr - szStr)/sizeof(T);
    } while (0);

    return ret;
  }
};