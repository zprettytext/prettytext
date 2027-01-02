#ifndef _ZWFILE_H_
#define _ZWFILE_H_
class ZwFile
{
public:
  bool seek(int nPos)
  {
    bool bRet = false;
    if (nPos >= 0 && nPos < get_len()) {
      fseek(m_fp, nPos, SEEK_SET);
      bRet = true;
    }
    return bRet;
  }

  intptr_t write(const void *pData, intptr_t nLen) 
  { 
    return writefile(pData, nLen);
  }

  intptr_t write_str(const char *pData) 
  { 
    return writefile(pData, strlen(pData)); 
  }

  intptr_t read(void *pData, int nLen) 
  { 
    return readfile(pData, nLen); 
  }

  intptr_t read(void *pData, int nLen, int nPos)
  {
    intptr_t ret = 0;
    if (seek(nPos)) {
      ret = readfile(pData, nLen);
    }

    return ret;
  }

  intptr_t write(const void *pData, intptr_t nLen, int nPos)
  {
    intptr_t ret = 0;

    if (seek(nPos)) {
      ret = writefile(pData, nLen);
    }

    return ret;
  }

  int get_len()
  {
    int dwRet = -1;

    if (m_fp != nullptr) {
      long currpos = ftell(m_fp);
      fseek(m_fp, 0, SEEK_END);
      dwRet = ftell(m_fp);
      fseek(m_fp, currpos, SEEK_SET);
    }

    return dwRet;
  }

  ZwFile() { m_fp = nullptr; }
  ~ZwFile() { close(); }

  ZwFile(const wchar_t *lpszPath, const wchar_t *dwMode = L"rb") { open(lpszPath, dwMode); }

  bool open(const wchar_t *lpszPath, const wchar_t *mode = L"rb")
  {
    bool ret = false;

    close();

    _wfopen_s(&m_fp,lpszPath, mode);
    if (m_fp != nullptr) {
      ret = true;
    } 
    return ret;
  }

  intptr_t getcontent(const wchar_t *lpszPath, void *pBuf, int dwLen)
  {
    intptr_t dwRet = 0;
    if (open(lpszPath)) {
      int len = get_len();
      if (dwLen > len) {
        dwLen = len;
      }
      dwRet = readfile(pBuf, dwLen);
    }
    return dwRet;
  }

  intptr_t getcontentEx(const wchar_t *lpszPath, char **ppBuf)
  {
    intptr_t dwRet = 0;
    if (open(lpszPath)) {
      intptr_t len = get_len();
      *ppBuf     = (char *)malloc(len + 1);
      dwRet      = readfile(*ppBuf, len);
       if (dwRet > 0 && dwRet < len)
       {
         ((char*)(*ppBuf))[dwRet] = 0;
       }
    }
    return dwRet;
  }

  void close()
  {
    if (m_fp != nullptr) {
      fclose(m_fp);
      m_fp = nullptr;
    }
  }

  intptr_t readfile(void *pBuf, intptr_t dwLen)
  {
    intptr_t ret = 0;
    ret = fread(pBuf, 1, dwLen, m_fp);
    return ret;
  }

  intptr_t writefile(const void *pBuf, intptr_t dwLen)
  {
    intptr_t ret = 0;
    ret        = fwrite(pBuf, 1, dwLen, m_fp);
    return ret;
  }

private:
  FILE *m_fp = nullptr;
};
int AppendTextToFile(const char *szPath, const char *szText, intptr_t len);
#endif