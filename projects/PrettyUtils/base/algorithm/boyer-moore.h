#pragma  once

PRETTYTEXT_CLASS void  generate_alpha_skip(const char* find, unsigned f_len, unsigned skip_lookup[], const int case_sensitive);
PRETTYTEXT_CLASS int is_prefix(const char* s, const size_t s_len, const size_t pos, const int case_sensitive);
PRETTYTEXT_CLASS size_t suffix_len(const char* s, const size_t s_len, const size_t pos, const int case_sensitive);
PRETTYTEXT_CLASS void generate_find_skip(const char* find, const size_t f_len, size_t* skip_lookup, const int case_sensitive);



PRETTYTEXT_CLASS const char* boyer_moore_strnstr(const char* s, const char* find, const size_t s_len, const size_t f_len,
  const unsigned alpha_skip_lookup[], const size_t* find_skip_lookup);
PRETTYTEXT_CLASS const char* boyer_moore_strncasestr(const char* s, const char* find, const size_t s_len, const size_t f_len,
  const unsigned alpha_skip_lookup[], const size_t* find_skip_lookup);

enum STR_SEARCH_FLAG
{
  STR_SEARCH_FLAG_CASE = 1 << 0
  , STR_SEARCH_FLAG_WORDBOUND = 1 << 1
};
