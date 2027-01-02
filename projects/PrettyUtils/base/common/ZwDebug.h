#pragma once
#define  ZWDEBUG
#ifdef  ZWDEBUG
#include <sstream>
#ifdef WIN32
#define  DEBUG_OUTPUT_POS  OutputDebugStringEx("%s(%d) :%s\n",__FILE__,__LINE__,__FUNCTION__);
#ifdef  __cplusplus
extern "C" {
#endif

 _CRTIMP void __cdecl _wassert(_In_z_ const wchar_t * _Message, _In_z_ const wchar_t *_File, _In_ unsigned _Line);

#ifdef  __cplusplus
}
#endif



char* ZwReportSysTemError();
PRETTYTEXT_API void MyAssert(const char *mesg, const char *file, int line);
//#define ZWASSERT(_Expression) (void)( (!!(_Expression)) || (_wassert(_CRT_WIDE(#_Expression), _CRT_WIDE(__FILE__), __LINE__), 0) )
#ifndef FINAL_RELEASE
    #define ZWASSERT(_Expression) (void)( (!!(_Expression)) || (MyAssert((#_Expression), (__FILE__), __LINE__), 0) )
#else
    #define ZWASSERT
#endif
#define REPORT_SYS_ERRORCODE printf("%s(%d) %s: %s",__FILE__, __LINE__,__FUNCTION__,ZwReportSysTemError());
#endif

#define SET_REPORT_ERRORCODE(v,e) v = e; printf("%s(%d) %s: %s",__FILE__, __LINE__,__FUNCTION__,ZwGetErrorInfo(e));
#define REPORT_ERRORCODE(e) printf("%s(%d) %s: %s",__FILE__, __LINE__,__FUNCTION__,ZwReportSysTemError());

#else
#define  DEBUG_OUTPUT_POS
#define ZWASSERT
#define SET_REPORT_ERRORCODE(v,e) v = e;
#define REPORT_ERRORCODE
#define  DEBUG_OUTPUT_POS 
#endif

#define SPLIT_INT64_TO_INT32(value, low, high)            \
  (low)  = static_cast<int32_t>((value) & 0xFFFFFFFF);    \
  (high) = static_cast<int32_t>((value) >> 32);       

