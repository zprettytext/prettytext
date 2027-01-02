#include "stdafx.h"
#include "JsCallParser.h"
#include "UnifyWebView.h"

bool JsCallParser::ParseJs2NativeMessage(const std::string& message, JsCallInfo& callInfo)
{
  try {
    json ex1 = json::parse(message);

    if (ex1.contains("cmd")) {
      callInfo.apiName = ex1.value("cmd", "");
    } else if (ex1.contains("apiName")) {
      callInfo.apiName = ex1.value("apiName", "");
    } else {
      return false;
    }

    callInfo.callbackId = ex1.value("callback", 0ULL);
    callInfo.errorId = ex1.value("error", 0ULL);
    
    // Fallback for old format
    if (ex1.contains("jsCallId") && ex1["jsCallId"].is_string()) {
      callInfo.callId = ex1["jsCallId"];
    }

    if (ex1.contains("payload")) {
      callInfo.paras = ex1["payload"];
    } else if (ex1.contains("data")) {
      callInfo.paras = ex1["data"];
    } else {
      callInfo.paras = json::object();
    }
    return true;
  } catch (...) {
    return false;
  }
}

void JsCallParser::InvokeTauriCallback(const JsCallInfo& callInfo, const json& responseData)
{
  if (callInfo.callbackId != 0 && callInfo.inst) {
    std::string jsCall = "window.__TAURI_INTERNALS__.runCallback(" + 
                         std::to_string(callInfo.callbackId) + ", " + 
                         responseData.dump() + ");";
    callInfo.inst->ExecuteJavascript(ZW_UTF2W(jsCall));
  }
}

void JsCallParser::InvokeTauriErrorCallback(const JsCallInfo& callInfo, const json& errorData)
{
  if (callInfo.errorId != 0 && callInfo.inst) {
    std::string jsCall = "window.__TAURI_INTERNALS__.runCallback(" + 
                         std::to_string(callInfo.errorId) + ", " + 
                         errorData.dump() + ");";
    callInfo.inst->ExecuteJavascript(ZW_UTF2W(jsCall));
  }
}

std::string JsCallParser::GenResponseForJs2NativeCall(const JsCallInfo& callInfo
  , const std::string& resPonse
  , int httpstatus
  , bool isSuccess
  , int errorCode
  , const std::string& errorMessage
  ,const std::map<std::string, std::string>& extrResponse
)
{
  json res;

  std::string realErrorMessage = errorMessage;
  if (errorCode != 0 && realErrorMessage.empty())
  {
    realErrorMessage = resPonse;
  }

  res["type"] = "apiResponse";
  res["jsCallId"] = callInfo.callId;
  res["errorCode"] = errorCode;
  res["errorMessage"] = realErrorMessage;
  res["data"]["text"] = resPonse;
  res["data"]["httpstatus"] = httpstatus;
 
  for (const auto & it: extrResponse)
  {
    res["data"][it.first] = it.second;
  }
  return res.dump();
}

std::string JsCallParser::GenSimpleTextResponse(const JsCallInfo& callInfo
  , const std::string& resPonse
  , int errorCode
  , const std::string& errorMessage
)
{
  json res;

  std::string realErrorMessage = errorMessage;
  if (errorCode != 0 && realErrorMessage.empty())
  {
    realErrorMessage = resPonse;
  }

  res["type"] = "apiResponse";
  res["jsCallId"] = callInfo.callId;
  res["errorCode"] = errorCode;
  res["errorMessage"] = realErrorMessage;
  res["data"] = resPonse;
  
  return res.dump();
}


std::string JsCallParser::GenSimpleResponse(const JsCallInfo& callInfo
  , const json& response
  , int errorCode
  , const std::string& errorMessage
)
{
  json res;

  std::string realErrorMessage = errorMessage;
 
  res["type"] = "apiResponse";
  res["jsCallId"] = callInfo.callId;
  res["errorCode"] = errorCode;
  res["errorMessage"] = realErrorMessage;
  res["data"] = response;

  return res.dump();
}


void JsCallParser::LogToWebConsole(IWebViewInst* webView,const std::string& text)
{
  if (nullptr == webView)
  {
    return;
  }

  json res;
  res["type"] = "event";
  res["eventName"] = "LogToWebConsole";
  res["data"]["text"] = text;
  webView->PostWebMessage(ZW_UTF2W(res.dump()));
}


