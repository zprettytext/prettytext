#include "stdafx.h"
#include "StringHelper.h"
#include <algorithm>
#include <Shlwapi.h>
#include <ShlObj.h>
#include <process.h>

#pragma comment(lib,"winhttp.lib")
#pragma comment(lib, "shlwapi.lib")
using namespace std;
#include <winternl.h>



std::string w2utf(const wchar_t* wstr)
{
  int size = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, NULL, 0, NULL, NULL);
  std::vector<char> buffer(size);
  WideCharToMultiByte(CP_UTF8, 0, wstr, -1, buffer.data(), size, NULL, NULL);
  return std::string(buffer.data(), buffer.size() - 1);
}

std::string w2utf(const std::wstring& wstr)
{
  return w2utf(wstr.c_str());
}

std::wstring utf2w(const char* str)
{
  int size = MultiByteToWideChar(CP_UTF8, 0, str, -1, NULL, 0);
  std::vector<wchar_t> buffer(size);
  MultiByteToWideChar(CP_UTF8, 0, str, -1, buffer.data(), size);
  return std::wstring(buffer.data(), buffer.size() - 1);
}

std::wstring utf2w(const std::string& str)
{
  return utf2w(str.c_str());
}

std::string strip(const std::string& str)
{
  std::string result = str;

  result.erase(result.begin(), std::find_if(result.begin(), result.end(), [](unsigned char ch) {
    return !std::isspace(ch);
    }));

  result.erase(std::find_if(result.rbegin(), result.rend(), [](unsigned char ch) {
    return !std::isspace(ch);
    }).base(), result.end());

  return result;
}

std::wstring strip(const std::wstring& str)
{
  std::wstring result = str;

  result.erase(result.begin(), std::find_if(result.begin(), result.end(), [](wchar_t ch) {
    return !std::isspace(ch);
    }));

  result.erase(std::find_if(result.rbegin(), result.rend(), [](wchar_t ch) {
    return !std::isspace(ch);
    }).base(), result.end());

  return result;
}

std::string& ReplaceString( std::string &s, const std::string &OldPattern, const std::string &NewPattern )
{
	if (OldPattern == NewPattern)
		return s;
	string::size_type i;
	while (true)
	{
		i = s.find(OldPattern);
		if (i == string::npos)
			break;
		else
			s = s.replace(i, OldPattern.length(), NewPattern);
	}
	return s;
}

std::wstring& ReplaceStringW(std::wstring &s, const std::wstring &OldPattern, const std::wstring &NewPattern )
{
	if (OldPattern == NewPattern)
		return s;
	wstring::size_type i;
	while (true)
	{
		i = s.find(OldPattern);
		if (i == wstring::npos)
			break;
		else
			s = s.replace(i, OldPattern.length(), NewPattern);
	}
	return s;
}

struct CharCmpI
{
	bool operator()(char a, char b){ return (ChrCmpIA(a, b) == 0); }
};

struct CharCmpIW
{
	bool operator()(wchar_t a, wchar_t b){ return (ChrCmpIW(a, b) == 0); }
};

string& ReplaceStringI( string &s, const string &OldPattern, const string &NewPattern )
{
	if (!lstrcmpiA(OldPattern.c_str(), NewPattern.c_str()))
		return s;
	string::iterator it, itend;
	do{
		it = search(s.begin(), s.end(), OldPattern.begin(), OldPattern.end(), CharCmpI());
		if (it != s.end())
		{
			itend = it + OldPattern.length();
			s = s.replace(it, itend, NewPattern);
		}
		else
			break;
	} while (true);
	return s;
}

wstring& ReplaceStringIW( wstring &s, const wstring &OldPattern, const wstring &NewPattern )
{
	if (!lstrcmpiW(OldPattern.c_str(), NewPattern.c_str()))
		return s;
	wstring::iterator it, itend;
	do{
		it = search(s.begin(), s.end(), OldPattern.begin(), OldPattern.end(), CharCmpIW());
		if (it != s.end())
		{
			itend = it + OldPattern.length();
			s = s.replace(it, itend, NewPattern);
		}
		else
			break;
	} while (true);
	return s;
}

void SplitString( const string &AString, const string &ASplitStr, vector<string> &AStrings )
{
	const char *sdata = AString.c_str();
	const char *ssplit = ASplitStr.c_str();
	size_t i = 0, j = 0, iSizeA = AString.length(), iSizeB = ASplitStr.length();
	AStrings.clear();
	while (i < iSizeA)
	{
		if (i + iSizeB > iSizeA)
		{
			AStrings.push_back(AString.substr(j));
			j = i;
			break;
		}
		if (memcmp(&(sdata[i]), ssplit, iSizeB) == 0)
		{
			//if (j < i)
			AStrings.push_back(AString.substr(j, i - j));
			j = i + iSizeB;
			i += iSizeB;
		}
		else
			++i;
	}
	if (j < i)
		AStrings.push_back(AString.substr(j));
	return;
}

void SplitString( const string &AString, const string &ASplitStr, string &ALeft, string &ARight )
{
	vector<string> vs;
	SplitString(AString, ASplitStr, vs);
	ALeft = vs[0];
	ARight = "";
	if (vs.size() > 1)
	{
		for (size_t i = 1; i != vs.size(); ++i)
		{
			if (ARight.empty())
				ARight = vs[i];
			else
				ARight = ARight + ASplitStr + vs[i];
		}
	}
	else
		ARight = "";
	return;
}

void SplitStringW( const wstring &AString, const wstring &ASplitStr, vector<wstring> &dest )
{
	wstring::size_type pos = wstring::npos;
	wstring::size_type offset = 0;
	dest.clear();
	while (1)
	{
		pos = AString.find(ASplitStr.c_str(), offset);
		if (wstring::npos == pos)
			break;
		dest.push_back(AString.substr(offset, pos - offset));
		offset = ASplitStr.length() + pos;

	}
	if (offset != AString.length())
		dest.push_back(AString.substr(offset));
}

void SplitStringW( const wstring &AString, const wstring &ASplitStr, wstring &ALeft, wstring &ARight )
{
	vector<wstring> vs;
	SplitStringW(AString, ASplitStr, vs);
	ALeft = vs[0];
	if (vs.size() > 1)
	{
		for (size_t i = 1; i != vs.size(); ++i)
		{
			if (ARight.empty())
				ARight = vs[i];
			else
				ARight = ARight + ASplitStr + vs[i];
		}
	}
	else
		ARight = L"";
	return;
}

std::wstring FormatPathW(const std::wstring &path, const wchar_t split)
{
	wchar_t replaceSplit = (split == '\\' ? '/' : '\\');
    std::wstring formattedPath = path;
    size_t pos                 = 0;
    while ((pos = formattedPath.find(replaceSplit, pos)) != std::wstring::npos) {
        formattedPath[pos] = split;
    }
    return formattedPath;
}

std::string FormatPathA(const std::string& path, const char split)
{
    char replaceSplit = (split == '\\' ? '/' : '\\');
    std::string formattedPath = path;
    size_t pos = 0;
    while ((pos = formattedPath.find(replaceSplit, pos)) != std::string::npos) {
        formattedPath[pos] = split;
    }
    return formattedPath;
}

std::string ConcatString(std::vector<std::string> vecStr)
{
	if (0 == vecStr.size())
		return "";
	string strRet;
	for (unsigned int i = 0; i<vecStr.size(); i++)
	{
		strRet += vecStr[i];
	}
	return strRet;
}

std::wstring ConcatStringW(std::vector<std::wstring> vecStr)
{
	if (0 == vecStr.size())
		return L"";
	wstring strRet;
	for (unsigned int i = 0; i<vecStr.size(); i++)
	{
		strRet += vecStr[i];
	}
	return strRet;
}


std::string StrFormat( const char *fmt,... )
{
	std::string strResult="";
	if (NULL != fmt)
	{
		va_list marker = NULL;            
		va_start(marker, fmt);
		size_t nLength = _vscprintf(fmt, marker) + 1;
		std::vector<char> vBuffer(nLength, '\0');
		int nWritten = _vsnprintf_s(&vBuffer[0], vBuffer.size(), nLength, fmt, marker);
		if (nWritten>0)
		{
			strResult = &vBuffer[0];
		}            
		va_end(marker);
	}
	return strResult; 
}

wstring StrFormatW( const wchar_t *fmt,... )
{
	std::wstring strResult=L"";
	if (NULL != fmt)
	{
		va_list marker = NULL;            
		va_start(marker, fmt); 
		size_t nLength = _vscwprintf(fmt, marker) + 1;
		std::vector<wchar_t> vBuffer(nLength, L'\0');
		int nWritten = _vsnwprintf_s(&vBuffer[0], vBuffer.size(), nLength, fmt, marker); 
		if (nWritten > 0)
		{
			strResult = &vBuffer[0];
		}
		va_end(marker);
	}
	return strResult; 
}



#define int2hex(a) ((a)<10?(a)+'0':(a)+'a'-10)
#define hex2int(a) ((a)>='a'?(a)-'a'+10:(a)-'0')

static char char2print(char a)
{
	if ((a >= 32) && (a <= 126))return a;
	return '.';
}

static std::string bin2print(const std::string &in, int size)
{
	const char *buf = in.c_str();
	std::string out("");
	std::string inp("");
	for (unsigned int i = 0; i < (unsigned)size; i++)
	{
		unsigned char tmp = i < in.length() ? buf[i] : ' ';
		inp += char2print(tmp);
		out += i < in.length() ? int2hex(tmp >> 4) : ' ';
		out += i < in.length() ? int2hex(tmp & 0x0f) : ' ';
		out += ' ';
		if ((i % 4) == 3) out += ' ';
	}
	out += inp + "\r\n";
	return out;
}

std::string bin2hex( const std::string &in, int size /*= 0*/ )
{
	const char *buf = in.c_str();
	std::string out("");
	int i = 0, j = 0;
	for (i; (unsigned)i < in.length(); i++)
	{
		char tmp = buf[i];
		if (!size)
		{
			out += int2hex((tmp >> 4) & 0x0f);
			out += int2hex(tmp & 0x0f);
		}
		else
		{
			out += bin2print(in.substr(i, size), size);
			i += size - 1;
		}
	}

	return out;
}

std::string hex2bin( const std::string &in )
{
	const char *buf = in.c_str();
	std::string out("");
	int i = 0;
	for (i; (unsigned)i < in.length(); i += 2)
	{
		if (((buf[i] >= '0' && buf[i] <= '9') || (buf[i] >= 'a' && buf[i] <= 'f'))
			&& ((buf[i + 1] >= '0' && buf[i + 1] <= '9') || (buf[i + 1] >= 'a' && buf[i + 1] <= 'f'))){
				char tmp = hex2int(buf[i]);
				char tmp1 = hex2int(buf[i + 1]);
				tmp = (tmp << 4) + tmp1;
				out += tmp;
		}
	}
	return out;
}

void GetCommandLineList(std::vector<string> &lst)
{
	LPCSTR cstr = GetCommandLineA();    
	std::string s(cstr);  
	bool bSub = false;
	std::string sSub = "";
	lst.clear();
	for(int i=0; i!=s.length(); ++i)
	{
		if ('\"' == s[i])
		{
			if (!bSub)
			{
				bSub = true;
				if (sSub!="")
				{
					lst.push_back(sSub);
					sSub = "";
				}
				continue;
			}
			else
			{
				bSub = false;
				lst.push_back(sSub);
				sSub = "";
			}
		}
		else if (' ' == s[i])
		{
			if (bSub)
			{
				sSub += s[i];
				continue;
			}
			else //not bsub
			{
				if (sSub!="")        
				{
					lst.push_back(sSub);                 
					sSub = "";
				}
				else
					continue;        
			}
		}
		else
			sSub += s[i];
	}
	if (sSub != "")
		lst.push_back(sSub);
}

 size_t ParamCount()
{
	std::vector<string> lstCmdline;
	GetCommandLineList(lstCmdline);
	return lstCmdline.size();
}
string ParamStr(size_t i)
{
	std::vector<string> lstCmdline;
	GetCommandLineList(lstCmdline);
	if (i >= lstCmdline.size() || i<0)
		return "";
	else
		return lstCmdline[i];

	return "";  
}

std::wstring GetAppDataPath()
{
	wchar_t wcPath[MAX_PATH] = {0};   
	if ( SHGetSpecialFolderPathW( NULL, wcPath, CSIDL_APPDATA, FALSE ) == TRUE){
		return wstring(wcPath);
	}
	return L"";
}

std::wstring GetDesktopPath()
{
	wchar_t sDesktopPath[MAX_PATH] = {0};
	if( SHGetSpecialFolderPath( NULL, sDesktopPath, CSIDL_DESKTOPDIRECTORY, FALSE ) == TRUE ) {
		return wstring(sDesktopPath);
	}
	return L"";
}

std::wstring GetAllUserDesktopPath()
{
	wchar_t sDesktopPath[MAX_PATH] = {0};
	if( SHGetSpecialFolderPath( NULL, sDesktopPath, CSIDL_COMMON_DESKTOPDIRECTORY, FALSE ) == TRUE ) {
		return wstring(sDesktopPath);
	}
	return L"";
}

 std::wstring GetExecPath()
{
	WCHAR wPath[MAX_PATH] = { 0 };
	GetModuleFileName(NULL, wPath, MAX_PATH);
	wstring wstr(wPath);
	return ExtractFilePathW(wstr, true);
}

 std::wstring GetTempsPath()
{
  wchar_t sTempPath[MAX_PATH] = { 0 };
	GetTempPath(MAX_PATH, sTempPath);
	wstring wspath(sTempPath);
  return wspath;
}

std::wstring trimW( const std::wstring &str )
{
	if (str.empty())
		return str;  
	string::size_type i=-1,j=-1;
	size_t k;
	for(k=0;k<str.length();++k)
	{
		if (unsigned(str[k])>unsigned(L' '))
		{
			i = k;
			break;
		}    
	}
	for(k=str.length()-1;k>=0;--k)
	{
		if (unsigned(str[k])>unsigned(L' '))
		{
			j = k;
			break;
		}    
	}
	i = (i==-1?0:i);
	j = (j==-1?str.length()-1:j);
	return str.substr(i,j-i+1); 
}

std::wstring ExcludeTrailingPathDelimiterW( const std::wstring &path )
{
	wstring s = trimW(path);
	if (s.empty())
		return s;
	if (s[s.length()-1] == L'\\')
		return s.substr(0,s.length()-1);
	else
		return s;
}

std::wstring IncludeTrailingPathDelimiterW( const std::wstring &path )
{
	wstring s = trimW(path);
	if (s.empty())
		return s;
	if (s[s.length()-1] != L'\\')
		return s+L"\\";
	else
		return s;  
}

std::wstring ExtractFilePathW( const std::wstring &filestr, bool IncludeBackslash )
{
	if (filestr.empty())
		return L"";
	for(size_t i = filestr.length()-1; i>=0; --i)
	{
		if (filestr[i] == L'\\')
		{
			if (IncludeBackslash) 
				return filestr.substr(0,i+1);
			else
				return filestr.substr(0,i);
		}
	}
	return L"";
}

std::wstring ExtractFileNameW(const std::wstring &filestr)
{
    if (filestr.empty())
        return {};

    for (size_t i = filestr.length() - 1; i >= 0; --i) {
        if (filestr[i] == L'\\' || filestr[i] == L'/') {
            return filestr.substr(i + 1);
        }
    }
    return {};
}

std::wstring ExtractUrlNameW(const std::wstring &urlstr)
{
	if (urlstr.empty())
		return L"";
	for(size_t i = urlstr.length()-1; i>=0; --i)
	{
		if (urlstr[i] == L'/')
		{
			return urlstr.substr(i+1);
		}
	}
	return L"";
}

 std::wstring ExtractExtensionsW(const std::wstring &filestr, bool IncludePoint /*= true*/)
{
	if (filestr.empty())
		return L"";
	for(size_t i = filestr.length()-1; i>=0; --i)
	{
		if (filestr[i] == L'.')
		{
			if (IncludePoint)
			{
				return filestr.substr(i);
			}
			else
			{
				return filestr.substr(i+1);
			}	
		}
	}
	return L"";
}

bool FileExistsW( const std::wstring &fn )
{
	DWORD Code = GetFileAttributesW(fn.c_str());
	if (Code == INVALID_FILE_ATTRIBUTES)
	{
		return false;
	}
	else
	{
		if ((Code & FILE_ATTRIBUTE_DIRECTORY) == 0)
		{
			return true;
		}
		else
		{
			return false;
		}
		
	}
}

bool DirectoryExistsW( const std::wstring &fn )
{
	DWORD Code = GetFileAttributesW(fn.c_str());
	return (Code != INVALID_FILE_ATTRIBUTES) && ((FILE_ATTRIBUTE_DIRECTORY & Code) != 0);
}

bool ForceDirectoryW( const std::wstring &fn )
{
	bool ret = true;
	if (fn.empty())
		return false;
	wstring sdir = ExcludeTrailingPathDelimiterW(fn);
	if (sdir.length() < 3 || DirectoryExistsW(sdir) || (ExtractFilePathW(sdir,true) == sdir))
		return ret;
	return ForceDirectoryW(ExtractFilePathW(sdir,true)) && CreateDirectoryW(sdir.c_str(), NULL);
}

#define MAX_KEY_LENGTH 255
#define MAX_VALUE_NAME 16383

bool Str2Datetime(const string &str, SYSTEMTIME &ret)
{
	memset(&ret, 0, sizeof(SYSTEMTIME));
	//YYYY-MM-DD HH:NN:SS:ZZZ
	if (str.length() < strlen("YYYY-MM-DD"))
		return false;
	string sY, sM, sD, sH, sN, sS, sZ;
	int iY = 0, iM = 0, iD = 0, iH = 0, iN = 0, iS = 0, iZ = 0;
	sY = str.substr(0, 4);
	iY = atoi(sY.c_str());
	if (0 == iY)
		return false;
	sM = str.substr(5, 2);
	iM = atoi(sM.c_str());
	if (0 == iM || 12 < iM)
		return false;
	sD = str.substr(8, 2);
	iD = atoi(sD.c_str());
	if (0 == iD || 31 < iD)
		return false;
	if (str.length() >= 13)
		sH = str.substr(11, 2);
	if (str.length() >= 16)
		sN = str.substr(14, 2);
	if (str.length() >= 19)
		sS = str.substr(17, 2);
	if (str.length() >= 23)
		sZ = str.substr(20, 3);
	iH = atoi(sH.c_str());
	if (iH > 23)
		iH = 0;
	iN = atoi(sN.c_str());
	if (iN > 59)
		iN = 0;
	iS = atoi(sS.c_str());
	if (iS > 59)
		iS = 0;
	iZ = atoi(sZ.c_str());
	if (iZ > 999)
		iZ = 0;

	ret.wYear = (WORD)iY;
	ret.wMonth = (WORD)iM;
	ret.wDay = (WORD)iD;
	ret.wHour = (WORD)iH;
	ret.wMinute = (WORD)iN;
	ret.wSecond = (WORD)iS;
	ret.wMilliseconds = (WORD)iZ;

	return true;
}

bool IsLeapYear(WORD p_year)
{
	return ((p_year % 400 == 0) || (p_year % 4 == 0)) && (p_year % 100 != 0);
}

bool IsValidateDate(SYSTEMTIME &dt)
{
	if (dt.wMonth > 12 || dt.wMonth == 0
		|| dt.wDay > 31 || dt.wDay == 0
		|| (dt.wMonth == 2 && IsLeapYear(dt.wYear) && dt.wDay > 29)
		|| (dt.wMonth == 2 && (!IsLeapYear(dt.wYear)) && dt.wDay > 28)
		|| ((dt.wMonth == 4 || dt.wMonth == 6 || dt.wMonth == 9 || dt.wMonth == 11) && dt.wDay > 30)
		)
		return false;
	return true;
}

bool IsValidateDateTime(SYSTEMTIME &dt)
{
	if (!IsValidateDate(dt))
		return false;
	return (dt.wHour >= 0 && dt.wHour < 24 && dt.wMinute >= 0 && dt.wMinute < 60 && dt.wSecond >= 0 && dt.wSecond < 60 && dt.wMilliseconds >= 0 && dt.wMilliseconds < 1000);
}

int YearsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	return p_then.wYear - p_now.wYear;
}

int MonthsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	if (!IsValidateDate(p_now) || !IsValidateDate(p_then))
		return 0;
	return YearsBetween(p_now, p_then) * 12 + (p_then.wMonth - p_now.wMonth);
}

int DaysBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	if (!IsValidateDate(p_now) || !IsValidateDate(p_then))
		return 0;
	SYSTEMTIME dtNow, dtThen;
	int x;
	if (p_now.wYear < p_then.wYear
		|| (p_now.wYear == p_then.wYear && p_now.wMonth < p_then.wMonth)
		|| (p_now.wYear == p_then.wYear && p_now.wMonth == p_then.wMonth && p_now.wDay < p_then.wDay)
		)
	{
		dtNow = p_now;
		dtThen = p_then;
		x = 1;
	}
	else
	{
		dtNow = p_then;
		dtThen = p_now;
		x = -1;
	}
	int ret = 0;
	while (true)
	{
		if (dtNow.wYear == dtThen.wYear && dtNow.wMonth == dtThen.wMonth && dtNow.wDay == dtThen.wDay)
			break;
		++ret;
		++(dtNow.wDay);

		if (dtNow.wMonth == 2)
		{
			if (dtNow.wDay > 28 && !IsLeapYear(dtNow.wYear))
			{
				dtNow.wMonth = 3;
				dtNow.wDay = 1;
			}
			else if (dtNow.wDay > 29)
			{
				dtNow.wMonth = 3;
				dtNow.wDay = 1;
			}
		}
		else if (dtNow.wDay > 30 && (dtNow.wMonth == 4 || dtNow.wMonth == 6 || dtNow.wMonth == 9 || dtNow.wMonth == 11))
		{
			++(dtNow.wMonth);
			dtNow.wDay = 1;
		}
		else if (dtNow.wDay > 31 && (dtNow.wMonth == 1 || dtNow.wMonth == 3 || dtNow.wMonth == 5 || dtNow.wMonth == 7 || dtNow.wMonth == 8 || dtNow.wMonth == 10 || dtNow.wMonth == 12))
		{
			++(dtNow.wMonth);
			dtNow.wDay = 1;
			if (dtNow.wMonth > 12)
			{
				++(dtNow.wYear);
				dtNow.wMonth = 1;
			}
		}
	}

	return ret*x;
}

int HoursBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	if (!IsValidateDateTime(p_now) || !IsValidateDateTime(p_then))
		return 0;
	return DaysBetween(p_now, p_then) * 24 + (p_then.wHour - p_now.wHour);
}

int MinutesBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	if (!IsValidateDateTime(p_now) || !IsValidateDateTime(p_then))
		return 0;
	return HoursBetween(p_now, p_then) * 60 + (p_then.wMinute - p_now.wMinute);
}

long long SecondsBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	return MinutesBetween(p_now, p_then) * 60 + (p_then.wMinute - p_now.wMinute);
}

void IncDay_(SYSTEMTIME &dt, int days)
{
	int d = days;
	while (d > 0)
	{
		--d;
		++(dt.wDay);
		if (dt.wMonth == 2)
		{
			if (dt.wDay > 29 && IsLeapYear(dt.wYear))
			{
				dt.wDay = 1;
				dt.wMonth = 3;
			}
			if (dt.wDay > 28 && !IsLeapYear(dt.wYear))
			{
				dt.wDay = 1;
				dt.wMonth = 3;
			}
		}
		else if (dt.wMonth == 4 || dt.wMonth == 6 || dt.wMonth == 9 || dt.wMonth == 11)
		{
			if (dt.wDay > 30)
			{
				dt.wDay = 1;
				++(dt.wMonth);
			}
		}
		else
		{
			if (dt.wDay > 31)
			{
				dt.wDay = 1;
				++(dt.wMonth);
			}
		}
		if (dt.wMonth > 12)
		{
			dt.wMonth = 1;
			++(dt.wYear);
		}
	}
}

void IncYear(SYSTEMTIME &dt, int years)
{
	dt.wYear += years;
}

void IncMonth(SYSTEMTIME &dt, int months)
{
	int y = months / 12;
	int m = months % 12;
	IncYear(dt, y);
	while (m > 0)
	{
		--m;
		++(dt.wMonth);
		if (dt.wMonth > 12)
		{
			++(dt.wYear);
			dt.wMonth = 1;
		}
	}
	if (dt.wMonth == 2)
	{
		if (dt.wDay > 29 && IsLeapYear(dt.wYear))
			dt.wDay = 29;
		if (dt.wDay > 28 && !IsLeapYear(dt.wYear))
			dt.wDay = 28;
	}
	else if (dt.wMonth == 4 || dt.wMonth == 6 || dt.wMonth == 9 || dt.wMonth == 11)
	{
		if (dt.wDay > 30)
			dt.wDay = 30;
	}

}

void DecDay(SYSTEMTIME &dt, int days)
{
	int d = days;
	while (d < 0)
	{
		++d;
		--(dt.wDay);
		if (dt.wDay < 1)
		{
			--(dt.wMonth);
			if (dt.wMonth < 1)
			{
				dt.wMonth = 12;
				--(dt.wYear);
			}
			if (dt.wMonth == 2)
			{
				if (IsLeapYear(dt.wYear))
					dt.wDay = 29;
				else
					dt.wDay = 28;
			}
			else if (dt.wMonth == 4 || dt.wMonth == 6 || dt.wMonth == 9 || dt.wMonth == 11)
			{
				dt.wDay = 30;
			}
			else
			{
				dt.wDay = 31;
			}
		}
	}
}

void IncDay(SYSTEMTIME &dt, int days)
{
	if (!IsValidateDate(dt))
		return;
	if (days >= 0)
		IncDay_(dt, days);
	else
		DecDay(dt, days);
	dt.wDayOfWeek = DayOfWeek(dt);
}

void IncHour(SYSTEMTIME &dt, int hours)
{
	if (!IsValidateDateTime(dt))
		return;
	int d = hours / 24;
	int h = hours % 24;
	IncDay(dt, d);
	if (hours >= 0)
	{
		if (dt.wHour + h > 23)
		{
			IncDay(dt, 1);
			dt.wHour = (dt.wHour + h - 24);
		}
		else
			dt.wHour += h;
	}
	else
	{
		int i = dt.wHour;
		i += h;
		if (i < 0)
		{
			IncDay(dt, -1);
			dt.wHour = 24 + h;
		}
		else
			dt.wHour = i;
	}
}

void IncMinute(SYSTEMTIME &dt, int minutes)
{
	if (!IsValidateDateTime(dt))
		return;
	int h = minutes / 60;
	int m = minutes % 60;
	IncHour(dt, h);
	if (minutes >= 0)
	{
		if (dt.wMinute + m > 59)
		{
			IncHour(dt, 1);
			dt.wMinute = (dt.wMinute + m - 60);
		}
		else
			dt.wMinute = dt.wMinute + m;
	}
	else
	{
		int i = dt.wMinute;
		i += m;
		if (i < 0)
		{
			IncHour(dt, -1);
			dt.wMinute = 60 + m;
		}
		else
			dt.wMinute = i;
	}
}

void IncSecond(SYSTEMTIME &dt, int seconds)
{
	if (!IsValidateDateTime(dt))
		return;
	int m = seconds / 60;
	int s = seconds % 60;
	IncMinute(dt, m);
	if (seconds >= 0)
	{
		if (dt.wSecond + s > 59)
		{
			IncMinute(dt, 1);
			dt.wSecond = (dt.wSecond + s - 60);
		}
		else
			dt.wSecond = dt.wSecond + s;
	}
	else
	{
		int i = dt.wSecond;
		i += s;
		if (i < 0)
		{
			IncHour(dt, -1);
			dt.wSecond = 60 + s;
		}
		else
			dt.wSecond = i;
	}
}

int DayOfWeek(SYSTEMTIME &dt)
{
	if (!IsValidateDate(dt))
		return -1;
	SYSTEMTIME st;
	GetLocalTime(&st);
	int ispan = DaysBetween(st, dt);
	int ispan1 = ispan % 7;
	if (ispan > 0)
	{
		dt.wDayOfWeek = st.wDayOfWeek + ispan1;
		if (dt.wDayOfWeek > 6)
			dt.wDayOfWeek -= 7;
	}
	else
	{
		int wd = st.wDayOfWeek;
		wd += ispan1;
		if (wd < 0)
			dt.wDayOfWeek = 7 + wd;
		else
			dt.wDayOfWeek = wd;
	}
	return dt.wDayOfWeek;
}

void IncWeek(SYSTEMTIME &dt, int weeks)
{
	if (!IsValidateDate(dt))
		return;
	IncDay(dt, weeks * 7);
}

int WeeksBetween(SYSTEMTIME &p_now, SYSTEMTIME &p_then)
{
	return DaysBetween(p_now, p_then) / 7;
}

string FormatDatetime(const SYSTEMTIME &st)
{
	char cst[30] = { 0 };
	sprintf_s(cst, "%4d-%02d-%02d %02d:%02d:%02d:%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
	return string(cst);
}

string FormatDate(const SYSTEMTIME &st)
{
	char cst[30] = { 0 };
	sprintf_s(cst, "%4d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
	return string(cst);
}

string FormatTime(const SYSTEMTIME &st)
{
	char cst[30] = { 0 };
	sprintf_s(cst, "%02d:%02d:%02d:%03d", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
	return string(cst);
}

std::wstring FormatDatetimeW(const SYSTEMTIME &st)
{
	wchar_t cst[30] = { 0 };
	swprintf_s(cst, L"%4d-%02d-%02d %02d:%02d:%02d:%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
	return wstring(cst);
}

std::wstring FormatDateW(const SYSTEMTIME &st)
{
	wchar_t cst[30] = { 0 };
	swprintf_s(cst, L"%4d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
	return wstring(cst);
}

std::wstring FormatTimeW(const SYSTEMTIME &st)
{
	wchar_t cst[30] = { 0 };
	swprintf_s(cst, L"%02d:%02d:%02d:%03d", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
	return wstring(cst);
}

bool ParseDataTime(const wstring ws, SYSTEMTIME& st)
{
	wstring wsDate, wsTime;
	SplitStringW(ws, L" ", wsDate, wsTime);
	size_t begin = 0;
	size_t end = 0;
	std::vector<wstring> vecData;
	do
	{
		end = wsDate.find(L"-", begin);
		vecData.push_back(wsDate.substr(begin, end - begin));
		begin = end + 1;
	} while (end != -1);
	if (vecData.size() != 3)
		return false;
	int year = _wtoi(vecData[0].c_str());
	int month = _wtoi(vecData[1].c_str());
	int day = _wtoi(vecData[2].c_str());
	begin = 0; end = 0;
	std::vector<wstring> vecTime;
	do
	{
		end = wsTime.find(L":", begin);
		vecTime.push_back(wsTime.substr(begin, end - begin));
		begin = end + 1;
	} while (end != -1);
	if (vecTime.size() != 3)
		return false;
	int hour = _wtoi(vecTime[0].c_str());
	int minute = _wtoi(vecTime[1].c_str());
	int second = _wtoi(vecTime[2].c_str());
	st.wYear = year;
	st.wMonth = month;
	st.wDay = day;
	st.wHour = hour;
	st.wMinute = minute;
	st.wSecond = second;
	st.wMilliseconds = 0;
	return IsValidateDate(st) ? true : false;
}

void GetUTCTime(wstring& wsTime )
{
	SYSTEMTIME st;
	FILETIME ft;
	GetSystemTime ( &st );
	SystemTimeToFileTime( &st, &ft );
	ULARGE_INTEGER ui;
	ui.LowPart = ft.dwLowDateTime;
	ui.HighPart = ft.dwHighDateTime;
	INT64 Pt;
	Pt = (INT64)((ui.QuadPart - 116444736000000000) / 10000);
	wchar_t temp[64];
	_i64tow_s(Pt,temp,64,10);
	wsTime.assign(temp);
}

void t2tm( long long time, SYSTEMTIME& st )
{
	tm temptm; 
	localtime_s(&temptm, &time);
	st.wYear = 1900 + temptm.tm_year;
	st.wMonth = temptm.tm_mon+1;
	st.wDayOfWeek = temptm.tm_wday;
	st.wDay = temptm.tm_mday;
	st.wHour = temptm.tm_hour;
	st.wMinute = temptm.tm_min;
	st.wSecond = temptm.tm_sec;
	st.wMilliseconds = 0;
}

void tm2t(long long& time, const SYSTEMTIME& st)
{
	tm temptm = {st.wSecond,  st.wMinute, st.wHour, st.wDay, st.wMonth - 1,  st.wYear - 1900,  st.wDayOfWeek,  0, 0};
	time = mktime(&temptm);
}


typedef NTSTATUS (WINAPI* _NtQueryInformationProcess)
	(_In_ HANDLE ProcessHandle, _In_ PROCESSINFOCLASS ProcessInformationClass,
	_Out_ PVOID ProcessInformation, _In_ ULONG ProcessInformationLength, _Out_opt_ PULONG ReturnLength);
_NtQueryInformationProcess NtQueryInformationProcess_;

DWORD_PTR GetProcessPEBAddress(HANDLE hProc)
{
	PROCESS_BASIC_INFORMATION peb;
	DWORD tmp;
	NtQueryInformationProcess_ = (_NtQueryInformationProcess)GetProcAddress(GetModuleHandle(L"ntdll.dll"), "NtQueryInformationProcess");
	NtQueryInformationProcess_(hProc, ProcessBasicInformation, &peb, sizeof(PROCESS_BASIC_INFORMATION), &tmp);
	return (DWORD_PTR)peb.PebBaseAddress;
}

void OSVersion(DWORD& Major,DWORD& Minor,DWORD& Build)
{
	HANDLE handle = OpenProcess(PROCESS_ALL_ACCESS, FALSE, GetCurrentProcessId());
	DWORD_PTR pebAddress = GetProcessPEBAddress(handle);
	DWORD_PTR OSMajorVersionAddress = pebAddress + 0x0a4;
	DWORD_PTR OSMinorVersionAddress = pebAddress + 0x0a8;
	DWORD_PTR OSBuildNumberAddress = pebAddress + 0x0ac;
	ReadProcessMemory(handle, (LPCVOID)OSMajorVersionAddress, &Major, sizeof(Major), 0);
	ReadProcessMemory(handle, (LPCVOID)OSMinorVersionAddress, &Minor, sizeof(Minor), 0);
	ReadProcessMemory(handle, (LPCVOID)OSBuildNumberAddress, &Build, sizeof(Build), 0);
}

bool FileExists1(const wstring &fn)
{
	WIN32_FIND_DATAW fd;
	HANDLE hFile = FindFirstFileW(fn.c_str(), &fd);
	return (hFile != INVALID_HANDLE_VALUE);
}
bool LoadFileToBuffer(const wstring &file,/*outer*/void **buf,/*outer*/DWORD &bufsize)
{
	bool bSuccess = false;
	if (!FileExists1(file))
		return false;
	HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			DWORD iSize = GetFileSize(h, NULL);
			if (iSize == INVALID_FILE_SIZE)
				break;
			SetFilePointer(h, 0, NULL, FILE_BEGIN);
			*buf = malloc(iSize);
			if (NULL == *buf)
				break;
			DWORD iReaded = 0;
			if (ReadFile(h, *buf, iSize, &iReaded, NULL))
			{
				bufsize = iSize;
				bSuccess = true;
			}
		} while (0);
		CloseHandle(h);
	}
	return bSuccess;
}

bool SaveBufferToFile(const wstring &file, const void *buf, DWORD bufsize)
{
	if (NULL == buf || bufsize == 0)
		return false;
	bool bSuccess = false;
	HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			SetFilePointer(h, 0, NULL, FILE_BEGIN);
			DWORD wted = 0;
			if (TRUE == WriteFile(h, buf, bufsize, &wted, NULL))
			{
				bSuccess = true;
			}
		} while (0);
		CloseHandle(h);
	}
	return bSuccess;
}

std::wstring GetGuid()
{
  GUID guid;
  ZwStringW guidText;

  if (SUCCEEDED(CoCreateGuid(&guid)))
  {
    guidText.Format(L"%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
      guid.Data1,
      guid.Data2,
      guid.Data3,
      guid.Data4[0],
      guid.Data4[1],
      guid.Data4[2],
      guid.Data4[3],
      guid.Data4[4],
      guid.Data4[5],
      guid.Data4[6],
      guid.Data4[7]);
  }

  return guidText;
}

std::string GetGuidA()
{
  GUID guid;
  ZwStringA guidText;

  if (SUCCEEDED(CoCreateGuid(&guid)))
  {
    guidText.Format("%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
      guid.Data1,
      guid.Data2,
      guid.Data3,
      guid.Data4[0],
      guid.Data4[1],
      guid.Data4[2],
      guid.Data4[3],
      guid.Data4[4],
      guid.Data4[5],
      guid.Data4[6],
      guid.Data4[7]);
  }

  return guidText;
}

bool GetDomainPathFromURL(const std::wstring& url, std::wstring& domain, std::wstring& path)
{
  std::wregex regexDomainPath(L"(?:https?://)?([^/]+)/(.*)");
  std::wsmatch  match;
  if (std::regex_search(url, match, regexDomainPath)) {
    domain = match[1].str();
    path = match[2].str();
    return true;
  }
  return false;
}

std::string GetMimeTypeByExtension(const std::string &fileName)
{
    static const std::map<std::string, std::string> mimeTypes = {
        {".html","text/html"},
        {".css", "text/css"},
        {".js",  "application/javascript"},
        {".json","application/json"},
        {".jpg", "image/jpeg"},
        {".jpeg","image/jpeg"},
        {".png", "image/png"},
        {".gif", "image/gif"},
        {".bmp", "image/bmp"},
        {".svg", "image/svg+xml"},
        {".txt", "text/plain"},
        {".pdf", "application/pdf"},
        {".zip", "application/zip"},
        {".tar", "application/x-tar"},
        {".mp3", "audio/mpeg"},
        {".wav", "audio/wav"},
        {".mp4", "video/mp4"},
        {".avi", "video/x-msvideo"},
    };

    size_t pos = fileName.find_last_of(".");
    if (pos == std::string::npos) {
        return "application/octet-stream"; 
    }

    std::string extension = fileName.substr(pos);

    auto it = mimeTypes.find(extension);
    if (it != mimeTypes.end()) {
        return it->second;
    } 

	return "application/octet-stream";
}