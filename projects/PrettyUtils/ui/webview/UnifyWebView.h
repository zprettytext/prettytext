#pragma once
#include <dcomp.h>
#include "messageroute/BaseMessageHander.h"

class PRETTYTEXT_CLASS IWebViewInstSink
{
public:
  virtual bool OnGetWebViewCreatePara(HWND &parent, IDCompositionVisual* &rootVisual) {return false;}
  virtual void OnUnifyWebViewInstanceCreated(bool success) {}
  virtual void OnUnifyWebViewInstanceDestroyed(const std::wstring& controlGuid) {}
  virtual void OnNavigateStart(const std::wstring& url) {}
  virtual void OnNavigateFinish(int errorCode, int httpStatus) {}
  virtual bool OnRecvWebMessage(const std::wstring& message) { return false; }
  virtual void OnDectectWhiteScreen() {}
  virtual bool OnGetRequestHeader(const std::wstring& url,std::map<std::wstring, std::wstring> &headers) { return false; }
  virtual void OnDownloadFinish(const std::wstring& url, const std::wstring& savePath, bool isSuccess) {}
  virtual bool OnAcceleratorKeyPressed(int vkCode) { return false; }
  virtual bool OnDropFiles(const std::wstring& srcName, std::vector<std::wstring> paths) { return false; }
  virtual void OnFaviconChanged(const std::wstring& url, const std::string& faviconData) {}
  virtual void OnTitleChanged(const std::wstring& title) {}
  virtual intptr_t OnGetFavIconData() { return 0; }
};

class PRETTYTEXT_CLASS IWebViewInst
{
public:
  virtual void Navigate(const std::wstring& url) = 0;
  virtual bool NavigateZipFile(const std::wstring& zipFilePath, const std::wstring& baseUrl, const std::wstring& indexFileName=L"index.html") = 0;
  virtual bool NavigateZipMemFile(void* buf, int len, const std::wstring& baseUrl, const std::wstring& indexFileName = L"index.html") = 0;
  virtual std::wstring GetGuid() = 0;  //A GUID uniquely identifies the control
  virtual std::wstring GetUrl()  = 0; 
  virtual void Refresh() = 0;
  virtual void ExecuteJavascript(const std::wstring& jsCode) = 0;
  virtual void PostWebMessage(const std::wstring& message) = 0;
  virtual void CloseWebView() = 0;
  virtual void RegisterMessageHander(IWebViewMessageHander* hander) = 0;
  virtual void RegisterSink(IWebViewInstSink* sink) = 0;
  virtual void UnRegisterSink(IWebViewInstSink* sink) = 0;
  virtual void SetPos(const RECT& rc) = 0;
  virtual void SetFocus(bool toFocus)= 0;
  virtual void SetVisible(bool bVisible)= 0;
  virtual std::wstring GetDocumentTitle() = 0;
  // HWND of the window hosting this webview control (parent set at creation).
  virtual HWND GetParentWindow() = 0;
};
