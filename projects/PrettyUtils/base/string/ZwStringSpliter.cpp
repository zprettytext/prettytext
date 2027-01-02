// http://stackoverflow.com/a/9379203/106471
#include "stdafx.h"
#include "ZwStringSpliter.h"

using namespace std;

std::vector<std::string> StringSplitA(const std::string &in, const std::string &delim)
{
  std::regex re{delim};
  return std::vector<std::string>{std::sregex_token_iterator(in.begin(), in.end(), re, -1),
    std::sregex_token_iterator()};
}

std::vector<std::wstring> StringSplitW(const std::wstring &in, const std::wstring &delim)
{
  std::wregex re{delim};
  return std::vector<std::wstring>{std::wsregex_token_iterator(in.begin(), in.end(), re, -1),
    std::wsregex_token_iterator()};
}

std::vector<std::string> RawStringSplitA(const char *in, const char *delim)
{
  std::regex re{delim};
  return std::vector<std::string>{std::cregex_token_iterator(in, in + strlen(in), re, -1),
    std::cregex_token_iterator()};
}

std::vector<std::wstring> RawStringSplitW(const wchar_t *in, const wchar_t *delim)
{
  std::wregex re{delim};
  return std::vector<std::wstring>{std::wcregex_token_iterator(in, in + wcslen(in), re, -1),
    std::wcregex_token_iterator()};
}


#if 0
int main() {
  string input_line;
  vector<StringRef> spline;
  long count = 0;
  timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);

  cin.sync_with_stdio(false); //disable synchronous IO
  size_t numWords = 0;
  size_t numChars = 0;

  while(getline(cin, input_line)) {
    spline.clear();
    split3( input_line, spline );
    numWords += spline.size();
    for (vector<StringRef>::const_iterator iter = spline.begin(); iter != spline.end(); ++iter)
      numChars += iter->size();
    count++;
  };

  timespec end;
  clock_gettime(CLOCK_MONOTONIC, &end);
  const double sec = (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) * 1e-9;
  cerr << "C++   : Saw " << count << " lines (" << numWords << " words/" << numChars << " chars) in " << fixed << setprecision(1) << sec << " seconds." ;
  if (sec > 0) {
    const double lps = count / sec;
    cerr << "  Crunch speed: " << fixed << setprecision(1) << lps << endl;
  } else
    cerr << endl;
  return 0;
}
#endif