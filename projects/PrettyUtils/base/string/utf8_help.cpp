#include "stdafx.h"
#include "utf8_help.h"





//utf8字符长度1-6，可以根据每个字符第一个字节判断整个字符长度
//0xxxxxxx
//110xxxxx 10xxxxxx
//1110xxxx 10xxxxxx 10xxxxxx
//11110xxx 10xxxxxx 10xxxxxx 10xxxxxx
//111110xx 10xxxxxx 10xxxxxx 10xxxxxx 10xxxxxx
//1111110x 10xxxxxx 10xxxxxx 10xxxxxx 10xxxxxx 10xxxxxx
//
//定义查找表，长度256，表中的数值表示以此为起始字节的utf8字符长度
unsigned char utf8_look_for_table[] = 
{
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
  2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
  3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
  4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 1, 1
};

#define UTF8LEN(x)  utf8_look_for_table[(x)]


int utf8_codesize(unsigned char c)
{
	return UTF8LEN(c);
}
char* utf8_substr(const unsigned char *str,  int start,  int len)
{
  int src_len = utf8_ch_number(str);

  if(start >= src_len) return NULL;
  if (start + len > src_len)
  {
    len = src_len - start;
  }

  const unsigned char *sptr = str;
  for(int i = 0; i < start; ++i,sptr += UTF8LEN((unsigned char)*sptr));

  const unsigned char *eptr = sptr;
  for(int i = 0; i < len; ++i,eptr += UTF8LEN((unsigned char)*eptr));

  int retLen = (int)(eptr - sptr);
  char *retStr = (char*)malloc(retLen+1);
  memcpy(retStr, sptr, retLen);
  retStr[retLen] = 0;

  return retStr;
}


int utf8_ch_number(const unsigned char *str,int find_len )
{
  int clen =  find_len;
  if (clen < 0 ) clen = (int)strlen((char*)str);

  int len = 0;
  int tmp = 0;
  int char_bumber = 0;


  for(const unsigned char *ptr = str; len < clen; char_bumber++)
  {
    tmp = UTF8LEN((unsigned char)*ptr);
    ptr += tmp;
    len += tmp;
  }

  return char_bumber;
}

int utf8_str_pos(const unsigned char *str,int slen,int pos)
{
  int nRet = -1;
  int clen =  slen;
  if (clen < 0) clen = (int)strlen((char*)str);

  int len = 0;
  int tmp = 0;
  int go_pos = 0;

  for(const unsigned char *ptr = str; go_pos < pos && len < clen; go_pos++)
  {
    tmp = UTF8LEN((unsigned char)*ptr);
    ptr += tmp;
    len += tmp;
  }

  if (go_pos == pos)  nRet = len;
  return nRet;
}
    
int unicode_to_utf8(unsigned short *in, int insize, unsigned char *out)
{
  int             nRet = 0;
  unsigned char  *tmp = out;
  int charscount = insize / sizeof(unsigned short);

  for (int i = 0; i < charscount; i++)
  {
    unsigned short unicode = in[i];

    if (unicode >= 0x0000 && unicode <= 0x007f)
    {
      *tmp = (unsigned char)unicode;
      tmp += 1;
      nRet += 1;
    }
    else if (unicode >= 0x0080 && unicode <= 0x07ff)
    {
      //            *tmp = 0xc0 | (unicode >> 6);
      *tmp = (0xC0 | ((unicode >> 6) & 0x1F))	;
      tmp += 1;
      // *tmp = 0x80 | (unicode & (0xff >> 2));
      *tmp = (0x80 | (unicode & 0x3F));
      tmp += 1;
      nRet += 2;
    }
    else if (unicode >= 0x0800 && unicode <= 0xffff)
    {
      *tmp = 0xe0 | (unicode >> 12);
      tmp += 1;
      // *tmp = 0x80 | (unicode >> 6 & 0x00ff);
      *tmp = (0x80 | ((unicode >> 6) & 0x3F));	
      tmp += 1;
      // *tmp = 0x80 | (unicode & (0xff >> 2));
      *tmp = (0x80 | (unicode & 0x3F));	
      tmp += 1;
      nRet += 3;
    }

  }

  *tmp = '\0';
  return nRet;
}

int unicode_to_utf8(unsigned short *in, int insize, wchar_t *out)
{
  int             nRet = 0;
  wchar_t         *tmp = out;
  int charscount = insize / sizeof(unsigned short);

  for (int i = 0; i < charscount; i++)
  {
    unsigned short unicode = in[i];

    if (unicode >= 0x0000 && unicode <= 0x007f)
    {
      *tmp = (unsigned char)unicode;
      tmp += 1;
      nRet += 1;
    }
    else if (unicode >= 0x0080 && unicode <= 0x07ff)
    {
      //            *tmp = 0xc0 | (unicode >> 6);
      *tmp = (0xC0 | ((unicode >> 6) & 0x1F))	;
      tmp += 1;
      // *tmp = 0x80 | (unicode & (0xff >> 2));
      *tmp = (0x80 | (unicode & 0x3F));
      tmp += 1;
      nRet += 2;
    }
    else if (unicode >= 0x0800 && unicode <= 0xffff)
    {
      *tmp = 0xe0 | (unicode >> 12);
      tmp += 1;
      // *tmp = 0x80 | (unicode >> 6 & 0x00ff);
      *tmp = (0x80 | ((unicode >> 6) & 0x3F));	
      tmp += 1;
      // *tmp = 0x80 | (unicode & (0xff >> 2));
      *tmp = (0x80 | (unicode & 0x3F));	
      tmp += 1;
      nRet += 3;
    }

  }

  *tmp = 0;
  return nRet;
}


#define CHINA_SET_MAX 8
int outbin(FILE *fp, char ch)
{
  int i = 7;
  while(i >= 0)
  {
    fprintf(fp, "%d", ((ch >> i) & 1));
    i--;
  }
  return 0;
}

/* convert unicode to UTF-8 */
int  UnicodetoUTF8(int unicode, unsigned char *p)
{
  unsigned char *e = p;
  int nRet = 0;

  if((e != NULL))
  {
    if(unicode < 0x80) 
    {
      *e++ = unicode;
      nRet = 1;
    }
    else if(unicode < 0x800)
    {
      /*<11011111> < 000 0000 0000>*/
      *e++ = ((unicode >> 6) & 0x1f)|0xc0;
      *e++ = (unicode & 0x3f)|0x80; 
      nRet = 2;
    }
    else if(unicode < 0x10000)
    {
      /*<11101111> <0000 0000 0000 0000>*/
      *e++ = ((unicode >> 12) & 0x0f)|0xe0; 
      *e++ = ((unicode >> 6) & 0x3f)|0x80;
      *e++ = (unicode & 0x3f)|0x80; 
      nRet = 3;
    }
    else if(unicode < 0x200000)
    {
      /*<11110111> <0 0000 0000 0000 0000 0000>*/
      *e++ = ((unicode >> 18) & 0x07)|0xf0; 
      *e++ = ((unicode >> 12) & 0x3f)|0x80;
      *e++ = ((unicode >> 6) & 0x3f)|0x80;
      *e++ = (unicode & 0x3f)|0x80; 
      nRet = 4;
    }
    else if(unicode < 0x4000000)
    {
      /*<11111011> <00 0000 0000 0000 0000 0000 0000>*/
      *e++ = ((unicode >> 24) & 0x03)|0xf8 ; 
      *e++ = ((unicode >> 18) & 0x3f)|0x80;
      *e++ = ((unicode >> 12) & 0x3f)|0x80;
      *e++ = ((unicode >> 6) & 0x3f)|0x80;
      *e++ = (unicode & 0x3f)|0x80; 
      nRet = 5;
    }
    else
    {
      /*<11111101> <0000 0000 0000 0000 0000 0000 0000 0000>*/
      *e++ = ((unicode >> 30) & 0x01)|0xfc; 
      *e++ = ((unicode >> 24) & 0x3f)|0x80;
      *e++ = ((unicode >> 18) & 0x3f)|0x80;
      *e++ = ((unicode >> 12) & 0x3f)|0x80;
      *e++ = ((unicode >> 6) & 0x3f)|0x80;
      *e++ = (unicode & 0x3f)|0x80; 
      nRet = 6;
    }
  }
  return nRet;
}

/* convert UTF-8 to unicode */
int UTF8toUnicode(unsigned char *ch, int *unicode)
{
  unsigned char *p = NULL;
  int e = 0, n = 0;

  if((p = ch) && unicode)
  {
    if(*p >= 0xfc)
    {
      /*6:<11111100>*/
      e = (p[0] & 0x01) << 30;
      e |= (p[1] & 0x3f) << 24;
      e |= (p[2] & 0x3f) << 18;
      e |= (p[3] & 0x3f) << 12;
      e |= (p[4] & 0x3f) << 6;
      e |= (p[5] & 0x3f);
      n = 6;
    }
    else if(*p >= 0xf8) 
    {
      /*5:<11111000>*/
      e = (p[0] & 0x03) << 24;
      e |= (p[1] & 0x3f) << 18;
      e |= (p[2] & 0x3f) << 12;
      e |= (p[3] & 0x3f) << 6;
      e |= (p[4] & 0x3f);
      n = 5;
    }
    else if(*p >= 0xf0)
    {
      /*4:<11110000>*/
      e = (p[0] & 0x07) << 18;
      e |= (p[1] & 0x3f) << 12;
      e |= (p[2] & 0x3f) << 6;
      e |= (p[3] & 0x3f);
      n = 4;
    }
    else if(*p >= 0xe0)
    {
      /*3:<11100000>*/
      e = (p[0] & 0x0f) << 12;
      e |= (p[1] & 0x3f) << 6;
      e |= (p[2] & 0x3f);
      n = 3;
    }
    else if(*p >= 0xc0) 
    {
      /*2:<11000000>*/
      e = (p[0] & 0x1f) << 6;
      e |= (p[1] & 0x3f);
      n = 2;
    }
    else 
    {
      e = p[0];
      n = 1;
    }
    *unicode = e;
  }
  return n;
}

 int  uft8_to_unicode(unsigned char*p, int &len)
{
   int ret;

  if (*p < 0x80)
  {
    ret = p[0];
    len = 1;  
  }
  else if (*p < 0xe0)
  {
     /*2:<11000000>*/   
    ret = (p[0] & 0x1f) << 6;            
    ret |= (p[1] & 0x3f);      
    len = 2;    
  }
  else if (*p < 0xf0)
  {
    /*3:<11100000>*/ 
    ret = (p[0] & 0x0f) << 12;   
    ret |= (p[1] & 0x3f) << 6; 
    ret |= (p[2] & 0x3f); 
    len = 3;    
  }
  else if (*p < 0xf8)
  {
    /*4:<11110000>*/    
    ret = (p[0] & 0x07) << 18;     
    ret |= (p[1] & 0x3f) << 12; 
    ret |= (p[2] & 0x3f) << 6;
    ret |= (p[3] & 0x3f); 
    len = 4; 
  }
  else if (*p < 0xfc)
  {
    /*5:<11111000>*/  
    ret = (p[0] & 0x03) << 24; 
    ret |= (p[1] & 0x3f) << 18;
    ret |= (p[2] & 0x3f) << 12;
    ret |= (p[3] & 0x3f) << 6; 
    ret |= (p[4] & 0x3f);
    len = 5; 
  }
  else 
  {
    /*6:<11111100>*/                                    
    ret = (p[0] & 0x01) << 30;   
    ret |= (p[1] & 0x3f) << 24;  
    ret |= (p[2] & 0x3f) << 18;
    ret |= (p[3] & 0x3f) << 12; 
    ret |= (p[4] & 0x3f) << 6; 
    ret |= (p[5] & 0x3f); 
    len = 6;  
  }

  return ret;
}




#ifdef _DEBUG_UNICODE
int main()
{
  unsigned char ch[CHINA_SET_MAX], *p = NULL, *e = NULL, *s = NULL;
  int i = 0, n = 0, unicode = 0;

#ifdef _OUT_UNICODE_
  for(i = 1; i < 65536; i++)
  {
    p = (unsigned char *)&i;
    outbin(stdout, p[0]);
    fprintf(stdout, " ");
    outbin(stdout, p[1]);
    fprintf(stdout, " ");
    outbin(stdout, p[2]);
    fprintf(stdout, " ");
    outbin(stdout, p[3]);
    e = ch;
    s = unicodetoUTF8(i, e);
    *s = '\0';
    while(*e != 0)
    {
      fprintf(stdout, "[");
      outbin(stdout, *e++);
      fprintf(stdout, "]");
    }
  }
#endif
  //macro functions 
  sprintf((char *)ch, "%s", "你");
  e = ch;
  unicode = 0;
  UTF8_TO_UNICODE(e, unicode, n);
  fprintf(stdout, "convert UTF8_TO_UNICODE(%s, %08x, %d)\n", ch, unicode, n);
  memset((char *)ch, 0, CHINA_SET_MAX);
  e = ch;
  UNICODE_TO_UTF8(unicode, e);
  e = '\0';
  fprintf(stdout, "convert UNICODE_TO_UTF8(%08x, %s)\n", unicode, ch);
  //C functions
  unicode = 0;
  if((n = UTF8toUnicode(ch, &unicode)) > 0)
  {
    fprintf(stdout, "convert %d = UTF8toUnicode(%s, %08x)\n", n, ch, unicode);
    memset((char *)ch, 0, CHINA_SET_MAX);
    if((e = UnicodetoUTF8(unicode, ch)) > ch)
    {
      e = '\0';
      fprintf(stdout, "convert UnicodetoUTF8(%08x, %s)\n", unicode, ch);
    }
  }
  return 0;
}
#endif
