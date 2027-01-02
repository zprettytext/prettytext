#ifndef  _ZWERRORINFO_H_
#define  _ZWERRORINFO_H_

enum ZWERROR_CODE {
  ZWERR_PATH_NON_EXIST = -10000,
  ZWERR_NOSUPPORT_FILETYPE,
  ZWERR_OPENFILE_FAIL,
  ZWERR_UNKNOW = -1,
  ZWERR_NULL = 0,
};

PRETTYTEXT_CLASS const char*    ZwGetErrorInfoA(intptr_t err_code);
PRETTYTEXT_CLASS const wchar_t* ZwGetErrorInfoW(intptr_t err_code,wchar_t* buffer,int buffer_len);

#ifdef WIN32
PRETTYTEXT_CLASS void ZwSystemErrorInfo(char* buffer, int len);
PRETTYTEXT_CLASS void ZwTlsSetLastError(intptr_t err_code);
PRETTYTEXT_CLASS intptr_t  ZwTlsGetLastError();
PRETTYTEXT_CLASS const char* ZwTlsGetLastErrorInfoA();
PRETTYTEXT_CLASS const wchar_t* ZwTlsGetLastErrorInfoW(wchar_t* buffer,int buffer_len);
#endif
#define  ZWIS_SUCCESS(e) (e >=0)
#define  ZWIS_FAILED(e) (e < 0)
#endif