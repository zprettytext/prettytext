#include "stdafx.h"
#include "HttpRequestMessageHander.h"
#include "PrettyUtils/base/webservice/HttpRequestMgr.h"
#include "PrettyUtils/base/webservice/AriaDowloadMgr.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"

#include "PrettyUtils/base/common/ProcessHelper.h"

#define  REGISTER_JS_HANDER(api,f)  jsHanders_.insert(std::make_pair(api, std::bind(&HttpRequestMessageHander::f, this, std::placeholders::_1)))
HttpRequestMessageHander::HttpRequestMessageHander()
{
  REGISTER_JS_HANDER("network_request", OnJs2C_NetworkRequest);
  REGISTER_JS_HANDER("http_get", OnJs2C_HttpGet);
  REGISTER_JS_HANDER("http_post", OnJs2C_HttpPost);
}



static std::string MergeUrl(std::string const& baseUrl, std::string const& pathText) {
  if (pathText.empty() || baseUrl.empty())
  {
    return baseUrl + pathText;
  }
  size_t tailIndex = baseUrl.length()-1;
  if (baseUrl[tailIndex] == '/' || pathText[0] == '/')
  {
    return baseUrl + pathText;
  }
  return baseUrl + "/" + pathText;
}

void HttpRequestMessageHander::OnJs2C_NetworkRequest(const JsCallInfo& callInfo)
{
  std::string postBody;
  std::map<std::string, std::string> heads;
  
  if (callInfo.paras.contains("headers"))
  {
    auto jsonObj = callInfo.paras["headers"];
    for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
      heads[it.key()] = it.value();
    }
  }
  
  std::string url = callInfo.paras["baseURL"];
  std::string pathText = callInfo.paras["path"];
  url = MergeUrl(url, pathText);

  std::string requestId;
  PrettyUtil::HttpRequestParas paras;
 
  paras.headers = heads;
 
  paras.url = url;

  if (callInfo.paras["method"] == "POST")
  {
    std::map<std::string, std::string> payloads;
    if (callInfo.paras.contains("params"))
    {
      auto jsonObj = callInfo.paras["params"];
      for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
        if (it.value().is_number())
        {
          payloads[it.key()] = std::to_string((int)it.value());
        }
        else if (it.value().is_string())
        {
          payloads[it.key()] = it.value();
        }
      }
    }
    if (callInfo.paras.contains("data"))
    {
      std::string bodyData = callInfo.paras["data"];
      paras.body = bodyData;

    }
    paras.payload = payloads;
    paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_POST;

    PrettyUtil::HttpRequestMgr::Singleton().SendRequest(paras
      , requestId,
      [callInfo](const std::string& reqId, const PrettyUtil::HttpResponse& res)
      {
        std::string errMessage = res.errorMessage;
        if (errMessage.empty())
        {
          errMessage = res.response;
        }

        json replay;
        json parseRes = json::parse(res.response, nullptr, false);
        if (!parseRes.is_discarded()) {
          replay["data"] = parseRes;
        }
        replay["status"] = res.httpStatus;
        for (auto it : res.headers)
        {
          replay["headers"][it.first] = it.second;
        }

        if (res.errorCode == 0) {
            JsCallParser::InvokeTauriCallback(callInfo, replay);
        } else {
            JsCallParser::InvokeTauriErrorCallback(callInfo, errMessage);
        }
      });
  }
  else if(callInfo.paras["method"] == "PUT")
  {
    std::map<std::string, std::string> payloads;
    if (callInfo.paras.contains("params"))
    {
      auto jsonObj = callInfo.paras["params"];
      for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
        if (it.value().is_number())
        {
          payloads[it.key()] = std::to_string((int)it.value());
        }
        else if (it.value().is_string())
        {
          payloads[it.key()] = it.value();
        }
      }
    }
    if (callInfo.paras.contains("data"))
    {
      std::string bodyData = callInfo.paras["data"];
      paras.body = bodyData;

    }
    paras.payload = payloads;
    paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_PUT;

    PrettyUtil::HttpRequestMgr::Singleton().SendRequest(paras
      , requestId,
      [callInfo](const std::string& reqId, const PrettyUtil::HttpResponse& res)
      {
        std::string errMessage = res.errorMessage;
        if (errMessage.empty())
        {
          errMessage = res.response;
        }

        json replay;
        json parseRes = json::parse(res.response, nullptr, false);
        if (!parseRes.is_discarded()) {
          replay["data"] = parseRes;
        }
        replay["status"] = res.httpStatus;
        for (auto it : res.headers)
        {
          replay["headers"][it.first] = it.second;
        }

        if (res.errorCode == 0) {
            JsCallParser::InvokeTauriCallback(callInfo, replay);
        } else {
            JsCallParser::InvokeTauriErrorCallback(callInfo, errMessage);
        }
      });
  }
  else
  {
    std::map<std::string, std::string> parameters;
    if (callInfo.paras.contains("params"))
    {
      auto jsonObj = callInfo.paras["params"];
      for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
        if (it.value().is_number())
        {
          parameters[it.key()] = std::to_string((int64_t)it.value());
        }
        else if (it.value().is_string())
        {
          parameters[it.key()] = it.value();
        }
      }
    }
    paras.parameters = parameters;

    paras.reqType = PrettyUtil::HttpRequestType::HTTP_REQUEST_TYPE_GET;
    PrettyUtil::HttpRequestMgr::Singleton().SendRequest(paras
      , requestId,
      [callInfo](const std::string& reqId, const PrettyUtil::HttpResponse& res)
      {
        std::string errMessage = res.errorMessage;
        if (errMessage.empty())
        {
          errMessage = res.response;
        }

        json replay;
        json parseRes = json::parse(res.response, nullptr, false);
        if (!parseRes.is_discarded()) {
          replay["data"] = parseRes;
        }
        replay["status"] = res.httpStatus;
        for (auto it : res.headers)
        {
          replay["headers"][it.first] = it.second;
        }

        if (res.errorCode == 0) {
            JsCallParser::InvokeTauriCallback(callInfo, replay);
        } else {
            JsCallParser::InvokeTauriErrorCallback(callInfo, errMessage);
        }
      });

  }
  
}

void HttpRequestMessageHander::OnJs2C_HttpGet(const JsCallInfo &callInfo)
{
    std::wstring url = utf2w(callInfo.paras["url"]);
    std::map<std::wstring, std::wstring> heads;

    if (callInfo.paras.contains("headers")) {
        auto jsonObj = callInfo.paras["headers"];
        for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
            heads[utf2w(it.key())] = utf2w(it.value());
        }
    }

    std::string requestId;
    AriaDowloadMgr::getInstance().Get(url, heads, requestId, [callInfo](const std::string &reqId, const PrettyUtil::HttpResponse &res) {
        json replay;
        json parseRes = json::parse(res.response, nullptr, false);
        if (!parseRes.is_discarded()) {
            replay["content"] = parseRes;
        } else {
            replay["content"] = res.response;
        }
        replay["status"] = res.httpStatus;
        for (auto it : res.headers) {
            replay["headers"][it.first] = it.second;
        }

        if (res.errorCode == PrettyUtil::ErrorCode::OK) {
            JsCallParser::InvokeTauriCallback(callInfo, replay);
        } else {
            JsCallParser::InvokeTauriErrorCallback(callInfo, res.errorMessage);
        }
    });
}

void HttpRequestMessageHander::OnJs2C_HttpPost(const JsCallInfo &callInfo)
{
    std::wstring url = utf2w(callInfo.paras["url"]);
    std::string body = callInfo.paras["body"];
    std::map<std::wstring, std::wstring> heads;

    if (callInfo.paras.contains("headers")) {
        auto jsonObj = callInfo.paras["headers"];
        for (auto it = jsonObj.begin(); it != jsonObj.end(); ++it) {
            heads[utf2w(it.key())] = utf2w(it.value());
        }
    }

    std::string requestId;
    AriaDowloadMgr::getInstance().Post(url, body, heads, requestId, [callInfo](const std::string &reqId, const PrettyUtil::HttpResponse &res) {
        json replay;
        json parseRes = json::parse(res.response, nullptr, false);
        if (!parseRes.is_discarded()) {
            replay["content"] = parseRes;
        } else {
            replay["content"] = res.response;
        }
        replay["status"] = res.httpStatus;
        for (auto it : res.headers) {
            replay["headers"][it.first] = it.second;
        }

        if (res.errorCode == PrettyUtil::ErrorCode::OK) {
            JsCallParser::InvokeTauriCallback(callInfo, replay);
        } else {
            JsCallParser::InvokeTauriErrorCallback(callInfo, res.errorMessage);
        }
    });
}
