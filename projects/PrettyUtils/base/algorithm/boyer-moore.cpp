#include "stdafx.h"
void generate_alpha_skip(const char *find, unsigned f_len, unsigned skip_lookup[], const int case_sensitive) 
{
  unsigned i;

  for (i = 0; i < 256; i++) {
    skip_lookup[i] = f_len;
  }

  f_len--;

  for (i = 0; i < f_len; i++) {
    if (case_sensitive) {
      skip_lookup[(unsigned char)find[i]] = f_len - i;
    } else {
      skip_lookup[(unsigned char)fast_tolower_char(find[i])] = f_len - i;
      skip_lookup[(unsigned char)fast_toupper_char(find[i])] = f_len - i;
    }
  }
}

int is_prefix(const char *s, const size_t s_len, const size_t pos, const int case_sensitive)
{
  size_t i;

  for (i = 0; pos + i < s_len; i++) {
    if (case_sensitive) {
      if (s[i] != s[i + pos]) {
        return 0;
      }
    } else {
      if (fast_tolower_char(s[i]) != fast_tolower_char(s[i + pos])) {
        return 0;
      }
    }
  }

  return 1;
}

size_t suffix_len(const char *s, const size_t s_len, const size_t pos, const int case_sensitive) 
{
  size_t i;

  for (i = 0; i < pos; i++) {
    if (case_sensitive) {
      if (s[pos - i] != s[s_len - i - 1]) {
        break;
      }
    } else {
      if (fast_tolower_char(s[pos - i]) != fast_tolower_char(s[s_len - i - 1])) {
        break;
      }
    }
  }

  return i;
}

void generate_find_skip(const char *find, const size_t f_len, size_t *skip_lookup, const int case_sensitive) 
{
  size_t i;
  size_t s_len;
  size_t last_prefix = f_len;
  size_t *sl = skip_lookup;



  for (i = last_prefix; i > 0; i--) {
    if (is_prefix(find, f_len, i, case_sensitive)) {
      last_prefix = i;
    }
    sl[i - 1] = last_prefix + (f_len - i);
  }

  for (i = 0; i < f_len; i++) {
    s_len = suffix_len(find, f_len, i, case_sensitive);
    if (find[i - s_len] != find[f_len - 1 - s_len]) 
    {
      sl[f_len - 1 - s_len] = f_len - 1 - i + s_len;
    }
  }
}

size_t ag_max(size_t a, size_t b) 
{
  if (b > a) {
    return b;
  }
  return a;
}

/* Boyer-Moore strstr */
const char *boyer_moore_strnstr(const char *s, const char *find, const size_t s_len, const size_t f_len,
                                const unsigned alpha_skip_lookup[], const size_t *find_skip_lookup) 
{
  intptr_t i;
  size_t pos = f_len - 1;

  while (pos < s_len) {
    for (i = f_len - 1; i >= 0 && s[pos] == find[i]; pos--, i--) {
    }
    if (i < 0) {
      return s + pos + 1;
    }
    pos += (std::max)((int)alpha_skip_lookup[(unsigned char)s[pos]], (int)find_skip_lookup[i]);
  }

  return nullptr;
}

/* Copy-pasted from above. Yes I know this is bad. One day I might even fix it. */
const char *boyer_moore_strncasestr(const char *s, const char *find, const size_t s_len, const size_t f_len,
                                    const unsigned alpha_skip_lookup[], const size_t *find_skip_lookup) 
{
  intptr_t i;
  size_t pos = f_len - 1;

  while (pos < s_len) {
    for (i = f_len - 1; i >= 0 && (char)fast_tolower_char(s[pos]) == find[i]; pos--, i--) {
    }
    if (i < 0) {
      return s + pos + 1;
    }
    pos += (std::max)((int)alpha_skip_lookup[(unsigned char)s[pos]], (int)find_skip_lookup[i]);
  }

  return nullptr;
}