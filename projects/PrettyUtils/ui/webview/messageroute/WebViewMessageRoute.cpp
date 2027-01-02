#include "stdafx.h"
#include "WebViewMessageRoute.h"
#include "OsMessageHander.h"
#include "HttpRequestMessageHander.h"
#include "TauriBridge.h"
#include "TauriEventBridge.h"
#include "AppHandlers.h"
#include "FileMessageHander.h"
static OsMessageHander osMessageHander;
static HttpRequestMessageHander httpRequestHander;
static TauriBridge tauriBridge;
static FileMessageHander fileMessageHander;

WebViewMessageRoute::WebViewMessageRoute()
{
  RegisterMessageHander(&osMessageHander);
  RegisterMessageHander(&httpRequestHander);
  //RegisterMessageHander(&dbRequestHander);
  
  RegisterAppHandlers(tauriBridge);
  RegisterMessageHander(&tauriBridge);
  RegisterMessageHander(&TauriEventBridge::Instance());
  RegisterMessageHander(&fileMessageHander);
}

WebViewMessageRoute::~WebViewMessageRoute()
{
    
}

bool WebViewMessageRoute::OnRecvWebMessage(IWebViewInst* inst, const std::wstring& message)
{
  std::string  jsonMsg = ZW_W2UTF(message);
  JsCallInfo   callInfo;
  JsCallParser parser;
  if (!parser.ParseJs2NativeMessage(jsonMsg, callInfo))
  {
    return false;
  }
  callInfo.inst = inst;

  for (auto& it : messageHanders_)
  {
    if (it->HanderJsCall(callInfo))
    {
      return true;
    }
  }

  return false;
}

void WebViewMessageRoute::OnUnifyWebViewInstanceDestroyed(const std::wstring &guid) 
{
    osMessageHander.OnUnifyWebViewInstanceDestroyed(guid);
    TauriEventBridge::Instance().OnUnifyWebViewInstanceDestroyed(guid);
}

void WebViewMessageRoute::RegisterMessageHander(IWebViewMessageHander* hander)
{
  if (nullptr == hander)
  {
    return;
  }

  const auto it = std::find(messageHanders_.begin(), messageHanders_.end(), hander);
  if (it == messageHanders_.end())
  {
    messageHanders_.push_back(hander);
  }
}
