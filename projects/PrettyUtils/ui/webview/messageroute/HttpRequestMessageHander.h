#pragma once
#include "BaseMessageHander.h"

class HttpRequestMessageHander:public BaseRequestMessageHander
{
public:
  HttpRequestMessageHander();

private:
  void OnJs2C_NetworkRequest(const JsCallInfo& callInfo);
  void OnJs2C_HttpGet(const JsCallInfo& callInfo);
  void OnJs2C_HttpPost(const JsCallInfo& callInfo);
};
