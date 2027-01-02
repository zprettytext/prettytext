#pragma once
class MsEdgeWebView2;
class IWebViewInstSink;
#include <elements/element/loading_animation.hpp>
namespace element_ui {
class ELEMENTUI_CLASS webview : public element
{
public:
    webview();
    ~webview();
    // Control
    int mouse_interact() const override { return cycfi::elements::mouse_focus | cycfi::elements::mouse_click; }
    bool click(context const &ctx, mouse_button btn) override;
    bool cursor(context const &ctx, point p, cursor_tracking status, cursor_type &type);
    bool scroll(context const &ctx, point /* dir */, point /* p */);
    // bool key(context const& ctx, key_info k) override;
    void drag(context const &ctx, mouse_button btn);
    void set_region(const rect &val) override;
    std::any get_cmd(get_cmd_id cmd) const override;
    void notify(const event_para &ep, event_out_para &eop) override;
    void discard_device_resources() override;
    void set_cmd(set_cmd_id cmd, std::any data) override;
    bool end_focus(context const& ctx) override;
    int get_event_ability() override;
    void start_loading_animation();
    void stop_loading_animation();
    // Release the underlying WebView2 objects while keeping this control usable: the
    // next `set_cmd(url, ...)` recreates them. Used to free resources for a page that
    // has been hidden for a while.
    void ReleaseWebView();
    MsEdgeWebView2 *get_webview() const { return _webview.get(); }
    // URL of the page currently loaded, empty before the first navigation.
    std::wstring GetUrl() const;
    bool GetLoading() const { return _loading; }
    void SetLoading(bool val) { _loading = val; }
protected:
    std::unique_ptr<MsEdgeWebView2> _webview;
    std::wstring _tilte;
    std::string _url;
    std::unique_ptr<loading_animation> _loadingAnimation;
    bool _loading = false;
};
} // namespace element_ui
