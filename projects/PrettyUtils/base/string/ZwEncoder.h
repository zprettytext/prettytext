#pragma once
enum ZW_ENCODETYPE
{
	ZWENCODETYPE_NULL,
	ZWENCODETYPE_ANSI,
	ZWENCODETYPE_UTF8,
	ZWENCODETYPE_UNICODE,
};

class PRETTYTEXT_CLASS ZwEncoder
{
public:
	ZwEncoder()
	{
    m_nEncode = ZWENCODETYPE_NULL;
    m_nLen = 0;
    m_pOutData = NULL;
	}
	~ZwEncoder()
	{
		Reset();
	}

	PBYTE GetData()
	{
		return m_pOutData;
	}

	int DataLen()
	{
		return m_nLen;
	}

	void Reset()
	{
		if(m_pOutData != NULL)
		{
			delete [] m_pOutData;
			m_pOutData = NULL;
		}
		m_nEncode = ZWENCODETYPE_NULL;
		m_nLen = 0;
	}

	PBYTE ExchangeData()
	{
		PBYTE pRet = m_pOutData;
		m_pOutData = NULL;
		return pRet;
	}
  int GetEncoderDataLength()
  {
    return m_nLen; 
  }
	BOOL Utf8ToAnsi(const char *pstrUTF8, int len,int code_page = 0)
	{
		BOOL bRet = FALSE;
		if (Utf8ToUnicode(pstrUTF8,len))
		{
			PBYTE pData = ExchangeData();
			bRet = UnicodeToAnsi((wchar_t *)pData,m_nLen,code_page);
			delete [] pData;
		}
		return bRet;
	}

	BOOL AnsiToUtf8(const char *pstrUTF8, int len,int code_page = 0)
	{
		BOOL bRet = FALSE;
    if (CP_UTF8 == code_page) return TRUE;
		if (AnsiToUnicode(pstrUTF8,len,code_page))
		{
			PBYTE pData = ExchangeData();
			bRet = UnicodeToUtf8((wchar_t *)pData,m_nLen);
			delete [] pData;
		}
		return bRet;
	}

	BOOL Utf8ToUnicode(const char *pstrUTF8, int len)
	{
		BOOL bRet = FALSE;
		Reset();
		if (pstrUTF8 != NULL)
		{
            unsigned encodeLen =  MultiByteToWideChar(CP_UTF8, 0, pstrUTF8, len, NULL, 0);
			m_pOutData = (PBYTE)(new WCHAR[encodeLen + 1]);
			//ZeroMemory (m_pOutData, sizeof(WCHAR) * (m_nLen));
            if (m_pOutData)
            {
              MultiByteToWideChar(CP_UTF8, 0, pstrUTF8, len, (LPWSTR)m_pOutData, encodeLen);
              ((WCHAR*)m_pOutData)[encodeLen] = 0;
              m_nLen = encodeLen;
              bRet = TRUE;
            }
		}
		return bRet;
	}

	BOOL UnicodeToUtf8(const wchar_t* buf, int len)
	{
		BOOL bRet = FALSE;
		Reset();
		if (buf != NULL)
		{
           unsigned encodeLen = ::WideCharToMultiByte(CP_UTF8, 0, buf, len, NULL, 0, NULL, NULL) ;
            m_pOutData = (PBYTE)(new char[encodeLen + 1]);
            if (m_pOutData)
            {
              //ZeroMemory (m_pOutData, sizeof(char) * (m_nLen));
              ::WideCharToMultiByte(CP_UTF8, 0, buf, len, (LPSTR)m_pOutData, encodeLen, NULL, NULL);
              ((char*)m_pOutData)[encodeLen] = 0;
              m_nLen = encodeLen;
              bRet = TRUE;
            }
		
		}
		return bRet;
	}

	BOOL UnicodeToAnsi(const wchar_t *pstrUTF8, int len,int code_page = 0)
	{
		BOOL bRet = FALSE;
		Reset();
		if (pstrUTF8 != NULL)
		{
           unsigned encodeLen = ::WideCharToMultiByte((UINT)code_page, 0, pstrUTF8, len, NULL, 0, NULL, NULL);
			m_pOutData = (PBYTE)(new char[encodeLen + 1]);
            if (m_pOutData)
            {
              //ZeroMemory (m_pOutData, sizeof(char) * (m_nLen));
              ::WideCharToMultiByte((UINT)code_page, 0, pstrUTF8, len, (LPSTR)m_pOutData, encodeLen, NULL, NULL);
              ((char*)m_pOutData)[encodeLen] = 0;
              m_nLen = encodeLen;
              bRet = TRUE;
            }
			
		}
		return bRet;
	}

	BOOL AnsiToUnicode(const char* buf,int len,int code_page = 0)
	{
		BOOL bRet = FALSE;
		Reset();
		if (buf != NULL)
		{
           unsigned encodeLen = ::MultiByteToWideChar((UINT)code_page, 0, buf, len, NULL, 0) ;
			m_pOutData = (PBYTE)(new wchar_t[encodeLen + 1]);
            if (m_pOutData)
            {
           
              //ZeroMemory (m_pOutData, sizeof(wchar_t) * (m_nLen));
              ::MultiByteToWideChar((UINT)code_page, 0, buf, len, (LPWSTR)m_pOutData, encodeLen);
              ((wchar_t*)m_pOutData)[encodeLen] = 0;
              m_nLen = encodeLen;
              bRet = TRUE;
            }
		}
		return bRet;
	}


	BOOL UrlEncode(char *str);
	BOOL UrlDecode(const char *str);
private:
	PBYTE	m_pOutData;
	unsigned m_nLen;
	DWORD	m_nEncode;
};