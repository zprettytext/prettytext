// http://stackoverflow.com/a/9379203/106471
#pragma once
#include <iomanip>
#include <sstream>
#include <ctime>
#include <iterator>
#include <vector>
#include <regex>


template <typename T>
class StringItem
{
private:
  T const*     begin_;
  int          size_;

public:
  int size() const { return size_; }
  T const* begin() const { return begin_; }
  T const* end() const { return begin_ + size_; }

  StringItem( T const* const begin, int const size )
    : begin_( begin )
    , size_( size )
  {}
};

template <typename T>
void QuickStringSplit(const T* str, int len, std::vector<StringItem<T>>& result, char delimiter = ' ')
{
  enum State { inSpace, inToken };

  State state             = inSpace;
  T const *pTokenBegin = 0;
  for (int i = 0; i < len; i++) {
    State const newState = (str[i] == delimiter ? inSpace : inToken);
    if (newState != state) {
      switch (newState) {
      case inSpace: result.push_back(StringItem<T>(pTokenBegin, int(&str[i] - pTokenBegin))); break;
      case inToken: pTokenBegin = &str[i];
      }
    }
    state = newState;
  }
  if (state == inToken) {
    result.push_back(StringItem<T>(pTokenBegin, (int)(&str[len - 1] - pTokenBegin + 1)));
  }
}

PRETTYTEXT_CLASS std::vector<std::string> StringSplitA(const std::string& in, const std::string& delim);
PRETTYTEXT_CLASS std::vector<std::wstring>StringSplitW(const std::wstring& in, const std::wstring& delim);
PRETTYTEXT_CLASS std::vector<std::string> RawStringSplitA(const char* in, const char* delim);
PRETTYTEXT_CLASS std::vector<std::wstring>RawStringSplitW(const wchar_t* in, const wchar_t* delim);

template <typename E, 
  typename TR = std::char_traits<E>, 
  typename AL = std::allocator<E>,
  typename _str_type = std::basic_string<E, TR, AL>>
std::vector<_str_type> StringSplitT(const std::basic_string<E, TR, AL> &in,
  const std::basic_string<E, TR, AL> &delim)
{
  std::basic_regex<E> re{delim};
  return std::vector<_str_type>{
    std::regex_token_iterator<typename _str_type::const_iterator>(in.begin(), in.end(), re, -1),
    std::regex_token_iterator<typename _str_type::const_iterator>()};
}
