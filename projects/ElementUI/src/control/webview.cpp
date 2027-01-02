#include "stdafx.h"
#include "webview.h"
#include "PrettyUtils/ui/webview/MsEdgeWebView2.h"
#include <elements/element/layer.hpp>
#include <elements/view.hpp>

namespace element_ui {
    webview::webview() 
    {
      _webview = std::make_unique<MsEdgeWebView2>() ;
    }

    webview::~webview()
    {

    }

    std::wstring webview::GetUrl() const {
        return _webview ? _webview->GetUrl() : std::wstring();
    }

    bool webview::click(context const &ctx, mouse_button btn)
    {
        if (ctx.raw_msg)
        {
            TaskManager::Singleton().PostDiffStackTask([this,raw_msg = ctx.raw_msg]{
                if (_webview)
                    _webview->OnMouseMessage((HWND)raw_msg->win, raw_msg->msg, raw_msg->wp, raw_msg->lp);
                });
         
        }
        return true;
    }

    bool webview::cursor(context const &  ctx , point  p , cursor_tracking  status ,
        cursor_type & type)
    {
        if (ctx.raw_msg) {
            TaskManager::Singleton().PostDiffStackTask([this, raw_msg = ctx.raw_msg] {
                if (_webview)
                    _webview->OnMouseMessage((HWND)raw_msg->win, raw_msg->msg, raw_msg->wp,
                        raw_msg->lp);
            });
           
        }
        return true;
    }

    bool webview::scroll(context const &  ctx , point /* dir */, point /* p */)
    {
        if (ctx.raw_msg) {
            TaskManager::Singleton().PostDiffStackTask([this, raw_msg = ctx.raw_msg] {
                if (_webview)
                    _webview->OnMouseMessage((HWND)raw_msg->win, raw_msg->msg, raw_msg->wp, raw_msg->lp);
            });
        }
        return false;
    }

   /* bool webview::key(context const &ctx, key_info k)
    {
        return false;
    }*/

    void webview::drag(context const &  ctx , mouse_button  btn )
    {
        if (ctx.raw_msg) {
            TaskManager::Singleton().PostDiffStackTask([this, raw_msg = ctx.raw_msg] {
                if (_webview)
                    _webview->OnMouseMessage((HWND)raw_msg->win, raw_msg->msg, raw_msg->wp,
                        raw_msg->lp);
            });
        }
    }

    
    void webview::set_region(const rect & area)
    {
      element::set_region(area);
      RECT r;
      auto scale = get_view()->get_scale();
      r.left   = static_cast<int>(area.left * scale);
      r.right  = static_cast<int>(area.right * scale + 0.5);
      r.top    = static_cast<int>(area.top * scale);
      r.bottom = static_cast<int>(area.bottom * scale + 0.5);
      if (_webview)
      {
        // A web view composited inside its layer's visual (a floating pane) is positioned
        // relative to that layer, not to the window.
        if (layer* lay = get_layer())
        {
          const rect& lr = lay->get_region();
          _webview->SetVisualOrigin((int)(lr.left * scale), (int)(lr.top * scale));
        }
        _webview->SetPos(r);
      }
      if (_loadingAnimation)
      {
          _loadingAnimation->adjust_offset();
      }
    }

    std::any webview::get_cmd(get_cmd_id cmd) const
    {
        if (get_cmd_id::webview_created == cmd) {
            return _webview && _webview->IsWebViewCreated();
        }
        if (get_cmd_id::title == cmd || get_cmd_id::tooltip == cmd) {
            return _tilte;
        }
        if (get_cmd_id::file_path == cmd) {
            return _url;
        }
        if (get_cmd_id::has_icon == cmd)
        {
            return true;
        }
        if (get_cmd_id::icon_id == cmd) {
            return int64_t(icons::web);
        }
        if (get_cmd_id::icon == cmd) {
            if (_webview)
                return _webview->OnGetFavIconData();
            return intptr_t{};
        }
        if (get_cmd_id::tab_menu == cmd) {
            return (int64_t)ElementUIId_DocTabWebMenu;
        }

        return element::get_cmd(cmd);
    }

    void webview::set_cmd(set_cmd_id cmd, std::any data)
    {
        if (set_cmd_id::url == cmd) {
            _url = std::any_cast<const std::string &>(data);

            get_view()->PostDiffStackTask([this]{
                if (_webview)
                    _webview->Navigate(ZW_UTF2W(_url));
            });
            return;
        }
        if (set_cmd_id::visiable == cmd) {
            bool isVisible = std::any_cast<bool>(data);
            if (_webview)
                _webview->SetVisible(isVisible);
            if (isVisible) {
                start_loading_animation();
            }
            else {
                stop_loading_animation();
            }
            return;
        }
        if (set_cmd_id::title == cmd) {
            _tilte = ZW_UTF2W(std::any_cast<const std::string &>(data));
            return;
        }

        return element::set_cmd(cmd, data);
    }

    int webview::get_event_ability()
    {
        return element::get_event_ability() | element::event_drop;
    }

    void webview::start_loading_animation() 
    {
        if (!_loading || nullptr != _loadingAnimation)
        {
            return;
        }

        TaskManager::Singleton().PostUITask([this]() {
            if (_loading) {
                auto view_        = get_view();
                _loadingAnimation = std::make_unique<loading_animation>(view_, false);
                _loadingAnimation->owner_id(GetId());
                _loadingAnimation->show(get_region().center());
            }
        });
    }

    void webview::stop_loading_animation() 
    {
        if (nullptr == _loadingAnimation)
        {
            return;
        }

        TaskManager::Singleton().PostUITask([this]() {
            if (_loadingAnimation) {
                _loadingAnimation->remove_layer();
                _loadingAnimation.reset(nullptr);
            }
        });
    }

    void webview::ReleaseWebView()
    {
        stop_loading_animation();
        if (_webview) {
            _webview->ReleaseWebView();
        }
        // Nothing is loaded any more, so the next url set has to navigate again.
        _url.clear();
    }

    bool webview::end_focus(context const &ctx)
    {
        if (_webview)
        {
            _webview->EndFocus();
            SetFocus(get_view()->GetHostWindow());
        }
        return element::end_focus(ctx);
    }

    void webview::discard_device_resources()
    {
        if (!_webview) {
            return;
        }

        IDCompositionVisual* rootVisual = nullptr;
        if (layer* lay = get_layer()) {
            rootVisual = static_cast<IDCompositionVisual*>(lay->get_root_visual());
            if (nullptr == rootVisual && nullptr != lay->get_native_canvas()) {
                // The owning layer failed to rebind; attaching the nested visual
                // to the window root would place it incorrectly.
                return;
            }
        }
        if (nullptr == rootVisual && get_view()) {
            rootVisual = static_cast<IDCompositionVisual*>(get_view()->GetRootVisual());
        }
        _webview->RebindCompositionVisual(rootVisual, isVisible());
    }

    void webview::notify(const event_para &ep, event_out_para &eop)
    {
        if (ep.event_code == drag_enter) {
            if (_webview)
                _webview->DragEnter(ep.point);
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == drag_over) {
            if (_webview)
                _webview->DragOver(ep.point);
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == drag_leave) {
            if (_webview)
                _webview->DragLeave();
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == notify_code::drop) {
            if (_webview)
                _webview->Drop(ep.point);
            eop.return_code = element_ret_success;
            return;
        }
        if (ep.event_code == notify_code::post_message) {
            if (_webview) {
                _webview->PostWebMessage(ZW_UTF2W(ep.text));
            }
            return;
        }

        element::notify(ep, eop);
    }

    

} // namespace element_ui
