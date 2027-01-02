#pragma once
#include <winhttp.h>
#include <future>
#include "PrettyUtils/base/common/ProcessHelper.h"
#include "PrettyUtils/base/webservice/HttpRequestMgr.h"

class PRETTYTEXT_CLASS AriaDowloadItem
{
public:
  void CancelDownloadFile();

public:
  ProcessHelper     m_downloadProcess;
  bool              m_canceled = false;
  std::future<void> m_result;
};

class PRETTYTEXT_CLASS AriaDowloadMgr
{
public:
  ~AriaDowloadMgr();
  static AriaDowloadMgr& getInstance();
  void DownloadFile(const std::string& url
    , const std::wstring& savePath
    , const std::map<std::string, std::string>& headers
    , std::string& requestId
    , const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone
    , const std::function<void(const std::string&, int, int)>& cbOnProgress); 
  void CurlDownloadFile(const std::string& url, const std::wstring& savePath, const std::map<std::string, std::string>& headers, std::string& requestId, const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone, const std::function<void(const std::string&, int, int)>& cbOnProgress);
  bool Get(const std::wstring& url, const std::map<std::wstring, std::wstring>& headers, std::string& requestId, const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone);
  bool Post(const std::wstring& url, const std::string& body, const std::map<std::wstring, std::wstring>& headers, std::string& requestId, const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone);
  bool Request(const std::wstring& method, const std::wstring& url, const std::string& body, const std::map<std::wstring, std::wstring>& headers, std::string& requestId, const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone);
  void WinHttpDownloadFile(const std::string &url, const std::wstring &savePath,
    const std::map<std::string, std::string> &headers, std::string &requestId,
    const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone,
    const std::function<void(const std::string &, int, int)> &cbOnProgress);
  void URLDownloadFile(const std::string &url, const std::wstring &savePath,
    const std::map<std::string, std::string> &headers, std::string &requestId,
    const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone,
    const std::function<void(const std::string &, int, int)> &cbOnProgress);
  void CancelDownloadFile(const std::string& requestID);
  void CancelAllDownload();
private:
  std::map<std::string, AriaDowloadItem*> m_requsts;
};

