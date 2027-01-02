#pragma once
#include <nlohmann/json.hpp>
using json = nlohmann::json;

class IWebViewInst;
struct PRETTYTEXT_CLASS JsCallInfo {
  std::string apiName;
  std::string callId;
  uint64_t callbackId = 0;
  uint64_t errorId = 0;
  json    paras;
  IWebViewInst* inst = nullptr;
};

class PRETTYTEXT_CLASS JsCallParser
{
public:
  bool ParseJs2NativeMessage(const std::string& message, JsCallInfo& callInfo);
  static void InvokeTauriCallback(const JsCallInfo& callInfo, const json& responseData);
  static void InvokeTauriErrorCallback(const JsCallInfo& callInfo, const json& errorData);
  
  std::string GenResponseForJs2NativeCall(const JsCallInfo& callInfo
    , const std::string& resPonse
    , int httpstatus
    , bool isSuccess
    , int errorCode
    , const std::string& errorMessage
    , const std::map<std::string, std::string>& extrResponse = {}
  );
  std::string GenSimpleTextResponse(const JsCallInfo& callInfo, const std::string& resPonse, int errorCode, const std::string& errorMessage);
  std::string GenSimpleResponse(const JsCallInfo& callInfo, const json& response, int errorCode, const std::string& errorMessage);
  static void LogToWebConsole(IWebViewInst* webView, const std::string& text);
};

