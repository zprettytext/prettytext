#include "stdafx.h"
#include "HttpRequestMgr.h"
#include "cpr/cpr.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

namespace PrettyUtil {

namespace {

  // Builds a cpr session from the request parameters. Shared by the async and the
  // synchronous paths so both behave identically.
  std::shared_ptr<cpr::Session> BuildSession(const HttpRequestParas& paras)
  {
    std::shared_ptr<cpr::Session> session = std::make_shared<cpr::Session>();
    session->SetUrl(cpr::Url{ paras.url });

    if (paras.timeout != 0)
    {
      cpr::Timeout timeout(paras.timeout);
      session->SetTimeout(timeout);
    }

    if (!paras.headers.empty())
    {
      cpr::Header cprHeaders;
      for (const auto& [key, value] : paras.headers) {
        cprHeaders.insert(std::make_pair(key, value));
      }
      session->SetHeader(cprHeaders);
    }

    if (!paras.payload.empty())
    {
      cpr::Payload payload{};
      for (const auto& [key, value] : paras.payload) {
        payload.Add({ key, value });
      }
      session->SetPayload(payload);
    }

    if (!paras.parameters.empty())
    {
      cpr::Parameters parameters{};
      for (const auto& [key, value] : paras.parameters) {
        parameters.Add({ key, value });
      }
      session->SetParameters(parameters);
    }

    if (paras.connectTimeout > 0)
    {
      session->SetOption(cpr::ConnectTimeout{ paras.connectTimeout });
    }

    if (!paras.userAgent.empty())
    {
      session->SetOption(cpr::UserAgent{ paras.userAgent });
    }

    {
      cpr::SslOptions ssl;
      bool hasSsl = false;
      if (!paras.verifySsl)
      {
        ssl.SetOption(cpr::ssl::VerifyPeer{ false });
        ssl.SetOption(cpr::ssl::VerifyHost{ false });
        hasSsl = true;
      }
      if (!paras.caBundlePath.empty())
      {
        ssl.SetOption(cpr::ssl::CaInfo{ std::filesystem::path(ZW_UTF2W(paras.caBundlePath)) });
        hasSsl = true;
      }
      if (!paras.caPath.empty())
      {
        ssl.SetOption(cpr::ssl::CaPath{ std::filesystem::path(ZW_UTF2W(paras.caPath)) });
        hasSsl = true;
      }
      if (hasSsl) session->SetSslOptions(ssl);
    }

    if (!paras.proxy.empty())
    {
      const std::map<std::string, std::string> proxies{
          {"http", paras.proxy}, {"https", paras.proxy}};
      session->SetOption(cpr::Proxies{ proxies });
      if (!paras.proxyUsername.empty())
      {
        cpr::ProxyAuthentication proxyAuth{
            {{"http", cpr::EncodedAuthentication{ paras.proxyUsername, paras.proxyPassword }},
             {"https", cpr::EncodedAuthentication{ paras.proxyUsername, paras.proxyPassword }}}};
        session->SetOption(proxyAuth);
      }
    }

    if (!paras.resolveEntries.empty())
    {
      std::vector<cpr::Resolve> resolves;
      for (const std::string& entry : paras.resolveEntries)
      {
        const std::size_t first = entry.find(':');
        const std::size_t second =
            first == std::string::npos ? std::string::npos : entry.find(':', first + 1);
        if (first == std::string::npos || second == std::string::npos) continue;
        const std::string host = entry.substr(0, first);
        const std::string port = entry.substr(first + 1, second - first - 1);
        const std::string address = entry.substr(second + 1);
        if (host.empty() || address.empty()) continue;
        const int portNumber = std::atoi(port.c_str());
        if (portNumber <= 0 || portNumber > 65535) continue;
        resolves.emplace_back(host, address,
                              std::set<std::uint16_t>{ static_cast<std::uint16_t>(portNumber) });
      }
      if (!resolves.empty()) session->SetOption(resolves);
    }

    if (!paras.bodyFilePath.empty())
    {
      // Stream the body from a file; the callback keeps the stream alive while the
      // session (and its ReadCallback option) is alive.
      const std::wstring widePath = ZW_UTF2W(paras.bodyFilePath);
      auto stream = std::make_shared<std::ifstream>(widePath.c_str(), std::ios::binary);
      if (stream->is_open())
      {
        session->SetOption(cpr::ReadCallback{
            static_cast<cpr::cpr_off_t>(paras.bodyFileSize),
            [stream](char* buffer, std::size_t& size, intptr_t) -> bool {
              stream->read(buffer, static_cast<std::streamsize>(size));
              const std::streamsize got = stream->gcount();
              size = static_cast<std::size_t>(got > 0 ? got : 0);
              return true;
            } });
      }
    }
    else if (!paras.body.empty())
    {
      session->SetBody(paras.body);
    }

    if (paras.progress)
    {
      auto progress = paras.progress;
      session->SetOption(cpr::ProgressCallback{
          [progress](cpr::cpr_pf_arg_t downTotal, cpr::cpr_pf_arg_t downNow,
                     cpr::cpr_pf_arg_t upTotal, cpr::cpr_pf_arg_t upNow, intptr_t) -> bool {
            const uint64_t done = static_cast<uint64_t>(downNow > 0 ? downNow : upNow);
            const uint64_t total = static_cast<uint64_t>(downTotal > 0 ? downTotal : upTotal);
            return progress(done, total);
          } });
    }

    if (paras.verbose) session->SetOption(cpr::Verbose{ true });

    if (paras.autoMode != HttpAuthMode::NONE)
    {
      cpr::AuthMode authMode = cpr::AuthMode::BASIC;
      switch (paras.autoMode)
      {
      case HttpAuthMode::BASIC:
        authMode = cpr::AuthMode::BASIC;
        break;
      case HttpAuthMode::DIGEST:
        authMode = cpr::AuthMode::DIGEST;
        break;
      case HttpAuthMode::NTLM:
        authMode = cpr::AuthMode::NTLM;
        break;
      default:
        break;
      }

      cpr::Authentication auth(paras.username, paras.password, authMode);
      session->SetAuth(auth);
    }

    return session;
  }

  // Maps a cpr response into the PrettyUtil response type.
  void FillResponse(cpr::Response&& r, HttpResponse& response)
  {
    response.response        = std::move(r.text);
    response.httpStatus      = r.status_code;
    response.downloadedBytes = static_cast<uint64_t>(r.downloaded_bytes);
    response.errorMessage = std::move(r.error.message);
    response.headers.clear();
    for (const auto& header : r.header) {
      response.headers[header.first] = header.second;
    }

    response.errorCode = (r.error.code == cpr::ErrorCode::OK)
                             ? ErrorCode::OK
                             : static_cast<ErrorCode>(r.error.code);
  }

} // namespace


class HttpRequest {
public:
  virtual ~HttpRequest() {}
  HttpRequest(cpr::AsyncResponse &&res):asynRes(std::move(res))
  {
    requestID = GetGuidA();
  }
  std::string requestID;
  std::shared_ptr<cpr::Session> session;
  std::shared_ptr<std::ofstream> downloadStream;
  cpr::AsyncResponse asynRes;
  OnRequestDone cbOnRequestDone;
  bool canceled = false;
  bool isSucessful = false;
};

class HttpDownloadRequest :public HttpRequest {
public:
  HttpDownloadRequest(cpr::AsyncResponse&& res) :HttpRequest(std::move(res))
  {
  }
  virtual ~HttpDownloadRequest()
  {
    filestream.close();
    if (!isSucessful)
    {
#ifdef WIN32
      DeleteFileA(savePath.c_str());
#else
      #error DeleteFile not implement
#endif
    }
  }

  std::ofstream filestream;
  std::function<void(const std::string&, uint64_t, uint64_t)> cbOnProgress;
  std::string savePath;
};



HttpRequestMgr::HttpRequestMgr()
{
  //base::App::GetInstance()->AddObserver(this);
}

HttpRequestMgr& HttpRequestMgr::Singleton()
{
  static HttpRequestMgr s_instance;
  return s_instance;
}

void HttpRequestMgr::OnIdle()
{
    if (m_requsts.empty()) {
        return;
    }

    for (auto it = m_requsts.begin(); it != m_requsts.end();) {
        std::future_status st = it->second->asynRes.wait_for(std::chrono::seconds(0));
        if (st == std::future_status::ready) {
            HttpResponse reponse;
            cpr::Response r      = it->second->asynRes.get();
            it->second->isSucessful =
                (r.error.code == cpr::ErrorCode::OK) && (r.status_code >= 200 && r.status_code < 300);
            FillResponse(std::move(r), reponse);
            it->second->cbOnRequestDone(it->first, reponse);

            delete it->second;
            it = m_requsts.erase(it);
            continue;
        }
        ++it;
    }
}

bool HttpRequestMgr::Get(const std::string& url
  , const std::map<std::string, std::string>& headers
  , std::string& requestId
  , const OnRequestDone& cbOnRequestDone)
{
  HttpRequestParas paras;
  paras.reqType = HttpRequestType::HTTP_REQUEST_TYPE_GET;
  paras.headers = headers;
  paras.url = url;
  return SendRequest(paras,requestId, cbOnRequestDone);

  return false;
}

bool HttpRequestMgr::Post(const std::string& url
  , const std::map<std::string, std::string>& headers
  , const std::string& body
  , std::string& requestId
  , const OnRequestDone& cbOnRequestDone)
{
  HttpRequestParas paras;
  paras.reqType = HttpRequestType::HTTP_REQUEST_TYPE_POST;
  paras.headers = headers;
  paras.url = url;
  paras.body = body;
  return SendRequest(paras, requestId, cbOnRequestDone);

  return false;
}



void HttpRequestMgr::CancelRequest(const std::string& requestID)
{
  auto it = m_requsts.find(requestID);
  if (it != m_requsts.end())
  {
    it->second->canceled = true;
  }

}

bool HttpRequestMgr::SendRequest(const HttpRequestParas& paras
  , std::string& requestId
  , const OnRequestDone& cbOnRequestDone
  , HttpResponse* outError)
{
  if (paras.url.empty())
  {
    if (outError)
    {
      outError->errorCode    = ErrorCode::INVALID_URL_FORMAT;
      outError->errorMessage = "empty url";
    }
    return false;
  }

  std::shared_ptr<cpr::Session> session = BuildSession(paras);

  // Streaming download keeps the output stream alive for the request lifetime.
  std::shared_ptr<std::ofstream> downloadStream;
  if (!paras.downloadToFile.empty() &&
      paras.reqType == HttpRequestType::HTTP_REQUEST_TYPE_GET)
  {
    const std::wstring widePath = ZW_UTF2W(paras.downloadToFile);
    downloadStream =
        std::make_shared<std::ofstream>(widePath.c_str(), std::ios::binary | std::ios::trunc);
    if (!downloadStream->is_open())
    {
      if (outError)
      {
        outError->errorCode    = ErrorCode::LOCAL_IO_ERROR;
        outError->errorMessage = "cannot open for writing: " + paras.downloadToFile;
      }
      return false;
    }
  }

  HttpRequest* request = nullptr;
  switch (paras.reqType)
  {
  case HttpRequestType::HTTP_REQUEST_TYPE_GET:
    request = downloadStream
                  ? new HttpRequest(std::move(session->DownloadAsync(*downloadStream)))
                  : new HttpRequest(std::move(session->GetAsync()));
    break;
  case HttpRequestType::HTTP_REQUEST_TYPE_POST:
    request = new HttpRequest(std::move(session->PostAsync()));
    break;
  case HttpRequestType::HTTP_REQUEST_TYPE_PUT:
    request = new HttpRequest(std::move(session->PutAsync()));
    break;
  case HttpRequestType::HTTP_REQUEST_TYPE_HEAD:
    request = new HttpRequest(std::move(session->HeadAsync()));
    break;
  case HttpRequestType::HTTP_REQUEST_TYPE_DELETE:
    request = new HttpRequest(std::move(session->DeleteAsync()));
    break;
  default:
    break;
  }
  
  if (nullptr != request)
  {
    request->cbOnRequestDone = cbOnRequestDone;
    request->session = session;
    request->downloadStream = downloadStream;
    requestId = request->requestID;
    m_requsts.insert(std::make_pair(request->requestID, request));
    return true;
  }

  if (outError)
  {
    outError->errorCode    = ErrorCode::UNSUPPORTED_PROTOCOL;
    outError->errorMessage = "unsupported request type";
  }
  return false;
}

bool HttpRequestMgr::SendRequestSync(const HttpRequestParas& paras, HttpResponse& response)
{
  if (paras.url.empty())
  {
    response.errorCode    = ErrorCode::INVALID_URL_FORMAT;
    response.errorMessage = "empty url";
    return false;
  }

  std::shared_ptr<cpr::Session> session = BuildSession(paras);

  cpr::Response r;
  if (!paras.downloadToFile.empty() &&
      paras.reqType == HttpRequestType::HTTP_REQUEST_TYPE_GET)
  {
    const std::wstring widePath = ZW_UTF2W(paras.downloadToFile);
    std::ofstream file(widePath.c_str(), std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
      response.errorCode    = ErrorCode::LOCAL_IO_ERROR;
      response.errorMessage = "cannot open for writing: " + paras.downloadToFile;
      return false;
    }
    r = session->Download(file);
    file.close();
  }
  else
  {
    switch (paras.reqType)
    {
    case HttpRequestType::HTTP_REQUEST_TYPE_GET:
      r = session->Get();
      break;
    case HttpRequestType::HTTP_REQUEST_TYPE_POST:
      r = session->Post();
      break;
    case HttpRequestType::HTTP_REQUEST_TYPE_PUT:
      r = session->Put();
      break;
    case HttpRequestType::HTTP_REQUEST_TYPE_HEAD:
      r = session->Head();
      break;
    case HttpRequestType::HTTP_REQUEST_TYPE_DELETE:
      r = session->Delete();
      break;
    default:
      response.errorCode    = ErrorCode::UNSUPPORTED_PROTOCOL;
      response.errorMessage = "unsupported request type";
      return false;
    }
  }

  const bool transportOk = (r.error.code == cpr::ErrorCode::OK);
  FillResponse(std::move(r), response);
  return transportOk;
}

bool HttpRequestMgr::GetSync(const std::string& url
  , const std::map<std::string, std::string>& headers
  , HttpResponse& response)
{
  HttpRequestParas paras;
  paras.reqType = HttpRequestType::HTTP_REQUEST_TYPE_GET;
  paras.headers = headers;
  paras.url     = url;
  return SendRequestSync(paras, response);
}

bool HttpRequestMgr::PostSync(const std::string& url
  , const std::map<std::string, std::string>& headers
  , const std::string& body
  , HttpResponse& response)
{
  HttpRequestParas paras;
  paras.reqType = HttpRequestType::HTTP_REQUEST_TYPE_POST;
  paras.headers = headers;
  paras.url     = url;
  paras.body    = body;
  return SendRequestSync(paras, response);
}
}