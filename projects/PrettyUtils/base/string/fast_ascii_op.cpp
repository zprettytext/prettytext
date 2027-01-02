#include "stdafx.h"
#include "fast_ascii_op.h"

unsigned char  toupper_find_table[256];
unsigned char  toulower_find_table[256];
unsigned       ascci_trait_table[256] = {0};
static int bInit = 0;

void init_fast_ascii_op()
{
  int i;
  if (bInit) return;
 
  bInit = 1;
  for (i = 0; i < 256; i++)
  {
    toulower_find_table[i] = toupper_find_table[i] = i;
  }
  for (i = 0; i < 32; i++)
  {
    ascci_trait_table[i] |= (ASCII_TRAIT_CONTROL|ASCII_TRAIT_NOT_HTTP);
  }
  ascci_trait_table[127] |= ASCII_TRAIT_CONTROL;

  ascci_trait_table[9]  &= ~ASCII_TRAIT_CONTROL;
  ascci_trait_table[10] &= ~ASCII_TRAIT_CONTROL;
  ascci_trait_table[13] &= ~ASCII_TRAIT_CONTROL;

  ascci_trait_table[9] |= ASCII_TRAIT_EDITCONTROL;
  ascci_trait_table[10] |= ASCII_TRAIT_EDITCONTROL;
  ascci_trait_table[13] |= ASCII_TRAIT_EDITCONTROL;
  ascci_trait_table['h'] |= ASCII_TRAIT_EDITCONTROL;
  ascci_trait_table['H'] |= ASCII_TRAIT_EDITCONTROL;

  

  //ascci_trait_table['['] |= ASCII_TRAIT_NOT_HTTP;
  //ascci_trait_table[']'] |= ASCII_TRAIT_NOT_HTTP;
  //ascci_trait_table['('] |= ASCII_TRAIT_NOT_HTTP;
  //ascci_trait_table[')'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['{'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['}'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['^'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['\\']|= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['`'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['~'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['<'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['>'] |= ASCII_TRAIT_NOT_HTTP;
  //ascci_trait_table[':'] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table['"'] |= ASCII_TRAIT_NOT_HTTP;
  //ascci_trait_table[','] |= ASCII_TRAIT_NOT_HTTP;
  ascci_trait_table[' '] |= ASCII_TRAIT_NOT_HTTP;


  for ( i = 'a'; i <= 'z'; i++)
  {
    ascci_trait_table[i] |= ASCII_TRAIT_ATOZ|ASCII_TRAIT_NOTWORDBUND;
    toupper_find_table[i] =  i - 32;
    if (i <= 'f')
    {
      ascci_trait_table[i] |= ASCII_TRAIT_ATOF;
    }
  }

  for ( i = 'A'; i <= 'Z'; i++)
  {
    ascci_trait_table[i] |= ASCII_TRAIT_CASEATOZ|ASCII_TRAIT_NOTWORDBUND;
    toulower_find_table[i] =  i + 32;

    if (i <= 'F')
    {
      ascci_trait_table[i] |= ASCII_TRAIT_ATOF;
    }
  }

  for ( i = '0'; i <= '9'; i++)
  {
    ascci_trait_table[i] |= (ASCII_TRAIT_DIGTER|ASCII_TRAIT_NOTWORDBUND);
  }
  ascci_trait_table['_'] |=  ASCII_TRAIT_NOTWORDBUND;

  ascci_trait_table[0x0d] |= ASCII_TRAIT_ISENTER;
  ascci_trait_table[0x0a] |= ASCII_TRAIT_ISENTER;

  ascci_trait_table[32] |= ASCII_TRAIT_SAPCE;
  ascci_trait_table[9]  |= ASCII_TRAIT_SAPCE;

  ascci_trait_table['_'] |=  ASCII_TRAIT_SPECIAL;
  ascci_trait_table['-'] |=  ASCII_TRAIT_SPECIAL;


  ascci_trait_table['<'] |=  ASCII_TRAIT_XML_TRANSFER;
  ascci_trait_table['>'] |=  ASCII_TRAIT_XML_TRANSFER;
  ascci_trait_table['&'] |=  ASCII_TRAIT_XML_TRANSFER;
  ascci_trait_table['\'']|=  ASCII_TRAIT_XML_TRANSFER;
  ascci_trait_table['"'] |=  ASCII_TRAIT_XML_TRANSFER;

  ascci_trait_table['&'] |=  ASCII_TRAIT_HTML_TRANSFER;
  ascci_trait_table['<'] |=  ASCII_TRAIT_HTML_TRANSFER;
  ascci_trait_table['>'] |=  ASCII_TRAIT_HTML_TRANSFER;
  ascci_trait_table['"'] |=  ASCII_TRAIT_HTML_TRANSFER;
  ascci_trait_table[' '] |=  ASCII_TRAIT_HTML_TRANSFER;
}

int fast_is_xml_transfer(unsigned c)
{
  return (c < 256) && (ascci_trait_table[c]&ASCII_TRAIT_XML_TRANSFER);
}

int fast_is_hex(unsigned c)
{
  return (c < 256) && (ascci_trait_table[c] & (ASCII_TRAIT_DIGTER| ASCII_TRAIT_ATOF));
}

int fast_is_control(unsigned c)
{
  return (c < 256) && (ascci_trait_table[c]&ASCII_TRAIT_CONTROL);
}

int fast_is_edit_control(unsigned c)
{
	return (c < 256) && (ascci_trait_table[c]&ASCII_TRAIT_EDITCONTROL);
}

int fast_is_not_http(unsigned c)
{
  return (c > 128) || (ascci_trait_table[c] & ASCII_TRAIT_NOT_HTTP);
}

int fast_is_html_transfer(unsigned c)
{
  return (c < 256) && (ascci_trait_table[c]&ASCII_TRAIT_HTML_TRANSFER);
}

int fast_isenter(unsigned c)
{
  return (c < 256) && (ascci_trait_table[c]&ASCII_TRAIT_ISENTER);
}

int fast_isenter_char(unsigned char c) 
{
  return (ascci_trait_table[c] & ASCII_TRAIT_ISENTER);
}

int fast_toupper(unsigned c)
{
  return c >= 256 ? c:toupper_find_table[c];
}

unsigned char fast_toupper_char(unsigned char c)
{
  return toupper_find_table[c];
}

int fast_case_equal(unsigned c1,unsigned c2)
{
  if (c1 >= 256 || c2 >= 256)
  {
	  return c1 == c2;
  }
  return toupper_find_table[(unsigned char)c1] == toupper_find_table[(unsigned char)c2];
}

int fast_tolower(unsigned c)
{
  return c >= 256 ? c : toulower_find_table[c];
}

unsigned char fast_tolower_char(unsigned char c)
{
  return toulower_find_table[c];
}

int fast_isdigit(unsigned c)
{
  return c < 256 && (ascci_trait_table[(unsigned char)c]&ASCII_TRAIT_DIGTER);
}

int fast_isletter(unsigned c)
{
  return c < 256 && ascci_trait_table[(unsigned char)c]&(ASCII_TRAIT_ATOZ|ASCII_TRAIT_CASEATOZ);
}

 int  fast_checkflag(unsigned c,int flag)
 {
    return c >= 256 ? 0 : ascci_trait_table[(unsigned char)c]&(flag);
 }

int fast_issapce(unsigned c)
{
  return c < 256 &&  (ascci_trait_table[(unsigned char)c]&(ASCII_TRAIT_SAPCE|ASCII_TRAIT_ISENTER));
}

int fast_issapce_only(unsigned c)
{
  return c < 256 &&  (ascci_trait_table[(unsigned char)c]&(ASCII_TRAIT_SAPCE));
}




int is_word_boundary(unsigned c)
{
  return c >= 128 || !(ascci_trait_table[c]&ASCII_TRAIT_NOTWORDBUND);
}



//static int bits_in_char [256] = {             
//  0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4, 1, 2, 2, 3, 2, 3, 3, 4, 2,
//  3, 3, 4, 3, 4, 4, 5, 1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, 2, 3,
//  3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, 1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3,
//  4, 3, 4, 4, 5, 2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, 2, 3, 3, 4,
//  3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6, 3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5,
//  6, 6, 7, 1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, 2, 3, 3, 4, 3, 4,
//  4, 5, 3, 4, 4, 5, 4, 5, 5, 6, 2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5,
//  6, 3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, 2, 3, 3, 4, 3, 4, 4, 5,
//  3, 4, 4, 5, 4, 5, 5, 6, 3, 4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, 3,
//  4, 4, 5, 4, 5, 5, 6, 4, 5, 5, 6, 5, 6, 6, 7, 4, 5, 5, 6, 5, 6, 6, 7, 5, 6,
//  6, 7, 6, 7, 7, 8
//};
//
//int bit_one_count_char (unsigned char n)
//{
//  return bits_in_char [n&0xffu];
//}
//int bit_one_count_int (unsigned int n)
//{
//  return bits_in_char [n&0xffu]
//  + bits_in_char [(n >>8) & 0xffu]
//  + bits_in_char [(n >> 16) & 0xffu]
//  + bits_in_char [(n >> 24) & 0xffu];
//}


char *glibc_strnstr (const char *phaystack, const char *pneedle, int len)  
{  
  typedef unsigned chartype;    
  const unsigned char *haystack, *needle;  
  const unsigned char *rneedle;  
  chartype b;  
  const unsigned char *pEnd = (const unsigned char *)phaystack + len;  

  haystack = (const unsigned char *) phaystack;  

  if ((b = *(needle = (const unsigned char *) pneedle)))  
  {  
    chartype c;  
    haystack--;     /* possible ANSI violation */  

    {  
      chartype a;  
      do  
      {  
        a = *++haystack;  
        if (pEnd == haystack)  
          goto ret0;  
      }  
      while (a != b);  
    }  

    if (!(c = *++needle))  
      goto foundneedle;  
    ++needle;  
    goto jin;  

    for (;;)  
    {  
      {  
        chartype a;  
        if (0)  
jin:{  
        if ((a = *++haystack) == c)  
          goto crest;  
        }  
        else  
          a = *++haystack;  

        do  
        {  
          for (; a != b; a = *++haystack)  
          {  
            if (pEnd <= haystack || pEnd <= haystack + 1 )  
              goto ret0;  
            if ((a = *++haystack) == b)  
              break;  
          }  
        }while ((a = *++haystack) != c);  

      }  
crest:  
      {  
        chartype a;  
        {  
          const unsigned char *rhaystack;  
          if (*(rhaystack = haystack-- + 1) == (a = *(rneedle = needle)) && pEnd > rhaystack)  
            do  
            {  
              if(!a)  
                goto foundneedle;  
              if (*++rhaystack != (a = *++needle))  
                break;  
              if(!a)  
                goto foundneedle;  
            }while (*++rhaystack == (a = *++needle) && pEnd > rhaystack);  

            needle = rneedle;   /* took the register-poor aproach */  
        }  
        if(!a)  
          break;  
      }  
    }  
  }  

foundneedle:  
  return (char *) haystack;  

ret0:  
  return 0;  
}  


static char* _stristrex( const char * src, long src_len, const char * substr, long substr_len )  
{  
  char ch, chOtherCase;  
  const char * p;  
  const char * pend;  

  if ( src == NULL || 0==*src || substr == NULL || 0==*substr || src_len <= 0  )   
  {  
    return NULL;  
  }         

  ch = *substr;         
  chOtherCase = ch;     
  if ( ch >= 'a' && ch <= 'z')        
  {         
    chOtherCase = ch - 'a' + 'A';         
  }     
  else if (ch > 'A' && ch <= 'Z')         
  {         
    chOtherCase = ch - 'A' + 'a';         
  }     

  p = src;      
  pend = p + src_len;  
  while ( p < pend )         
  {         
    if ( *p == ch || *p == chOtherCase )              
    {             
      if ( _strnicmp( p, substr, substr_len ) == 0)                  
      {                 
        return (char*)p;                  
      }             
    }     
    p++;  
  }  

  return NULL;  

}   