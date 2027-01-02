#pragma once
#include "PrettyUtils/ui/webview/JsCallParser.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"

class WebViewMessageRoute
{
public:
  WebViewMessageRoute();
  ~WebViewMessageRoute();
  bool OnRecvWebMessage(IWebViewInst* inst,const std::wstring& message);
  void OnUnifyWebViewInstanceDestroyed(const std::wstring& guid);
  void RegisterMessageHander(IWebViewMessageHander* hander);
private:
  std::list<IWebViewMessageHander*> messageHanders_;
};
