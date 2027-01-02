#include "stdafx.h"
#include "AriaDowloadMgr.h"
#include <regex>
#include <filesystem>

#include <Shlobj.h>
#include <Shlwapi.h>
#include "PrettyUtils/base/buffer/MemoryStream.h"
namespace
{
bool ParseUrl(const std::wstring &url, std::wstring &host, INTERNET_PORT &port,std::wstring &path, bool &isHttps)
{
  URL_COMPONENTS components = {sizeof(components)};
  wchar_t hostBuffer[256]   = {};
  wchar_t pathBuffer[1024]  = {};

  components.lpszHostName     = hostBuffer;
  components.dwHostNameLength = _countof(hostBuffer);
  components.lpszUrlPath      = pathBuffer;
  components.dwUrlPathLength  = _countof(pathBuffer);

  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &components)) {
    return false;
  }

  host    = hostBuffer;
  path    = pathBuffer;
  port    = components.nPort;
  isHttps = (components.nScheme == INTERNET_SCHEME_HTTPS);
  return true;
}

class ScopedWinHttpHandle {
public:
    ScopedWinHttpHandle(HINTERNET h) : m_h(h) {}
    ~ScopedWinHttpHandle() { if (m_h) WinHttpCloseHandle(m_h); }
    operator HINTERNET() const { return m_h; }
    HINTERNET* operator&() { return &m_h; }
    bool IsValid() const { return m_h != nullptr; }

private:
    HINTERNET m_h;
};
}


static void GetDirectoryAndFileNameFromPath(const std::wstring& path, std::wstring& directory, std::wstring& filename) {
  size_t lastSeparator = path.find_last_of(L"/\\");

  if (lastSeparator != std::string::npos) {
    directory = path.substr(0, lastSeparator);
    filename = path.substr(lastSeparator + 1);
  }
  else {
    directory = L"";
    filename = path;
  }
}

AriaDowloadMgr::~AriaDowloadMgr()
{
  CancelAllDownload();
}

AriaDowloadMgr& AriaDowloadMgr::getInstance()
{
  static AriaDowloadMgr s_instance;
  return s_instance;
}

void AriaDowloadMgr::DownloadFile(const std::string& url
  , const std::wstring& savePath
  , const std::map<std::string, std::string>& headers
  , std::string& requestId, const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone
  , const std::function<void(const std::string&, int, int)>& cbOnProgress)
{
  AriaDowloadItem* request = new AriaDowloadItem();
  
  std::wstring cmd(L"\"" + GetExecPath() + L"aria2c.exe\"");
  for (auto it: headers)
  {
    cmd += L" --header ";
    cmd += utf2w(it.first);
    cmd += L":";
    cmd += utf2w(it.second);
  }

  std::wstring directory, filename;
  GetDirectoryAndFileNameFromPath(savePath, directory, filename);
  if (!directory.empty())
  {
    cmd += L" -d \"";
    cmd += directory;
    cmd += L"\"";
  }
  cmd += L" -o ";
  cmd += filename;
  cmd += L" ";
  cmd += utf2w(url);

  request->m_downloadProcess.SetCommand(cmd.c_str());
  requestId = GetGuidA();
  request->m_result = std::async([request, cbOnProgress, cbOnRequestDone, requestId,this, savePath, filename]() {
    std::string outText;
    std::regex pattern(R"(([0-9.]+)([MK]iB)/([0-9.]+)([MK]iB)\((\d{1,3})%\))");
    request->m_downloadProcess.CreateChildProcessReadPipe(INFINITE,
      [&outText, &pattern, cbOnProgress, cbOnRequestDone, requestId, savePath, this]
    (char* data, int len) {

        outText += std::string(data, len);

        std::smatch match;
        while (std::regex_search(outText, match, pattern)) {
          float d = float(std::stod(match[1]));
          if (match[2] == "KiB")
          {
            d *= 1024;
          }
          else if (match[2] == "MiB")
          {
            d *= 1024 * 1024;
          }

          float t = float(std::stod(match[3]));
          if (match[4] == "KiB")
          {
            t *= 1024;
          }
          else if (match[4] == "MiB")
          {
            t *= 1024 * 1024;
          }
          cbOnProgress(requestId, (int)d, (int)t);
          outText = match.suffix().str();
        }

      }, [](char* data, int len) {});


    PrettyUtil::HttpResponse reponse;

    size_t pos = outText.find("(OK):download completed");
    if (pos != std::string::npos)
    {
      pos = outText.find(" Download complete:");
      pos += strlen(" Download complete:");
      size_t pos2 = pos + 1;
      while (outText[pos2] != '\r' && outText[pos2] != '\n')
      {
        pos2++;
      }
      reponse.outPath = strip(outText.substr(pos, pos2 - pos));
      ReplaceString(reponse.outPath, "/", "\\");
      reponse.httpStatus = 200;
      reponse.errorCode = PrettyUtil::ErrorCode::OK;
    }
    else
    {
      reponse.httpStatus = 0;
      reponse.errorCode = PrettyUtil::ErrorCode::UNKNOWN_ERROR;
      reponse.errorMessage = "download failed: " + w2utf(filename);
      
      DeleteFile(std::wstring(savePath + L".aria2").c_str());
      DeleteFile(savePath.c_str());
    }
    /*TaskSyncWindow::GetInstance().PostTask([cbOnRequestDone, requestId, reponse, this] {
      cbOnRequestDone(requestId, reponse);
      auto it = m_requsts.find(requestId);
      if (it != m_requsts.end())
      {
        delete it->second;
        m_requsts.erase(it);
      }
      });*/
  });
  m_requsts.insert(std::make_pair(requestId, request));
}

void AriaDowloadMgr::CurlDownloadFile(const std::string &url, const std::wstring &savePath,
  const std::map<std::string, std::string> &headers, std::string &requestId,
  const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone,
  const std::function<void(const std::string &, int, int)> &cbOnProgress)
{
  AriaDowloadItem *request = new AriaDowloadItem();

  std::wstring cmd = L"\"C:\\Windows\\System32\\curl.exe\"";

  for (const auto &[k, v] : headers) {
    cmd += L" --header \"" + utf2w(k + ": " + v) + L"\"";
  }

  cmd += L" --progress-bar  -L"; //--silent
  cmd += L" -o \"" + savePath + L"\" ";
  cmd += utf2w(url);

  request->m_downloadProcess.SetCommand(cmd.c_str());
  requestId = GetGuidA();

  request->m_result = std::async([request, cbOnProgress, cbOnRequestDone, requestId, savePath, this]() {
    std::string outText;
    std::regex progressRegex(R"((\d{1,3})\s*%)");

    request->m_downloadProcess.CreateChildProcessReadPipe(
      INFINITE,
      [&outText, &progressRegex, cbOnProgress, requestId](char *data, int len) {
        outText += std::string(data, len);
        std::smatch match;
        while (std::regex_search(outText, match, progressRegex)) {
          int percent = std::stoi(match[1]);
          cbOnProgress(requestId, percent, 100);
          outText = match.suffix().str();
        }
      },
      [](char *, int) {
      } // stderr 忽略
    );

    PrettyUtil::HttpResponse response;

    // 成功判断：exit code == 0 且文件存在
    if (request->m_downloadProcess._exitCode == 0 && PathFileExistsW(savePath.c_str())) {
      response.outPath    = w2utf(savePath);
      response.httpStatus = 200;
      response.errorCode  = PrettyUtil::ErrorCode::OK;
    }
    else {
      response.httpStatus   = 0;
      response.errorCode    = PrettyUtil::ErrorCode::UNKNOWN_ERROR;
      response.errorMessage = "curl download failed: " + w2utf(savePath);
      DeleteFile(savePath.c_str());
    }

    TaskManager::Singleton().PostUITask([cbOnRequestDone, requestId, response, this] {
      cbOnRequestDone(requestId, response);
      auto it = m_requsts.find(requestId);
      if (it != m_requsts.end()) {
        delete it->second;
        m_requsts.erase(it);
      }
    });
  });

  m_requsts.insert(std::make_pair(requestId, request));
}


bool AriaDowloadMgr::Get(const std::wstring &url, 
  const std::map<std::wstring, std::wstring> &headers, std::string &requestId,
  const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone)
{
  return Request(L"GET", url, "", headers, requestId, cbOnRequestDone);
}

bool AriaDowloadMgr::Post(const std::wstring &url, const std::string &body,
  const std::map<std::wstring, std::wstring> &headers, std::string &requestId,
  const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone)
{
  return Request(L"POST", url, body, headers, requestId, cbOnRequestDone);
}

bool AriaDowloadMgr::Request(const std::wstring &method, const std::wstring &url, const std::string &body,
  const std::map<std::wstring, std::wstring>&headers
  , std::string& requestId
  , const std::function<void(const std::string&, const PrettyUtil::HttpResponse&)>& cbOnRequestDone)
{
  AriaDowloadItem *request = new AriaDowloadItem();
  requestId = GetGuidA();
  m_requsts.insert(std::make_pair(requestId, request));

  request->m_result = std::async([request, cbOnRequestDone, requestId, this, method, body, url, headers]() {
    SetThreadName(L"http_request");
    
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool isHttps       = false;
    std::string responseData;
    PrettyUtil::HttpResponse reponse;
    reponse.httpStatus = 0;
    reponse.errorCode = PrettyUtil::ErrorCode::UNKNOWN_ERROR;

    do {
        if (!ParseUrl(url, host, port, path, isHttps)) {
            reponse.errorMessage = "Parse URL failed";
            break;
        }

        ScopedWinHttpHandle hSession = WinHttpOpen(L"PrettyText", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!hSession.IsValid()) {
            reponse.errorMessage = "WinHttpOpen failed";
            break;
        }

        ScopedWinHttpHandle hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
        if (!hConnect.IsValid()) {
            reponse.errorMessage = "WinHttpConnect failed";
            break;
        }

        ScopedWinHttpHandle hRequest = WinHttpOpenRequest(hConnect, method.c_str(), path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, isHttps ? WINHTTP_FLAG_SECURE : 0);

        if (!hRequest.IsValid()) {
            reponse.errorMessage = "WinHttpOpenRequest failed";
            break;
        }

        std::wstring headerStr;
        for (const auto &pair : headers) {
            headerStr += pair.first + L": " + pair.second + L"\r\n";
        }

        BOOL bResult = WinHttpSendRequest(hRequest,
            headerStr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerStr.c_str(), (DWORD)-1L,
            body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.c_str(), (DWORD)body.size(), (DWORD)body.size(), 0);

        if (!bResult || !WinHttpReceiveResponse(hRequest, nullptr)) {
            reponse.errorMessage = "WinHttp response failed";
            break;
        }

        // Get actual status code
        DWORD dwStatusCode = 0;
        DWORD dwSize = sizeof(dwStatusCode);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &dwStatusCode, &dwSize, WINHTTP_NO_HEADER_INDEX)) {
            reponse.httpStatus = dwStatusCode;
        }

        // Read response
        DWORD bytesAvailable = 0;
        while (WinHttpQueryDataAvailable(hRequest, &bytesAvailable) && bytesAvailable > 0) {
            std::string buffer(bytesAvailable, '\0');
            DWORD bytesRead = 0;
            if (!WinHttpReadData(hRequest, &buffer[0], bytesAvailable, &bytesRead))
                break;
            buffer.resize(bytesRead);
            responseData.append(buffer);
        }

        reponse.response = std::move(responseData);
        reponse.errorCode = PrettyUtil::ErrorCode::OK;

    } while (false);

    TaskManager::Singleton().PostUITask([cbOnRequestDone, requestId, reponse, this] {
      cbOnRequestDone(requestId, reponse);
      auto it = m_requsts.find(requestId);
      if (it != m_requsts.end()) {
        delete it->second;
        m_requsts.erase(it);
      }
    });
  });

  return true;
}



void AriaDowloadMgr::WinHttpDownloadFile(const std::string &url, const std::wstring &savePath,
  const std::map<std::string, std::string> &headers, std::string &requestId,
  const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone,
  const std::function<void(const std::string &, int, int)> &cbOnProgress)
{
  AriaDowloadItem *request = new AriaDowloadItem();

  requestId         = GetGuidA();
  request->m_result = std::async(
    [request, cbOnProgress, cbOnRequestDone, requestId, this, savePath, url, headers]() {
      bool success       = false;
      HINTERNET hSession = nullptr;
      HINTERNET hConnect = nullptr;
      HINTERNET hRequest = nullptr;
      std::string errMsg;
      do {
        hSession = WinHttpOpen(L"PrettyText", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
          WINHTTP_NO_PROXY_BYPASS, 0);

        if (!hSession) {
          errMsg = "Error: Unable to open WinHTTP session.";
          break;
        }

        std::wstring host, path;
        INTERNET_PORT port;
        bool isHttps;

        if (!ParseUrl(utf2w(url).c_str(), host, port, path, isHttps)) {
          std::wcerr << L"Error: Unable to crack URL.\n";
          WinHttpCloseHandle(hSession);
          break;
        }

#define NET_TIMEOUT (30 * 60 * 1000)
        if (!WinHttpSetTimeouts(hSession, NET_TIMEOUT, NET_TIMEOUT, NET_TIMEOUT, NET_TIMEOUT)) {
          errMsg = "Error: Unable to set timeout.";
          break;
        }

        HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
        if (!hConnect) {
          errMsg = "Error: Unable to connect to host.";
          break;
        }

        if (request->m_canceled) {
          break;
        }

        hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), NULL, WINHTTP_NO_REFERER,
          WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);

        if (!hRequest) {
          errMsg = "Error: Unable to open request.";
          DWORD err = GetLastError();
          break;
        }

        if (request->m_canceled) {
          break;
        }

        DWORD dwFlags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE
                        | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &dwFlags, sizeof(dwFlags));

        // Add custom headers
        for (const auto &header : headers) {
          std::wstring fullHeader = utf2w(header.first + ": " + header.second);
          if (!WinHttpAddRequestHeaders(hRequest, fullHeader.c_str(), (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD)) {
            errMsg = "Error: Unable to add header:";
          }
        }

        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
          errMsg = "Error: Unable to send request.";
          DWORD err = GetLastError();
          break;
        }

        if (request->m_canceled) {
          break;
        }

        if (!WinHttpReceiveResponse(hRequest, NULL)) {
          errMsg = "Error: Unable to receive response.";
          return;
        }

        DWORD dwDownloaded = 0;
        DWORD dwTotalSize  = 0;
        DWORD dwSize       = 4;
        MemoryStream memmoryStream;
        if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, 0,
              &dwTotalSize, &dwSize, 0)) {
          errMsg = "unable to query total size";
          break;
        }

        if (request->m_canceled) {
          break;
        }

        memmoryStream.SetInitCapacity(dwTotalSize);

        int currenbufLen   = 4096 * 16;
        LPVOID lpOutBuffer = malloc(currenbufLen);
        do {
          dwSize = 0;
          if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
            errMsg = "Error: Unable to query data available.";
            break;
          }

          if (dwSize == 0)
          {
            if (memmoryStream.GetPos() == dwTotalSize)
            {
              break;
            }
          }
             
          if (dwSize > currenbufLen) {
            free(lpOutBuffer);
            lpOutBuffer  = malloc(dwSize);
            currenbufLen = dwSize;
          }

          if (!lpOutBuffer) {
            errMsg = "Error: Out of memory.";
            break;
          }

          ZeroMemory(lpOutBuffer, dwSize);

          if (!WinHttpReadData(hRequest, (LPVOID)lpOutBuffer, dwSize, &dwDownloaded)) {
            errMsg = "Error: Unable to read data.";
            break;
          }
          memmoryStream.Write((const char *)lpOutBuffer, dwDownloaded);

          if (dwTotalSize > 0) {
            int t = dwTotalSize;
            int d = memmoryStream.GetPos();

            cbOnProgress(requestId, d, t);
          }

          if (request->m_canceled) {
            break;
          }

        } while (dwSize >= 0);
        free(lpOutBuffer);

        if (request->m_canceled) {
          break;
        }

        memmoryStream.SaveToFile(savePath);
        success = true;
      } while (false);

      if (hRequest) {
        WinHttpCloseHandle(hRequest);
      }
      if (hConnect) {
        WinHttpCloseHandle(hConnect);
      }

      if (hConnect) {
        WinHttpCloseHandle(hSession);
      }

      PrettyUtil::HttpResponse reponse;
      reponse.outPath      = w2utf(savePath); // ReplaceString(reponse.outPath, "/", "\\");
      reponse.httpStatus   = 200;
      reponse.errorCode    = PrettyUtil::ErrorCode::OK;
      reponse.errorMessage = errMsg;
      if (request->m_canceled) {
        reponse.errorCode    = PrettyUtil::ErrorCode::REQUEST_CANCELLED;
        reponse.errorMessage = "user canceled operate";
      }
      else if (!success) {
        reponse.errorCode = PrettyUtil::ErrorCode::UNKNOWN_ERROR;
      }

      TaskManager::Singleton().PostUITask([cbOnRequestDone, requestId, reponse, this] {
        cbOnRequestDone(requestId, reponse);
        auto it = m_requsts.find(requestId);
        if (it != m_requsts.end()) {
          delete it->second;
          m_requsts.erase(it);
        }
      });
    });
  m_requsts.insert(std::make_pair(requestId, request));
}


class DownloadCallback : public IBindStatusCallback
{
public:
  DownloadCallback(const std::function<void(const std::string&, int, int)>& cbOnProgress) 
    : m_refCount(1), _cbOnProgress(cbOnProgress){}

  STDMETHODIMP QueryInterface(REFIID riid, void **ppvObject) override
  {
    if (riid == IID_IUnknown || riid == IID_IBindStatusCallback) {
      *ppvObject = static_cast<IBindStatusCallback *>(this);
      AddRef();
      return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
  }

  STDMETHODIMP_(ULONG) AddRef() override { return ++m_refCount; }

  STDMETHODIMP_(ULONG) Release() override
  {
    if (--m_refCount == 0) {
      delete this;
      return 0;
    }
    return m_refCount;
  }

  STDMETHODIMP OnProgress(ULONG ulProgress, ULONG ulProgressMax, ULONG ulStatusCode, LPCWSTR szStatusText) override
  {
    if (ulProgressMax > 0) {
      int percent = static_cast<int>((ulProgress * 100) / ulProgressMax);
      std::wcout << L"Progress: " << percent << L"%\r";
    }
    return S_OK;
  }

  STDMETHODIMP OnStartBinding(DWORD, IBinding *) override { return E_NOTIMPL; }
  STDMETHODIMP GetPriority(LONG *) override { return E_NOTIMPL; }
  STDMETHODIMP OnLowResource(DWORD) override { return E_NOTIMPL; }
  STDMETHODIMP OnStopBinding(HRESULT, LPCWSTR) override { return E_NOTIMPL; }
  STDMETHODIMP GetBindInfo(DWORD *, BINDINFO *) override { return E_NOTIMPL; }
  STDMETHODIMP OnDataAvailable(DWORD, DWORD, FORMATETC *, STGMEDIUM *) override { return E_NOTIMPL; }
  STDMETHODIMP OnObjectAvailable(REFIID, IUnknown *) override { return E_NOTIMPL; }
public:
  const std::function<void(const std::string&, int, int)>& _cbOnProgress;
private:
  ULONG m_refCount;
};
void AriaDowloadMgr::URLDownloadFile(const std::string &url, const std::wstring &savePath,
  const std::map<std::string, std::string> &headers, std::string &requestId,
  const std::function<void(const std::string &, const PrettyUtil::HttpResponse &)> &cbOnRequestDone,
  const std::function<void(const std::string &, int, int)> &cbOnProgress)
{
  AriaDowloadItem* request = new AriaDowloadItem();

  requestId         = GetGuidA();
  request->m_result = std::async(
    [request, cbOnProgress, cbOnRequestDone, requestId, this, savePath, url, headers]() {
        DownloadCallback *callback = new DownloadCallback(cbOnProgress);
        HRESULT hr = URLDownloadToFile(nullptr, ZW_UTF2W(url).c_str(), savePath.c_str(), 0, callback);

        PrettyUtil::HttpResponse reponse;
        reponse.outPath      = w2utf(savePath);
        reponse.httpStatus   = hr;
        reponse.errorCode    = SUCCEEDED(hr)? PrettyUtil::ErrorCode::OK:PrettyUtil::ErrorCode::UNKNOWN_ERROR;
        reponse.errorMessage = {};
        if (request->m_canceled) {
          reponse.errorCode    = PrettyUtil::ErrorCode::REQUEST_CANCELLED;
          reponse.errorMessage = "user canceled operate";
        }
        else
        {
          reponse.errorMessage = ZW_W2UTF(HResultToErrText(hr));
        }

        TaskManager::Singleton().PostUITask([cbOnRequestDone, requestId, reponse, this] {
          cbOnRequestDone(requestId, reponse);
          auto it = m_requsts.find(requestId);
          if (it != m_requsts.end()) {
            delete it->second;
            m_requsts.erase(it);
          }
        });

        callback->Release(); 
    });
  m_requsts.insert(std::make_pair(requestId, request));
}

void AriaDowloadMgr::CancelDownloadFile(const std::string& requestID)
{
  auto it = m_requsts.find(requestID);
  if (it != m_requsts.end())
  {
    it->second->CancelDownloadFile();
  }
}

void AriaDowloadMgr::CancelAllDownload()
{
  for(auto &it: m_requsts)
  {
    it.second->CancelDownloadFile();
  }
}

void AriaDowloadItem::CancelDownloadFile()
{
  m_canceled = true;
  m_downloadProcess.SendKillSignalToProcess();
}
