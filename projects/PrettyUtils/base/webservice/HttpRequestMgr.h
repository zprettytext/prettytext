#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
namespace PrettyUtil
{
  enum ErrorCode {
    OK = 0,
    CONNECTION_FAILURE,
    EMPTY_RESPONSE,
    HOST_RESOLUTION_FAILURE,
    INTERNAL_ERROR,
    INVALID_URL_FORMAT,
    NETWORK_RECEIVE_ERROR,
    NETWORK_SEND_FAILURE,
    OPERATION_TIMEDOUT,
    PROXY_RESOLUTION_FAILURE,
    SSL_CONNECT_ERROR,
    SSL_LOCAL_CERTIFICATE_ERROR,
    SSL_REMOTE_CERTIFICATE_ERROR,
    SSL_CACERT_ERROR,
    GENERIC_SSL_ERROR,
    UNSUPPORTED_PROTOCOL,
    REQUEST_CANCELLED,
    TOO_MANY_REDIRECTS,
    UNKNOWN_ERROR = 1000,
    // Local (client side) failure, e.g. cannot open the download target.
    LOCAL_IO_ERROR = 1001,
  };

  enum class HttpAuthMode
  { 
    NONE,
    BASIC,
    DIGEST,
    NTLM
  };

  enum class HttpRequestType {
    HTTP_REQUEST_TYPE_GET,
    HTTP_REQUEST_TYPE_POST,
    HTTP_REQUEST_TYPE_PUT,
    HTTP_REQUEST_TYPE_HEAD,
    HTTP_REQUEST_TYPE_DELETE,
  };
  
  class HttpResponse {
  public:
    virtual ~HttpResponse() {}
    std::string response;
    int httpStatus = 0;
    ErrorCode errorCode = UNKNOWN_ERROR;
    std::string errorMessage;
    std::string outPath;
    std::map<std::string, std::string> headers;
    // Bytes written when downloadToFile was used.
    uint64_t downloadedBytes = 0;
  };
  using OnRequestDone = std::function<void(const std::string&, const HttpResponse&)>;
  struct HttpRequestParas {
  public:
    HttpRequestType reqType;
    std::string url;
    std::map<std::string, std::string> headers;
    std::map<std::string, std::string> payload;
    std::map<std::string, std::string> parameters;
    HttpAuthMode autoMode = HttpAuthMode::NONE;
    std::string username;
    std::string password;
    std::string body;
    int timeout = 0;

    // ---- optional streaming / progress ----
    // Streams the request body from this file (UTF-8 path); `body` is ignored.
    std::string bodyFilePath;
    uint64_t    bodyFileSize = 0;
    // Streams the response body into this file (UTF-8 path) instead of `body`.
    std::string downloadToFile;
    // Transfer progress, (done, total) in bytes; return false to abort.
    std::function<bool(uint64_t done, uint64_t total)> progress;

    // ---- optional per request transport overrides ----
    std::string proxy;             // http://, https:// or socks5://
    std::string proxyUsername;
    std::string proxyPassword;
    std::string caBundlePath;      // PEM file
    std::string caPath;            // CA directory
    bool        verifySsl = true;
    std::string userAgent;
    std::vector<std::string> resolveEntries;  // "HOST:PORT:ADDRESS"
    int         connectTimeout = 0;           // ms
    bool        verbose = false;
  };

  class HttpRequest;
  class PRETTYTEXT_CLASS HttpRequestMgr:public base::AppObserver
  {
  public:
    HttpRequestMgr();
    static HttpRequestMgr& Singleton();
    void OnIdle() override;
    bool Get(const std::string& url
      , const std::map<std::string, std::string>& headers
      , std::string& requestId
      , const OnRequestDone & cbOnRequestDone);

    bool Post(const std::string& url
      , const std::map<std::string, std::string>& headers
      , const std::string& body 
      , std::string& requestId
      , const OnRequestDone& cbOnRequestDone);

    void CancelRequest(const std::string &requestID);
    
    bool SendRequest(const HttpRequestParas & paras
      , std::string& requestId
      , const OnRequestDone& cbOnRequestDone
      , HttpResponse* outError = nullptr);

    // Synchronous request. Blocks until the response arrives or the timeout expires.
    // It does not use the async request table / OnIdle pump, so it is safe to call from
    // a worker thread (do not call it on the UI thread).
    // Returns true when the request completed at the transport level; inspect
    // response.httpStatus / response.errorCode for the actual result.
    bool SendRequestSync(const HttpRequestParas & paras, HttpResponse & response);

    bool GetSync(const std::string& url
      , const std::map<std::string, std::string>& headers
      , HttpResponse & response);

    bool PostSync(const std::string& url
      , const std::map<std::string, std::string>& headers
      , const std::string& body
      , HttpResponse & response);

  private:
    std::map<std::string, HttpRequest*> m_requsts;
  };
}