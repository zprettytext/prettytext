#ifndef	_FSAT_ASCII_OP_H_
#define	_FSAT_ASCII_OP_H_

enum ascii_trait
{
  ASCII_TRAIT_DIGTER = 1 << 0,
  ASCII_TRAIT_ATOZ = 1 << 1,
  ASCII_TRAIT_CASEATOZ = 1 << 2,
  ASCII_TRAIT_ATOF = 1 << 3,
  ASCII_TRAIT_ISENTER = 1 << 4,
  ASCII_TRAIT_NOTWORDBUND = 1 << 5,
  ASCII_TRAIT_SAPCE = 1 << 6,
  ASCII_TRAIT_SPECIAL = 1 << 7,
  ASCII_TRAIT_XML_TRANSFER = 1 << 8,
  ASCII_TRAIT_HTML_TRANSFER = 1 << 9,
  ASCII_TRAIT_CONTROL = 1 << 10,
  ASCII_TRAIT_EDITCONTROL = 1 << 11, //use for edit line parser
  ASCII_TRAIT_NOT_HTTP = 1 << 12, //use for edit line parser
};

PRETTYTEXT_API void init_fast_ascii_op();
PRETTYTEXT_API int  fast_toupper(unsigned c);
PRETTYTEXT_API unsigned char fast_toupper_char(unsigned char c);
PRETTYTEXT_API int  fast_tolower(unsigned c);
PRETTYTEXT_API unsigned char fast_tolower_char(unsigned char c);
PRETTYTEXT_API int  fast_isdigit(unsigned c);
PRETTYTEXT_API int  fast_isenter(unsigned c);
PRETTYTEXT_API int  fast_isenter_char(unsigned char c);
PRETTYTEXT_API int  fast_isletter(unsigned c);
PRETTYTEXT_API int  fast_checkflag(unsigned c, int flag);
PRETTYTEXT_API int  fast_case_equal(unsigned c1, unsigned c2);
PRETTYTEXT_API int  is_word_boundary(unsigned c);
PRETTYTEXT_API int  fast_issapce(unsigned c);
PRETTYTEXT_API int  fast_issapce_only(unsigned c);
PRETTYTEXT_API int  fast_is_xml_transfer(unsigned c);
PRETTYTEXT_API int  fast_is_html_transfer(unsigned c);
PRETTYTEXT_API int  fast_is_control(unsigned c);
PRETTYTEXT_API int fast_is_hex(unsigned c);
PRETTYTEXT_API int  fast_is_edit_control(unsigned c);
PRETTYTEXT_API int fast_is_not_http(unsigned c);
PRETTYTEXT_API char* glibc_strnstr(const char* phaystack, const char* pneedle, int len);

PRETTYTEXT_API	extern unsigned char toupper_find_table[256];
PRETTYTEXT_API	extern unsigned char toulower_find_table[256];
PRETTYTEXT_API	extern unsigned  ascci_trait_table[256];


#endif 
