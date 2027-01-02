#pragma once
#include "PrettyUtils/ui/webview/MsEdgeWebView2.h"
#include "WebAppMsgHander.h"


namespace editor_app {
  class WebApp:public BaseApp, public IWebViewInstSink
  {
private:
  public:
    WebApp(view* _view);
    ~WebApp();
    bool Create(const EditorAppInitParas& paras)  override;
    void OnIdle(int64_t idleCnt)override;
    std::any GetCmd(EditorAppGetCmd cmd) override;
    element* GetEditorView() override;
    std::string GetName() override { return "WebApp"; }
    // Composite this page inside the given visual - the layer of a floating preview pane -
    // instead of the window root, so it is clipped and stacked with the pane. Non-owning:
    // the layer owns the visual and outlives the app.
    void SetCompositionParent(IDCompositionVisual* visual) { _compositionParent = visual; }
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;

    //IWebViewInstSink
    bool OnGetWebViewCreatePara(HWND& parent, IDCompositionVisual*& rootVisual) override;
    bool OnDropFiles(const std::wstring& srcName, std::vector<std::wstring> paths) override;

    void OnNavigateStart(const std::wstring& url) override;
    void OnNavigateFinish(int errorCode, int httpStatus) override;
    void OnUnifyWebViewInstanceCreated(bool success) override;
    void OnFaviconChanged(const std::wstring& url, const std::string& faviconData) override;
    void OnTitleChanged(const std::wstring& title) override;


    bool OnAcceleratorKeyPressed(int vkCode) override;


    intptr_t OnGetFavIconData() override;

  private:
    // Report web_app usage once, after the page title is known.
    void ReportWebAppUsage(const std::string& name);
    // Publishes the URL / loading state into the shared status bar while this app
    // is the foreground tab.
    void UpdateStatusBar();

    element_ui::webview *_webView     = nullptr;
    IDCompositionVisual*  _compositionParent = nullptr;
    WebAppMsgHander _msgHander;
    std::unique_ptr<pixmap> _icon;
    std::string _appUrl;
    bool _webAppTelemetrySent = false;
    std::wstring _statusUrl;      // URL shown in the status bar
    bool _isForeground = false;
    bool _urlLoading   = false;
    bool _urlLoadFailed = false;
  };
}