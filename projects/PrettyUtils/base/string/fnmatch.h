#ifndef	_FNMATCH_H_
#define	_FNMATCH_H_



#define	FNM_NOMATCH	1	/* Match failed. */

#define	FNM_NOESCAPE	0x01	/* Disable backslash escaping. */
#define	FNM_PATHNAME	0x02	/* Slash must be matched by slash. */
#define	FNM_PERIOD	0x04	/* Period must be matched by period. */

PRETTYTEXT_CLASS int  rk_fnmatch(const wchar_t*, const wchar_t*, int);
PRETTYTEXT_CLASS int  rk_fnmatch(const char*, const char*, int);

#define fnmatch(a,b,c) rk_fnmatch(a,b,c)

#endif /* !_FNMATCH_H_ */
