#include "stdafx.h"
#include "WebApp.h"
#include "PrettyUtils/ui/webview/messageroute/TauriEventBridge.h"
#include "editor/draw/LineDrawer.h"
#include "editor/global/EditorAppDb.h"
#include "editor/app/home/HomeRecent.h"
#include "EditorApp/editor/app/apps/AppsApp.h"

namespace editor_app {
    WebApp::WebApp(view* _view) :BaseApp(_view)
    {
        _msgHander.SetOwner(this);
    }

    WebApp::~WebApp()
    {
       
    }

    bool WebApp::Create(const EditorAppInitParas &paras)
    {
        _webView = new element_ui::webview;
        _webView->get_webview()->RegisterSink(this);
        _webView->get_webview()->RegisterMessageHander(&_msgHander);
        _webView->set_cmd(set_cmd_id::url, std::string(ZW_W2UTF(paras._filePath)));
        _webView->set_cmd(set_cmd_id::title, std::string(paras._title));
        _appUrl = ZW_W2UTF(paras._filePath);
        // Until the first navigation reports back, the tab's URL is loading.
        _statusUrl     = paras._filePath;
        _urlLoading    = true;
        _urlLoadFailed = false;
        // The Home app's recent strip lists web apps next to the built-in ones
        // (doubao, a docs site, ...). Only real pages are recorded: file:// urls
        // are editor previews, not something the user "opened as an app". The
        // title and icon are refined below as the page reports them.
        if (0 == _appUrl.rfind("http://", 0) || 0 == _appUrl.rfind("https://", 0)) {
            HomeRecentStore::Singleton().AddWeb(_appUrl, paras._title);
        }
        // The page title arrives via OnTitleChanged, so report usage there to
        // include the real app name together with its url.
        //editor_model::EditorSetting::SingleInstance().LoadSettingCache();
        return true;
    }

    void WebApp::OnIdle(int64_t idleCnt)
    {
       
    }


    std::any WebApp::GetCmd(EditorAppGetCmd cmd)
    {
        switch (cmd) {
        case EditorAppGetCmd_URI: {
            return _webView->get_cmd(get_cmd_id::file_path);
        }
        case EditorAppGetCmd_GetTitle: {
            if (nullptr != _webView) {
                auto title = _webView->get_cmd(get_cmd_id::title);
                if (title.type() == typeid(std::wstring)) {
                    return std::any_cast<std::wstring>(title);
                }
            }
            return std::wstring();
        }
        case EditorAppGetCmd_CurrentUrl: {
            return _webView ? ZW_W2UTF(_webView->GetUrl()) : std::string();
        }

        default: break;
        }

        return {};
    }

    element *WebApp::GetEditorView() 
    {
      return _webView;
    }

    intptr_t WebApp::Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas)
    {
        if (EditorAppCmd_SwitchForeground == cmd) {
            const bool foreground = (notifyParas.iv != 0);
            if (foreground != _isForeground) {
                _isForeground = foreground;
                if (foreground) {
                    UpdateStatusBar();
                }
                else {
                    // The shared info slot belongs to the foreground view.
                    element_ui::StatusBar::CheckUpdateItemDisplayText(
                        EditorAppStatusBar_Info, PR_STR(PR_STR_STATUS_READY));
                }
            }
        }
        return BaseApp::Invoke(cmd, notifyParas);
    }

    void WebApp::UpdateStatusBar()
    {
        if (!_isForeground) {
            return;
        }
        if (_statusUrl.empty()) {
            element_ui::StatusBar::CheckUpdateItemDisplayText(
                EditorAppStatusBar_Info, PR_STR(PR_STR_STATUS_READY));
            return;
        }

        const std::string url = ZW_W2UTF(_statusUrl);
        std::string text      = url;
        if (_urlLoading) {
            text = PrettyRes_Format(PR_STR_STATUS_URL_LOADING, {url});
        }
        else if (_urlLoadFailed) {
            text = PrettyRes_Format(PR_STR_STATUS_URL_LOAD_FAILED, {url});
        }
        element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info, text);
    }

bool WebApp::OnGetWebViewCreatePara(HWND &parent, IDCompositionVisual *&rootVisual)
{
    parent     = _view->GetHostWindow();
    rootVisual = (IDCompositionVisual *)_view->GetRootVisual();

    // A preview pane composites its content in its own layer. Parenting the page visual
    // there keeps it inside the pane - clipped by the pane and stacked with it - instead of
    // floating over the whole window, above whatever else is drawn there.
    if (nullptr != _compositionParent && nullptr != _webView) {
        rootVisual = _compositionParent;
        _webView->get_webview()->SetNestedVisual(true);
    }
    return true;
}

bool WebApp::OnDropFiles(const std::wstring &srcName, std::vector<std::wstring> paths)
{
    json payload;
    std::vector<std::string> fileList;
    fileList.reserve(paths.size());
    for (const auto &path : paths) {
        fileList.push_back(w2utf(path));
    }
    payload["files"] = fileList;

    TauriEventBridge::EmitTo(_webView->get_webview(), "fileDrop", payload);
    return true;
}

void WebApp::OnNavigateStart(const std::wstring& url)
{
    _statusUrl     = url;
    _urlLoading    = true;
    _urlLoadFailed = false;
    UpdateStatusBar();
}

void WebApp::OnNavigateFinish(int errorCode, int httpStatus)
{
    // A failed navigation leaves the web view empty, which is why a page that "has no
    // background" and a page that never loaded look the same.
    if (0 == errorCode) {
        LOG(WARNING) << "[WebApp] navigation failed, status " << httpStatus;
    }
    _webView->SetLoading(false);
    _webView->stop_loading_animation();

    // Only a navigation we announced can settle the status slot: external links
    // redirected to the browser never call OnNavigateStart.
    if (_urlLoading) {
        _urlLoading    = false;
        _urlLoadFailed = (0 == errorCode);
        if (!_urlLoadFailed && nullptr != _webView) {
            const std::wstring current = _webView->GetUrl();
            if (!current.empty()) {
                _statusUrl = current;
            }
        }
        UpdateStatusBar();
    }

    // Fallback for pages that never report a title: derive a name from the URL.
    if (!_webAppTelemetrySent && !_appUrl.empty()) {
        std::string name = _appUrl.substr(_appUrl.find_last_of('/') + 1);
        const size_t suffix = name.find_first_of("?#");
        if (suffix != std::string::npos) name.resize(suffix);
        ReportWebAppUsage(name.empty() ? "home" : name);
    }
}

void WebApp::OnUnifyWebViewInstanceCreated(bool success)
{
    if (success)
    {
        _webView->SetLoading(true);
        _webView->start_loading_animation();
    }
    else
    {
        // No navigation will report back: settle the status as failed.
        _urlLoading    = false;
        _urlLoadFailed = true;
        UpdateStatusBar();
    }
}

void WebApp::OnFaviconChanged(const std::wstring& curl, const std::string& faviconData)
{
    auto url = std::any_cast<std::string>(_webView->get_cmd(get_cmd_id::file_path));
    if (faviconData.empty() || url.empty()) return;

    // The page's own icon is what makes it recognisable in the Home strip.
    HomeRecentStore::Singleton().UpdateWebIcon(url, faviconData);

    auto apps = EditorApp_GetSpecialApp(EditorAppType_Apps);
    if (nullptr != apps) {
        InvokeParas notifyParas;
        notifyParas.wstrv = ZW_UTF2W(url);
        notifyParas.strv  = faviconData;
        if (!apps->Invoke(EditorAppCmd_SetIconData, notifyParas))
        {
            _icon = std::make_unique<pixmap>(faviconData.data(), faviconData.size(), 1.f);
        }
    }
    auto ctrol = GetView()->FindControl(ElementUIId_DocTabBar);
    if (ctrol) {
        event_out_para o;
        event_para ep(update_title, _webView->GetId());
        ctrol->notify(ep, o);
    }
   
}

void WebApp::ReportWebAppUsage(const std::string& name)
{
    if (_webAppTelemetrySent || name.empty()) return;
    _webAppTelemetrySent = true;
    telemetry::Telemetry::record_feature_usage("web_app",
        { { "name", name }, { "url", _appUrl } });
}

void WebApp::OnTitleChanged(const std::wstring &title)
{
    ReportWebAppUsage(ZW_W2UTF(title));

    // Keep the Home strip's label in step with the real page title.
    if (!title.empty()) {
        const std::any path = _webView->get_cmd(get_cmd_id::file_path);
        if (path.type() == typeid(std::string)) {
            HomeRecentStore::Singleton().UpdateWebTitle(std::any_cast<std::string>(path),
                                                        ZW_W2UTF(title));
        }
    }

    auto ctrol = GetView()->FindControl(ElementUIId_DocTabBar);
    if (ctrol) {
        event_out_para o;
        event_para ep(update_title, _webView->GetId());
        ep.text = ZW_W2UTF(title);
        _webView->set_cmd(set_cmd_id::title, ep.text);
        ctrol->notify(ep, o);
    }
}

bool WebApp::OnAcceleratorKeyPressed(int vkCode)
{
    if (vkCode == 'P' && (::GetKeyState(VK_CONTROL) & 0x8000)) {
        EditorApp_ShowGlobalSearch(true);
        return true;
    }
    return false;
}

intptr_t WebApp::OnGetFavIconData()
{
    if (_icon)
    {
        return (intptr_t)_icon.get();
    }

    auto appsApp = dynamic_cast<editor_app::AppsApp *>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Apps));

    auto url = std::any_cast<std::string>(_webView->get_cmd(get_cmd_id::file_path));
    InvokeParas notifyParas;
    notifyParas.strv = url;
    return (intptr_t)appsApp->Invoke(EditorAppCmd_SetUrlIcon, notifyParas);
}

}