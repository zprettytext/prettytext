#include "stdafx.h"
#if defined(LIBC_SCCS) && !defined(lint)
#if 0
static wchar_t sccsid[] = "@(#)fnmatch.c	8.2 (Berkeley) 4/16/94";
#else
static wchar_t rcsid[] = "$NetBSD: fnmatch.c,v 1.11 1995/02/27 03:43:06 cgd Exp $";
#endif
#endif /* LIBC_SCCS and not lint */




#include "fnmatch.h"
#include <string.h>

#define	EOS	'\0'

static const wchar_t* rangematch(const wchar_t*, int, int);
static const char* rangematch(const char*, int, int);

int rk_fnmatch(const wchar_t *pattern, const wchar_t *string, int flags)
{
	const wchar_t *stringstart;
	wchar_t c, test;

	for (stringstart = string;;)
		switch (c = *pattern++) {
		case EOS:
			return (*string == EOS ? 0 : FNM_NOMATCH);
		case L'?':
			if (*string == EOS)
				return (FNM_NOMATCH);
			if (*string == L'/' && (flags & FNM_PATHNAME))
				return (FNM_NOMATCH);
			if (*string == L'.' && (flags & FNM_PERIOD) &&
			    (string == stringstart ||
			    ((flags & FNM_PATHNAME) && *(string - 1) == '/')))
				return (FNM_NOMATCH);
			++string;
			break;
		case L'*':
			c = *pattern;
			/* Collapse multiple stars. */
			while (c == L'*')
				c = *++pattern;

			if (*string == L'.' && (flags & FNM_PERIOD) &&
			    (string == stringstart ||
			    ((flags & FNM_PATHNAME) && *(string - 1) == L'/')))
				return (FNM_NOMATCH);

			/* Optimize for pattern with * at end or before /. */
			if (c == EOS)
				if (flags & FNM_PATHNAME)
					return (wcschr(string, L'/') == NULL ?
					    0 : FNM_NOMATCH);
				else
					return (0);
			else if (c == L'/' && flags & FNM_PATHNAME) {
				if ((string = wcschr(string, L'/')) == NULL)
					return (FNM_NOMATCH);
				break;
			}

			/* General case, use recursion. */
			while ((test = *string) != EOS) {
				if (!rk_fnmatch(pattern, string, flags & ~FNM_PERIOD))
					return (0);
				if (test == L'/' && flags & FNM_PATHNAME)
					break;
				++string;
			}
			return (FNM_NOMATCH);
		case L'[':
			if (*string == EOS)
				return (FNM_NOMATCH);
			if (*string == '/' && flags & FNM_PATHNAME)
				return (FNM_NOMATCH);
			if ((pattern =
			    rangematch(pattern, *string, flags)) == NULL)
				return (FNM_NOMATCH);
			++string;
			break;
		case L'\\':
			if (!(flags & FNM_NOESCAPE)) {
				if ((c = *pattern++) == EOS) {
					c = L'\\';
					--pattern;
				}
			}
			/* FALLTHROUGH */
		default:
			if (fast_toupper(c) != fast_toupper(*string++))
				return (FNM_NOMATCH);
			break;
		}
	/* NOTREACHED */
}

int rk_fnmatch(const char* pattern, const char* string, int flags)
{
  const char* stringstart;
  char c, test;

  for (stringstart = string;;)
    switch (c = *pattern++) {
    case EOS:
      return (*string == EOS ? 0 : FNM_NOMATCH);
    case '?':
      if (*string == EOS)
        return (FNM_NOMATCH);
      if (*string == '/' && (flags & FNM_PATHNAME))
        return (FNM_NOMATCH);
      if (*string == '.' && (flags & FNM_PERIOD) &&
        (string == stringstart ||
          ((flags & FNM_PATHNAME) && *(string - 1) == '/')))
        return (FNM_NOMATCH);
      ++string;
      break;
    case '*':
      c = *pattern;
      /* Collapse multiple stars. */
      while (c == '*')
        c = *++pattern;

      if (*string == '.' && (flags & FNM_PERIOD) &&
        (string == stringstart ||
          ((flags & FNM_PATHNAME) && *(string - 1) == '/')))
        return (FNM_NOMATCH);

      /* Optimize for pattern with * at end or before /. */
      if (c == EOS)
        if (flags & FNM_PATHNAME)
          return (strchr(string, '/') == NULL ?
            0 : FNM_NOMATCH);
        else
          return (0);
      else if (c == L'/' && flags & FNM_PATHNAME) {
        if ((string = strchr(string, '/')) == NULL)
          return (FNM_NOMATCH);
        break;
      }

      /* General case, use recursion. */
      while ((test = *string) != EOS) {
        if (!rk_fnmatch(pattern, string, flags & ~FNM_PERIOD))
          return (0);
        if (test == '/' && flags & FNM_PATHNAME)
          break;
        ++string;
      }
      return (FNM_NOMATCH);
    case '[':
      if (*string == EOS)
        return (FNM_NOMATCH);
      if (*string == '/' && flags & FNM_PATHNAME)
        return (FNM_NOMATCH);
      if ((pattern =
        rangematch(pattern, *string, flags)) == NULL)
        return (FNM_NOMATCH);
      ++string;
      break;
    case '\\':
      if (!(flags & FNM_NOESCAPE)) {
        if ((c = *pattern++) == EOS) {
          c = '\\';
          --pattern;
        }
      }
      /* FALLTHROUGH */
    default:
      if (fast_toupper(c) != fast_toupper(*string++))
        return (FNM_NOMATCH);
      break;
    }
  /* NOTREACHED */
}

static const wchar_t * rangematch(const wchar_t *pattern, int test, int flags)
{
	int negate, ok;
	wchar_t c, c2;

	/*
	 * A bracket expression starting with an unquoted circumflex
	 * wchar_tacter produces unspecified results (IEEE 1003.2-1992,
	 * 3.13.2).  This implementation treats it like '!', for
	 * consistency with the regular expression syntax.
	 * J.T. Conklin (conklin@ngai.kaleida.com)
	 */
	if (negate = (*pattern == L'!' || *pattern == L'^'))
		++pattern;

	for (ok = 0; (c = *pattern++) != ']';) {
		if (c == L'\\' && !(flags & FNM_NOESCAPE))
			c = *pattern++;
		if (c == EOS)
			return (NULL);
		if (*pattern == L'-'
		    && (c2 = *(pattern+1)) != EOS && c2 != L']') {
			pattern += 2;
			if (c2 == L'\\' && !(flags & FNM_NOESCAPE))
				c2 = *pattern++;
			if (c2 == EOS)
				return (NULL);
			if (c <= test && test <= c2)
				ok = 1;
		} else if (c == test)
			ok = 1;
	}
	return (ok == negate ? NULL : pattern);
}

static const char * rangematch(const char *pattern, int test, int flags)
{
	int negate, ok;
	char c, c2;

	/*
	 * A bracket expression starting with an unquoted circumflex
	 * wchar_tacter produces unspecified results (IEEE 1003.2-1992,
	 * 3.13.2).  This implementation treats it like '!', for
	 * consistency with the regular expression syntax.
	 * J.T. Conklin (conklin@ngai.kaleida.com)
	 */
	if (negate = (*pattern == '!' || *pattern == '^'))
		++pattern;

	for (ok = 0; (c = *pattern++) != ']';) {
		if (c == '\\' && !(flags & FNM_NOESCAPE))
			c = *pattern++;
		if (c == EOS)
			return (NULL);
		if (*pattern == '-'
		    && (c2 = *(pattern+1)) != EOS && c2 != L']') {
			pattern += 2;
			if (c2 == '\\' && !(flags & FNM_NOESCAPE))
				c2 = *pattern++;
			if (c2 == EOS)
				return (NULL);
			if (c <= test && test <= c2)
				ok = 1;
		} else if (c == test)
			ok = 1;
	}
	return (ok == negate ? NULL : pattern);
}
