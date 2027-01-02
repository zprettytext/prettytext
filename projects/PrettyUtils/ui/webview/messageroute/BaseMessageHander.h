#pragma once
#include "PrettyUtils/ui/webview/JsCallParser.h"
class IWebViewInst;
class IWebViewMessageHander
{
public:
  virtual bool HanderJsCall(const JsCallInfo& callInfo) = 0;
  virtual ~IWebViewMessageHander(){}
};

enum PublicWebViewMessageHanderType
{
  PublicWebViewMessageHanderType_OS = 1 << 0,
  PublicWebViewMessageHanderType_DB = 1 << 1,
};

class BaseRequestMessageHander :public IWebViewMessageHander
{
public:
  bool HanderJsCall(const JsCallInfo& callInfo) override
  {
    auto it = jsHanders_.find(callInfo.apiName);
    if (it != jsHanders_.end())
    {
      it->second(callInfo);
      return true;
    }
    return false;
  }

protected:
  std::map<std::string, std::function<void(const JsCallInfo&)>> jsHanders_;
};
