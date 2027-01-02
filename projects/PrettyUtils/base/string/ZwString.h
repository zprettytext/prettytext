#pragma once
#include "ZwStringTraits.h"

template <class T,class C> class ZwStringT
{
public:
  ZwStringT(){}
  ZwStringT(const T &s) : _str(s) {}
  ZwStringT(const C *p,int len) : _str(p,len) {}


  ZwStringT operator+(C c) const { return (_str + T(1, c)); }
  ZwStringT operator+(const C *p) const { return (_str + p); }
  ZwStringT operator+(const ZwStringT &rhs) const { return (ZwStringT(*this) += rhs); }
  T& StdString() { return _str; }
  const T& ConstString() const { return _str; }

  ZwStringT &operator=(C c)
  {
    _str =  T(1, c);
    return *this;
  }

  ZwStringT &operator=(const char *p)
  {
     _str =  T(p);
    return *this;
  }



  ZwStringT &operator+=(C c)
  {
    _str.append(1, c);
    return *this;
  }

  ZwStringT &operator+=(const C* p)
  {
    if (p && p[0])
       _str.append(p);
    return *this;
  }

  ZwStringT &operator+=(const T &s)
  {
    _str.append(s);
    return *this;
  }


  bool operator==(const C* p) const { return 0 == Compare(p); }
  bool operator!=(const C* p) const { return 0 != Compare(p); }
  bool operator==(const T &rhs) const { return _str == rhs; }
  bool operator!=(const T &rhs) const { return _str != rhs; }

  bool operator < (const ZwStringT& rhs) const
  {
    return this->Compare(rhs.c_str()) < 0;
  }

  int Compare(const C* p) const
  {
    bool b = IsEmpty();

    if (b && (!p || !p[0]))
      return 0;
    else if (p && !b)
      return ZwStrcmp(c_str(), p);
    else
      return b ? -1 : 1;
  }

  int CompareNoCase(const C* p) const
  {
    bool b = IsEmpty();

    if (b && (!p || !p[0]))
      return 0;
    else if (p && !b)
      return ZwStrnicmp(c_str(), p,-1);
    else
      return b ? 1 : -1;
  }


  //operator const C *() const { return IsEmpty() ? 0 : c_str(); }
  operator const T &() const { return _str; }
  operator T &()  { return _str; }
  const C *c_str() const { return _str.c_str(); }
  C *GetBuffer() { return &*_str.begin(); }
  C *GetBuffer(size_t n)
  {
    _str.resize(n);
    return GetBuffer();
  }
  size_t size()
  {
    return _str.size();
  }
  void ReleaseBuffer()
  {
    size_t n = ZwStrLen(c_str());
    _str.resize(n);
  }

  void Empty() { _str.erase(); }

  bool IsEmpty() const { return _str.empty(); }

  size_t GetLength() const { return _str.length(); }
  void SetLength(size_t n) { _str.resize(n); }


  void ReplaceChars(const T &illegalChars, C replacementChar)
  {
    auto replace_fun  = [=](const C c) {
      return illegalChars.find(c) != T::npos;
    };
    std::replace_if(_str.begin(), _str.end(), replace_fun, replacementChar);
  }

  void TrimLeft()
  {
    size_t i = 0;
    for (; i < _str.length() && ZwIsspace(_str[i]); ++i) {}
    if (i)
      _str.erase(0, i);
  }

  void TrimLeft(const C* pFilter)
  {
    int pos = find_first_not_of(pFilter);
    if (pos <= 0)
      return;
    _str.erase(0, pos);
  }

  void TrimRight()
  {
    intptr_t i = _str.length() - 1;
    for (; i >= 0 && ZwIsspace(_str[i]); --i) {}
    if (i != (int)(_str.length() - 1))
      _str.resize(i + 1);
  }

  void TrimRight(const C* pFilter)
  {
    int pos = find_last_not_of(pFilter);
    _str.resize(pos + 1);
  }

  void Trim()
  {
    TrimLeft();
    TrimRight();
  }

  void Trim(const C* pFilter)
  {
    TrimLeft(pFilter);
    TrimRight(pFilter);
  }


  void ToUpper(const std::string &str)
  {
    std::transform(_str.begin(), _str.end(), _str.begin(), toupper);
  }

  void ToLower(const std::string &str)
  {
    std::transform(_str.begin(), _str.end(), _str.begin(), tolower);
  }

  void Replace(C cOld, C cNew)
  { 
    std::replace(_str.begin(), _str.end(), cOld, cNew); 
  }

  std::vector<T> Split(const T &delim, const bool trim_empty = false)
  {
    size_t pos, last_pos = 0, len;
    std::vector<T> tokens;

    while (true) {
      pos = _str.find(delim, last_pos);
      if (pos == T::npos) {
        pos = _str.size();
      }

      len = pos - last_pos;
      if (!trim_empty || len != 0) {
        tokens.push_back(_str.substr(last_pos, len));
      }

      if (pos == _str.size()) {
        break;
      } else {
        last_pos = pos + delim.size();
      }
    }

    return tokens;
  }

  void Compact(const std::vector<T> &tokens)
  {
    for (size_t i = 0; i < tokens.size(); ++i) {
      _str.append(tokens[i]);
    }
  }

  void append(const C *p, size_t len)
  {
    _str.append(p, len);
  }

  void append(const T &s) { _str.append(s); }

  void append(const C *p) { _str.append(p); }

  bool empty() { return _str.empty(); }


  T substr(const size_t _Off = 0, const size_t _Count = T::npos) const
  {
    return _str.substr(_Off, _Count);
  }

  size_t rfind(_In_z_ const C* const _Ptr, const size_t _Off = T::npos) const
  {
    return _str.rfind(_Ptr, _Off);
  }

  size_t find(_In_z_ const C *const _Ptr, const size_t _Off = 0) const
  {
    return _str.find(_Ptr, _Off);
  }
  size_t length() const { return _str.length(); }

  void replace(const T &from, const T &to)
  {
    std::size_t lookHere = 0;
    std::size_t foundHere;
    while ((foundHere = _str.find(from, lookHere)) != T::npos) {
      _str.replace(foundHere, from.size(), to);
      lookHere = foundHere + to.size();
    }
  }

  bool EndWith(const T &tail)
  {
    if (_str.size() < tail.size())
    {
      return false;
    }
    return _str.compare(_str.size() - tail.size(), tail.size(), tail) == 0;
  }

  bool StartWith(const T &head) 
  {
    return _str.compare(0, head.size(), head) == 0;
  }

  void Resize(int sz)
  {
    _str.resize(sz);
  }

  C* Data() { return _str.data(); }

protected:
  T _str;
};


class ZwStringW : public ZwStringT<std::wstring, wchar_t>
{
public:
  ZwStringW(){}
  ZwStringW(const std::wstring &s) : ZwStringT<std::wstring, wchar_t>(s) {}
  ZwStringW(const wchar_t* p)
  {
    if (nullptr == p)
    {
      p = L"";
    }
    _str = p;
  }
  ZwStringW(const wchar_t *p,int len) : ZwStringT<std::wstring, wchar_t>(p,len) {}
  ZwStringW(const ZwStringT<std::wstring, wchar_t> &s) : ZwStringT<std::wstring, wchar_t>(s) {}

  bool operator==(const ZwStringW &rhs) const { return _str == rhs.ConstString(); }
  bool operator!=(const ZwStringW &rhs) const { return _str != rhs.ConstString(); }
  void append(const ZwStringW &s) { _str.append(s.ConstString()); }
  std::string unicode_to_utf8()
  {
    int source_len = (int)_str.size();
    if (source_len <= 0) {
      return std::string();
    }
    const wchar_t *source = _str.c_str();
    int dest_len       = 0;
    dest_len              = ::WideCharToMultiByte(CP_UTF8, 0, source, source_len, 0, 0, 0, 0);

    std::string dest(dest_len, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, source, -1, &dest[0], dest_len, 0, 0);
    return dest;
  }

  std::string unicode_to_ansi()
  {
    int source_len = _str.size();
    if (source_len <= 0) {
      return std::string();
    }
    const wchar_t *source = _str.c_str();
    int dest_len          = 0;
    UINT cp               = ::GetACP();
    dest_len              = ::WideCharToMultiByte(cp, 0, source, source_len, 0, 0, 0, 0);

    std::string dest(dest_len, '\0');
    ::WideCharToMultiByte(cp, 0, source, -1, &dest[0], dest_len, 0, 0);
    return dest;
  }

  void Repeat(const std::wstring &str, unsigned int times)
  {
    std::wstringstream ss;
    for (unsigned int i = 0; i < times; ++i) {
      ss << str;
    }
    _str =  ss.str();
  }

  void Join(const std::vector<std::wstring> &tokens, const std::wstring &delim, const bool trim_empty = false)
  {
    std::wstringstream ss;
    for (size_t i = 0; i < tokens.size() - 1; ++i) {
      ss << tokens[i] << delim;
    }
    ss << tokens[tokens.size() - 1];

    _str = ss.str();
  }

  void Format(const wchar_t *fmt, ...)
  {
    if (nullptr != fmt) {
      va_list marker = NULL;
      va_start(marker, fmt);
      size_t nLength = _vscwprintf(fmt, marker) + 1;
      _str.resize(nLength);
      _vsnwprintf_s(GetBuffer(), _str.size(), nLength, fmt, marker);
      _str.resize(nLength - 1);
      va_end(marker);
    }
  }
};


class ZwStringA : public ZwStringT<std::string, char>
{
public:
  ZwStringA(){}
  ZwStringA(const std::string &s) : ZwStringT<std::string, char>(s) {}
  ZwStringA(const ZwStringT<std::string, char> &s) {}
  ZwStringA(const char* p)
  {
    if (nullptr == p)
    {
      p = "";
    }
    _str = p;
  }
  ZwStringA(const char *p,int len) : ZwStringT<std::string, char>(p,len) {}
  std::wstring utf8_to_unicode()
  {
    const char *source = _str.c_str();
    int source_len  = _str.length();
    if (source_len == 0) {
      return std::wstring();
    }
    size_t dest_len = 0;
    dest_len        = ::MultiByteToWideChar(CP_UTF8, 0, source, source_len, 0, 0);

    std::wstring dest(dest_len, '\0');
    ::MultiByteToWideChar(CP_UTF8, 0, source, -1, &dest[0], dest_len);
    return dest;
  }

  std::wstring ansi_to_unicode()
  {
    const char *source = _str.c_str();
    int source_len  = (int)_str.length();
    if (source_len == 0) {
      return std::wstring();
    }
    int dest_len = 0;
    UINT cp         = ::GetACP();
    dest_len        = ::MultiByteToWideChar(cp, 0, source, source_len, 0, 0);

    std::wstring dest(dest_len, '\0');
    ::MultiByteToWideChar(cp, 0, source, -1, &dest[0], dest_len);
    return dest;
  }

  std::string utf8_to_ansi()
  {
    ZwStringW temp = utf8_to_unicode();
    return temp.unicode_to_ansi();
  }

  std::string ansi_to_utf8()
  {
    ZwStringW temp = ansi_to_unicode();
    return temp.unicode_to_utf8();
  }

  void Repeat(const std::string &str, unsigned int times)
  {
    std::stringstream ss;
    for (unsigned int i = 0; i < times; ++i) {
      ss << str;
    }
    _str = ss.str();
  }

  bool ReadFile(const std::wstring &filepath)
  {
    std::ifstream ifs(filepath.c_str());
    if (!ifs.is_open())
    {
      return false;
    }
    _str = std::string((std::istreambuf_iterator<char>(ifs)), (std::istreambuf_iterator<char>()));
    ifs.close();
    return true;
  }

  void WriteFile(const std::wstring &filepath)
  {
    std::ofstream ofs(filepath.c_str());
    ofs << _str;
    ofs.close();
  }

  void Join(const std::vector<std::string> &tokens, const std::string &delim, const bool trim_empty = false)
  {
    std::stringstream ss;
    for (size_t i = 0; i < tokens.size() - 1; ++i) {
      ss << tokens[i] << delim;
    }
    ss << tokens[tokens.size() - 1];

    _str = ss.str();
  }

  template <typename... Args> 
  void Format(const char *format, Args... args)
  {
    int length = std::snprintf(nullptr, 0, format, args...);
    if (length <= 0) {
      return;
    }
    _str.resize(length + 1);
    std::snprintf(GetBuffer(),length + 1, format, args...);
    _str.resize(length);
  }
};

#define ZW_W2A(x)   (ZwStringW(x).unicode_to_ansi())
#define ZW_A2W(x)   (ZwStringA(x).ansi_to_unicode())
#define ZW_W2UTF(x) (ZwStringW(x).unicode_to_utf8())
#define ZW_A2UTF(x) (ZwStringA(x).ansi_to_utf8())
#define ZW_UTF2W(x) (ZwStringA(x).utf8_to_unicode())
#define ZW_UTF2A(x) (ZwStringA(x).utf8_to_ansi())

#define ZW_W2A2(x,y)   (ZwStringW(x,y).unicode_to_ansi())
#define ZW_A2W2(x,y)   (ZwStringA(x,y).ansi_to_unicode())
#define ZW_W2UTF2(x,y) (ZwStringW(x,y).unicode_to_utf8())
#define ZW_A2UTF2(x,y) (ZwStringA(x,y).ansi_to_utf8())
#define ZW_UTF2W2(x,y) (ZwStringA(x,y).utf8_to_unicode())
#define ZW_UTF2A2(x,y) (ZwStringA(x,y).utf8_to_ansi())
