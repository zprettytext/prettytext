#pragma once
#include <cstring>
#include <xstring>
#include <algorithm>
#include <tchar.h>
#include <codecvt>
#include <windows.h>
#include <sstream>
#include <iostream>
#include <fstream>
#include <streambuf>
#include <vector>
#pragma warning(disable:4267) 
#define ZW_IMP1(ret,name,func, P1)                                                                                 \
  inline static ret name(P1 p1) { return func(p1); }
#define ZW_IMP2(ret, name,func, P1, P2)                                                                             \
  inline static ret name(P1 p1, P2 p2) { return func(p1, p2); }
#define ZW_IMP3(ret, name,func, P1, P2, P3)                                                                         \
  inline static ret name(P1 p1, P2 p2, P3 p3) { return func(p1, p2, p3); }
#define ZW_IMP4(ret, name,func, P1, P2, P3, P4)                                                                     \
  inline static ret name(P1 p1, P2 p2, P3 p3, P4 p4) { return func(p1, p2, p3, p4); }

ZW_IMP1(size_t, ZwStrLen,strlen, const char *)
ZW_IMP1(size_t, ZwStrLen,wcslen, const wchar_t *)

ZW_IMP2(int,ZwStrcmp, strcmp, const char *, const char *)
ZW_IMP2(int,ZwStrcmp, wcscmp, const wchar_t *, const wchar_t *)

//inline static void GetConstBlankStr(std::string &s) 
//{
//  s = "\r\n\t ";
//}
//
//inline static void GetConstBlankStr(std::wstring &s)
//{
//  s = L"\r\n\t ";
//}

inline static bool ZwIsspace(int ch)
{
  return ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t';
}

template <class T> inline static int _strnicmp(const T *p1, const T *p2, size_t n)
{
  int c1, c2;
  do {
    if (n-- == 0) {
      return 0;
    }

    c1 = towlower(*p1++);
    c2 = towlower(*p2++);
  } while ((c1) && (c1 == c2));

  return (int)(c1 - c2);
}

inline static int zw_astr_nicmp(const char *p1, const char *p2, size_t n)
{
  return _strnicmp(p1, p2, n);
}

inline static int zw_wstr_nicmp(const wchar_t *p1, const wchar_t *p2, size_t n)
{
  return _strnicmp(p1, p2, n);
}

ZW_IMP3(int, ZwStrnicmp, _strnicmp, const char *,const char *,size_t)
ZW_IMP3(int, ZwStrnicmp, _strnicmp, const wchar_t *,const wchar_t *,size_t)

inline static int ZwStrNCompare(const char *p1, const char *p2, size_t n)
{
  return (CompareStringA(LOCALE_USER_DEFAULT, 0, p1, n, p2, n) - CSTR_EQUAL);
}

inline static int ZwStrNCompare(const wchar_t *p1, const wchar_t *p2, size_t n)
{
  return (CompareStringW(LOCALE_USER_DEFAULT, 0, p1, n, p2, n) - CSTR_EQUAL);
}
