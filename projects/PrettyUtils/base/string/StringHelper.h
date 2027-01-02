#pragma once

PRETTYTEXT_CLASS std::wstring utf2w(const std::string& str);
PRETTYTEXT_CLASS std::wstring utf2w(const char* str);
PRETTYTEXT_CLASS std::string  w2utf(const wchar_t* wstr);
PRETTYTEXT_CLASS std::string  w2utf(const std::wstring& wstr);

PRETTYTEXT_CLASS std::string strip(const std::string& str);
PRETTYTEXT_CLASS std::wstring strip(const std::wstring& str);
PRETTYTEXT_CLASS std::wstring GetGuid();
PRETTYTEXT_CLASS std::string GetGuidA();
PRETTYTEXT_CLASS std::string GetMimeTypeByExtension(const std::string& fileName);
PRETTYTEXT_CLASS bool GetDomainPathFromURL(const std::wstring& url, std::wstring& domain, std::wstring& path);
PRETTYTEXT_API std::string& ReplaceString(std::string& s, const std::string& OldPattern, const std::string& NewPattern);
PRETTYTEXT_API std::wstring& ReplaceStringW(std::wstring &s, const std::wstring &OldPattern, const std::wstring &NewPattern);
PRETTYTEXT_API std::string& ReplaceStringI(std::string &s, const std::string &OldPattern, const std::string &NewPattern);
PRETTYTEXT_API std::wstring& ReplaceStringIW(std::wstring &s, const std::wstring &OldPattern, const std::wstring &NewPattern);
PRETTYTEXT_CLASS void SplitString(const std::string &AString, const std::string &ASplitStr, std::vector<std::string> &AStrings);
PRETTYTEXT_CLASS void SplitStringW(const std::wstring &AString, const std::wstring &ASplitStr, std::vector<std::wstring> &AStrings);
PRETTYTEXT_CLASS void SplitString(const std::string &AString, const std::string &ASplitStr, std::string &ALeft, std::string &ARight);
PRETTYTEXT_CLASS void SplitStringW(const std::wstring &AString, const std::wstring &ASplitStr, std::wstring &ALeft, std::wstring &ARight);
PRETTYTEXT_CLASS std::wstring FormatPathW(const std::wstring& path, const wchar_t split = '/');
PRETTYTEXT_CLASS std::string FormatPathA(const std::string& path, const char split = '/');


PRETTYTEXT_CLASS std::string ConcatString(std::vector<std::string> vecStr);
PRETTYTEXT_CLASS std::wstring ConcatStringW(std::vector<std::wstring> vecStr);
PRETTYTEXT_CLASS std::string StrFormat(const char *fmt,...);
PRETTYTEXT_CLASS std::wstring StrFormatW(const wchar_t *fmt,...);

PRETTYTEXT_CLASS std::wstring GetAppDataPath();
PRETTYTEXT_CLASS std::wstring GetDesktopPath();
PRETTYTEXT_CLASS std::wstring GetAllUserDesktopPath();
PRETTYTEXT_CLASS std::wstring GetExecPath();
PRETTYTEXT_CLASS std::wstring GetTempsPath();

PRETTYTEXT_CLASS std::wstring trimW(const std::wstring &str);
PRETTYTEXT_CLASS std::wstring ExcludeTrailingPathDelimiterW(const std::wstring &path);
PRETTYTEXT_CLASS std::wstring IncludeTrailingPathDelimiterW(const std::wstring &path);
PRETTYTEXT_CLASS std::wstring ExtractFilePathW(const std::wstring &filestr, bool IncludeBackslash);
PRETTYTEXT_CLASS std::wstring ExtractFileNameW(const std::wstring &filestr);
PRETTYTEXT_CLASS std::wstring ExtractUrlNameW(const std::wstring &urlstr);
PRETTYTEXT_CLASS std::wstring ExtractExtensionsW(const std::wstring &filestr, bool IncludePoint = true);
PRETTYTEXT_CLASS bool FileExistsW(const std::wstring &fn);
PRETTYTEXT_CLASS bool DirectoryExistsW(const std::wstring &fn);
PRETTYTEXT_CLASS bool ForceDirectoryW(const std::wstring &fn);



PRETTYTEXT_CLASS bool Str2Datetime(const std::string &str, SYSTEMTIME &ret);
PRETTYTEXT_CLASS bool IsLeapYear(WORD p_year);
PRETTYTEXT_CLASS bool IsValidateDate(SYSTEMTIME &dt);
PRETTYTEXT_CLASS bool IsValidateDateTime(SYSTEMTIME &dt);
PRETTYTEXT_CLASS int YearsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS int MonthsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS int DaysBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS int HoursBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS int MinutesBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS long long SecondsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS int WeeksBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then);
PRETTYTEXT_CLASS void IncYear(SYSTEMTIME &dt, int years);
PRETTYTEXT_CLASS void IncMonth(SYSTEMTIME &dt, int months);
PRETTYTEXT_CLASS void IncDay(SYSTEMTIME &dt, int days);
PRETTYTEXT_CLASS void IncHour(SYSTEMTIME &dt, int hours);
PRETTYTEXT_CLASS void IncMinute(SYSTEMTIME &dt, int minutes);
PRETTYTEXT_CLASS void IncSecond(SYSTEMTIME &dt, int seconds);
PRETTYTEXT_CLASS void IncWeek(SYSTEMTIME &dt, int weeks);
PRETTYTEXT_CLASS int DayOfWeek(SYSTEMTIME &dt);//0 sunday 1 monday 2 tuesday ...6 saturday 
PRETTYTEXT_CLASS std::string FormatDatetime(const SYSTEMTIME &st);
PRETTYTEXT_CLASS std::wstring FormatDatetimeW(const SYSTEMTIME &st);
PRETTYTEXT_CLASS std::string FormatDate(const SYSTEMTIME &st);
PRETTYTEXT_CLASS std::wstring FormatDateW(const SYSTEMTIME &st);
PRETTYTEXT_CLASS std::string FormatTime(const SYSTEMTIME &st);
PRETTYTEXT_CLASS std::wstring FormatTimeW(const SYSTEMTIME &st);
PRETTYTEXT_CLASS bool ParseDataTime(const std::wstring ws, SYSTEMTIME& st);
PRETTYTEXT_CLASS void GetUTCTime( std::wstring& wsTime);
PRETTYTEXT_CLASS void t2tm(long long time, SYSTEMTIME& st);
PRETTYTEXT_CLASS void tm2t(long long& time, const SYSTEMTIME& st);
