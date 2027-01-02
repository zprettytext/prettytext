#pragma once
#include <memory>
#include <mutex>
#include <wrl.h>
#include <dcomp.h>
#include "WebView2.h"
#include "UnifyWebView.h"
#include "PrettyUtils/ui/directx/DCompTargetImpl.h"
#include "messageroute/WebViewMessageRoute.h"
#include "ZipArchive.h"

using namespace Microsoft::WRL;

class PRETTYTEXT_CLASS MsEdgeWebView2 :public IWebViewInst
{
public:
  MsEdgeWebView2();
  ~MsEdgeWebView2();
  void SetBlackgroundColor(COLORREF color);
  // The visual is composited inside a layer's visual (a floating preview pane) instead of the
  // window root. Positions are then relative to that layer, and the visual stays out of the
  // window's visual stack, which only holds root-level visuals.
  void SetNestedVisual(bool nested) { _nestedVisual = nested; }
  void SetVisualOrigin(int x, int y) { _visualOrigin = { x, y }; }
  bool CreateWebview(HWND parentWindow);
  bool CreateCompositionWebview(HWND parentWindow,IDCompositionVisual* rootVisual);
  // Device-loss recovery: recreate the composition visual on the new DComp
  // device and rebind the composition controller to it.
  bool RebindCompositionVisual(IDCompositionVisual* rootVisual, bool visible);

  void OnCreateWebView2Control(ICoreWebView2Controller* controller);

  void Navigate();

  bool OnMouseMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
  bool SetParent(HWND parentWindow);

// IUnifyWebViewInstance
  void Refresh()override;
  std::wstring GetUrl()override;
  void ExecuteJavascript(const std::wstring& jsCode)override;
  void Navigate(const std::wstring& url) override;
  std::wstring GetGuid() override;
  void PostWebMessage(const std::wstring& message) override;
  void CloseWebView() override;
  std::wstring  GetDocumentTitle() override;
  void RegisterSink(IWebViewInstSink* sink) override;
  void UnRegisterSink(IWebViewInstSink* sink) override;

  void LoadZipFile(const std::wstring& currentUrl, ICoreWebView2WebResourceRequestedEventArgs* args);
  void RegisterMessageHander(IWebViewMessageHander* hander) override;
  void SetPos(const RECT& rc) override;
  void SetFocus(bool toFocus) override;
  void SetVisible(bool bVisible)  override;
  bool NavigateZipFile(const std::wstring& zipFilePath, const std::wstring& baseUrl, const std::wstring& indexFileName = L"index.html") override;
  bool NavigateZipMemFile(void* buf, int len, const std::wstring& baseUrl, const std::wstring& indexFileName = L"index.html") override;
  HWND GetParentWindow() override;
  
  void DragEnter(void* dropInfo);
  void DragOver(void* dropInfo);
  void DragLeave();
  void Drop(void* dropInfo);
  void EndFocus();
  void ConvertSvg2Png(const std::string& svgBase64, int width, int height);
  bool IsWebViewCreated();
  // Drops the controller, webview and composition visual so a page that is no longer
  // visible stops holding a renderer (and its memory). Sinks and message handlers stay
  // registered, and the next Navigate() recreates the controller through them. The
  // WebView2 environment is process-wide (a file-scope static) and is left alone.
  void ReleaseWebView();
  intptr_t OnGetFavIconData();
private:
  bool InitEnv(const std::wstring& webview2Path);
  HRESULT OnNavigationCompleted(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args);
  HRESULT OnNavigationStarting(ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args);
  HRESULT OnWebResourceRequested(ICoreWebView2* sender, ICoreWebView2WebResourceRequestedEventArgs* args);
  HRESULT OnWebMessageReceived(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args);
  bool TryHandlePrintSharedBuffer(const std::wstring& message, ICoreWebView2WebMessageReceivedEventArgs* args);
  HRESULT OnAcceleratorKeyPressed(ICoreWebView2Controller* sender, ICoreWebView2AcceleratorKeyPressedEventArgs* args);
  HRESULT OnNewWindowRequested(ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args);
  HRESULT OnPermissionRequested(ICoreWebView2* sender, ICoreWebView2PermissionRequestedEventArgs* args);
  HRESULT OnDownloadStateChanged(ICoreWebView2DownloadOperation* sender, IUnknown* args);
  std::wstring GetLocalBaseUrl(const std::wstring& url);
  HRESULT OnDownloadStarting(ICoreWebView2* sender, ICoreWebView2DownloadStartingEventArgs* args);
  HRESULT OnDocumentTitleChanged(ICoreWebView2* sender, IUnknown* args);
  HRESULT OnProcessFailed(ICoreWebView2* sender, ICoreWebView2ProcessFailedEventArgs* args);
private:
  Microsoft::WRL::ComPtr<ICoreWebView2Controller> m_controller;
  Microsoft::WRL::ComPtr<IDCompositionVisual2> _visual;
  Microsoft::WRL::ComPtr<ICoreWebView2CompositionController> m_compositionController;
  Microsoft::WRL::ComPtr<ICoreWebView2CompositionController3> m_compositionController3;
  Microsoft::WRL::ComPtr<ICoreWebView2> m_webview2;
  Microsoft::WRL::ComPtr<ICoreWebView2_3> m_webView2_3;
  Microsoft::WRL::ComPtr<ICoreWebView2_4> m_webView2_4;
  Microsoft::WRL::ComPtr<ICoreWebView2_13> m_webView2_13;
  Microsoft::WRL::ComPtr<ICoreWebView2_15> m_webView2_15;
  void UpdateFavicon();
  void OnFaviconReady(const std::string& faviconData);
  // The archive is owned by WebAppBundle and shared across webviews, so keep a
  // shared_ptr and copy it out under a lock before using it off the UI thread.
  std::shared_ptr<CZipArchive> GetZipArchive();
  void SetZipArchive(std::shared_ptr<CZipArchive> archive);
  std::vector<IWebViewInstSink*> m_sinks;
  // Pending WebView2 controller callbacks capture `this`; the token tells them
  // the object was destroyed while the asynchronous creation was in flight.
  std::shared_ptr<bool> _alive;
  std::wstring m_navigationUrl;
  std::wstring m_guid;

  std::mutex _zipMutex;
  std::shared_ptr<CZipArchive> m_zipArchive;
  WebViewMessageRoute m_msgRoute;
  IDCompositionVisual *_rootVisual = nullptr;

  EventRegistrationToken m_tokenAcceleratorKeyPressed = {};
  EventRegistrationToken m_tokenMoveFocusRequested   = {};
  EventRegistrationToken m_tokenWebResourceRequested = {};
  EventRegistrationToken m_tokenNavigationCompleted = {};
  EventRegistrationToken m_tokenNavigationStarting = {};
  EventRegistrationToken m_tokenWebMessageReceived = {};
  EventRegistrationToken m_tokenPermissionRequested = {};
  EventRegistrationToken m_tokenFaviconChanged = {};
  EventRegistrationToken m_tokenDocumentTitleChanged = {};
  EventRegistrationToken m_tokenProcessFailed = {};
  int m_crashReloadCount = 0;                    // crash 后重载次数，最多 3 次
  static constexpr int kMaxCrashReloadCount = 3; // 最大重载次数限制
  RECT  _region;
  bool  _nestedVisual = false;
  // Origin of the parent visual, in physical pixels: the web view's visual is placed at its
  // region minus this offset.
  POINT _visualOrigin = {};
  HCURSOR _cursor = nullptr;
  HWND  _parentWindow = nullptr;
};

