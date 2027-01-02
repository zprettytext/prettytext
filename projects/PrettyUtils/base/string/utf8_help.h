#pragma  once
PRETTYTEXT_CLASS  extern unsigned char  utf8_look_for_table[256];
PRETTYTEXT_API int utf8_ch_number(const unsigned char *str,int find_len = -1);
PRETTYTEXT_API int utf8_str_pos(const unsigned char *str,int slen,int pos);

PRETTYTEXT_API char* utf8_substr(const unsigned char *str,  int start,  int len);
PRETTYTEXT_API int unicode_to_utf8(unsigned short *in, int insize, unsigned char *out);

PRETTYTEXT_API int utf8_codesize(unsigned char c);

PRETTYTEXT_API int  uft8_to_unicode(unsigned char*p, int &len);

/* convert UTF-8 to unicode */
PRETTYTEXT_API int UTF8toUnicode(unsigned char *ch, int *unicode);

/* convert unicode to UTF-8 */
PRETTYTEXT_API int UnicodetoUTF8(int unicode, unsigned char *p);

#define UNICODE_TO_UTF8_LEN(unicode,n)                                           \
do                                                                              \
{                                                                               \
if(unicode < 0x80) \
{n = 1;\
}                                      \
else if(unicode < 0x800)                                                \
{                                                                       \
   n =2;\
}                                                                       \
else if(unicode < 0x10000)                                              \
{                                                                       \
  n =3;                                      \
}                                                                       \
else if(unicode < 0x200000)                                             \
{                                                                       \
  n =4;                                       \
}                                                                       \
else if(unicode < 0x4000000)                                            \
{                                                                       \
  n =5;                                        \
}                                                                       \
else                                                                    \
{                                                                       \
 n =6;                                        \
}                                                                       \
}while(0)




#define UNICODE_TO_UTF8(unicode,e,n)                                           \
  do                                                                              \
{                                                                               \
  if(e && unicode != 0)                                                       \
{                                                                           \
  if(unicode < 0x80) \
{*e++ = unicode;\
  n = 1;\
}                                      \
        else if(unicode < 0x800)                                                \
{                                                                       \
  /*<11011111> < 000 0000 0000>*/                                     \
  *e++ = ((unicode >> 6) & 0x1f)|0xc0;                                \
  *e++ = (unicode & 0x3f)|0x80;    n =2;                                    \
}                                                                       \
        else if(unicode < 0x10000)                                              \
{                                                                       \
  /*<11101111> <0000 0000 0000 0000>*/                                \
  *e++ = ((unicode >> 12) & 0x0f)|0xe0;                               \
  *e++ = ((unicode >> 6) & 0x3f)|0x80;                                \
  *e++ = (unicode & 0x3f)|0x80;   n =3;                                      \
}                                                                       \
        else if(unicode < 0x200000)                                             \
{                                                                       \
  /*<11110111> <0 0000 0000 0000 0000 0000>*/                         \
  *e++ = ((unicode >> 18) & 0x07)|0xf0;                               \
  *e++ = ((unicode >> 12) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 6) & 0x3f)|0x80;                                \
  *e++ = (unicode & 0x3f)|0x80;   n =4;                                       \
}                                                                       \
        else if(unicode < 0x4000000)                                            \
{                                                                       \
  /*<11111011> <00 0000 0000 0000 0000 0000 0000>*/                   \
  *e++ = ((unicode >> 24) & 0x03)|0xf8 ;                              \
  *e++ = ((unicode >> 18) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 12) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 6) & 0x3f)|0x80;                                \
  *e++ = (unicode & 0x3f)|0x80;    n =5;                                        \
}                                                                       \
        else                                                                    \
{                                                                       \
  /*<11111101> <0000 0000 0000 0000 0000 0000 0000 0000>*/            \
  *e++ = ((unicode >> 30) & 0x01)|0xfc;                               \
  *e++ = ((unicode >> 24) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 18) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 12) & 0x3f)|0x80;                               \
  *e++ = ((unicode >> 6) & 0x3f)|0x80;                                \
  *e++ = (unicode & 0x3f)|0x80;  n =6;                                        \
}                                                                       \
}                                                                           \
}while(0)


#define UTF8_TO_UNICODE(p, e, n)                                                \
  do                                                                              \
{                                                                               \
  if(p)                                                                       \
{                                                                           \
  if(*p >= 0xfc)                                                          \
{                                                                       \
  /*6:<11111100>*/                                                    \
  e = (p[0] & 0x01) << 30;                                            \
  e |= (p[1] & 0x3f) << 24;                                           \
  e |= (p[2] & 0x3f) << 18;                                           \
  e |= (p[3] & 0x3f) << 12;                                           \
  e |= (p[4] & 0x3f) << 6;                                            \
  e |= (p[5] & 0x3f);                                                 \
  n = 6;                                                              \
}                                                                       \
        else if(*p >= 0xf8)                                                     \
{                                                                       \
  /*5:<11111000>*/                                                    \
  e = (p[0] & 0x03) << 24;                                            \
  e |= (p[1] & 0x3f) << 18;                                           \
  e |= (p[2] & 0x3f) << 12;                                           \
  e |= (p[3] & 0x3f) << 6;                                            \
  e |= (p[4] & 0x3f);                                                 \
  n = 5;                                                              \
}                                                                       \
        else if(*p >= 0xf0)                                                     \
{                                                                       \
  /*4:<11110000>*/                                                    \
  e = (p[0] & 0x07) << 18;                                            \
  e |= (p[1] & 0x3f) << 12;                                           \
  e |= (p[2] & 0x3f) << 6;                                            \
  e |= (p[3] & 0x3f);                                                 \
  n = 4;                                                              \
}                                                                       \
        else if(*p >= 0xe0)                                                     \
{                                                                       \
  /*3:<11100000>*/                                                    \
  e = (p[0] & 0x0f) << 12;                                            \
  e |= (p[1] & 0x3f) << 6;                                            \
  e |= (p[2] & 0x3f);                                                 \
  n = 3;                                                              \
}                                                                       \
        else if(*p >= 0xc0)                                                     \
{                                                                       \
  /*2:<11000000>*/                                                    \
  e = (p[0] & 0x1f) << 6;                                             \
  e |= (p[1] & 0x3f);                                                 \
  n = 2;                                                              \
}                                                                       \
        else                                                                    \
{                                                                       \
  e = p[0];                                                           \
  n = 1;                                                              \
}                                                                       \
}                                                                           \
}while(0)

#define  UFT8_TO_UNICODE2(p,e,len,maxl)\
do{\
  if (*p < 0x80)\
  {\
    e = p[0];\
    len = 1;\
  }\
  else if (*p < 0xe0 && (maxl) > 1)\
  {\
    e = (p[0] & 0x1f) << 6;\
    e |= (p[1] & 0x3f);     \
    len = 2;\
  }\
  else if (*p < 0xf0 && maxl > 2)\
  {\
    /*3:<11100000>*/ \
    e = (p[0] & 0x0f) << 12;   \
    e |= (p[1] & 0x3f) << 6; \
    e |= (p[2] & 0x3f); \
    len = 3;    \
  }\
  else if (*p < 0xf8 && maxl > 3)\
  {\
    /*4:<11110000>*/    \
    e = (p[0] & 0x07) << 18;  \
    e |= (p[1] & 0x3f) << 12; \
    e |= (p[2] & 0x3f) << 6;\
    e |= (p[3] & 0x3f);\
    len = 4; \
  }\
  else if (*p < 0xfc && maxl > 4)\
  {\
    /*5:<11111000>*/  \
    e = (p[0] & 0x03) << 24; \
    e |= (p[1] & 0x3f) << 18;\
    e |= (p[2] & 0x3f) << 12;\
    e |= (p[3] & 0x3f) << 6; \
    e |= (p[4] & 0x3f);\
    len = 5; \
  }\
  else if(maxl > 5) \
  {\
    e = (p[0] & 0x01) << 30;   \
    e |= (p[1] & 0x3f) << 24;  \
    e |= (p[2] & 0x3f) << 18;\
    e |= (p[3] & 0x3f) << 12; \
    e |= (p[4] & 0x3f) << 6; \
    e |= (p[5] & 0x3f); \
    len = 6;  \
  }\
}while(0)