#include "stdafx.h"
#include "ZwEncoder.h"
/* Converts a hex character to its integer value */  

static char from_hex(char ch) {  
	return isdigit(ch) ? ch - '0' : tolower(ch) - 'a' + 10;  
}  

/* Converts an integer value to its hex character*/  
static char to_hex(char code) {  
	static char hex[] = "0123456789abcdef";  
	return hex[code & 15];  
}  

BOOL ZwEncoder::UrlEncode(char *str)
{
	m_pOutData = (PBYTE)(new char[strlen(str) * 3 + 1]);
	char *pstr = str,*pbuf = (char*)m_pOutData;  

	while (*pstr) {  
		if (isalnum(*pstr) || *pstr == '-' || *pstr == '_' || *pstr == '.' || *pstr == '~')   
			*pbuf++ = *pstr;  
		else if (*pstr == ' ')   
			*pbuf++ = '+';  
		else   
			*pbuf++ = '%', *pbuf++ = to_hex(*pstr >> 4), *pbuf++ = to_hex(*pstr & 15);  
		pstr++;  
	}  
	*pbuf = '\0';  
	return TRUE;  
}
BOOL ZwEncoder::UrlDecode(const char *str)
{
	m_pOutData = (PBYTE)(new char[strlen(str) + 1]);
	const char* pstr = str;
	char* pbuf = (char*)m_pOutData;

	while (*pstr) {  
		if (*pstr == '%') {  
			if (pstr[1] && pstr[2]) {  
				*pbuf++ = from_hex(pstr[1]) << 4 | from_hex(pstr[2]);  
				pstr += 2;  
			}  
		} else if (*pstr == '+') {   
			*pbuf++ = ' ';  
		} else {  
			*pbuf++ = *pstr;  
		}  
		pstr++;  
	}  
	*pbuf = '\0';  
	return TRUE;  
}