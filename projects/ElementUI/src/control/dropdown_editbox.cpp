#include "stdafx.h"
#include "dropdown_editbox.h"

namespace element_ui
{
//void dropdown_editbox::draw(context const &ctx)
//{
//    auto &cnv = ctx.canvas; // The canvas
//    auto stat = cnv.new_state();
//    cnv.SetColor(rgba(120, 120, 120, 128));
//    cnv.SetLineWidth(1.f);
//    rect rc = _region;
//    rc      = rc.inset(1.f, 4.f);
//    cnv.DrawRoundRect(rc, 3.0f);
//
//    rect bounds = get_dropdown_button_region(ctx);
//    bounds      = bounds.inset(3, 6);
//    cnv.SetLineWidth(1.f);
//
//    if (_dropdown_hover) {
//        cnv.SetColor(colors::dark_slate_blue);
//        cnv.FillRoundRect(bounds, 3.f);
//    } else {
//        /*cnv.SetColor(rgb(70, 70, 70));
//        cnv.FillRoundRect(bounds, 3.f);*/
//    }
//
//    auto textc = rgba(150, 150, 150, 255);
//    cnv.SetColor(textc);
//    bounds = bounds.inset(4.5f, 5.0f);
//    bounds = bounds.move(0, 1);
//    cnv.DrawFontIcon(icons::angle_down, bounds, 14);
//
//    /* rect brc = get_dropdown_button_region(ctx);
//     context sctx{ctx, &_dropdown_button, brc};
//     _dropdown_button.draw(sctx);*/
//
//    context sctx{ctx, get_editbox_region(ctx)};
//    _editbox.draw(sctx);
//}

std::string toLower(const std::string &s)
{
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char c) { return std::tolower(c); });
    return result;
}

void dropdown_editbox::show_dropdown_menu(context const &ctx, const std::string &filter_text)
{
    event_para para{get_menu_items,GetId(),  &ctx};
    event_out_para o{element_ret_error_ignore};
    ctx.view.notify(para, o);
    std::vector<std::string> items;
    if (!o.custom_out_paras.empty()) {
        items = std::any_cast<std::vector<std::string>>(o.custom_out_paras[0]);
    }
    
    if (!filter_text.empty()) {

      std::string filter_lower = toLower(filter_text);
      items.erase(std::remove_if(items.begin(), items.end(),
        [filter_lower](const std::string& s) {
                std::string s_lower = toLower(s);
                return s_lower.find(filter_lower) == std::string::npos;
        }), items.end());
     }
   
    basic_menu::show_text_menu(ctx.view, common_control_menulist, items, _region.bottom_left(), GetId(),false, _region.width());
}


void dropdown_editbox::notify(const event_para &ep, event_out_para &eop)
{
    if (ep.event_src_id == GetId())
    {
        return;
    }

    event_para ep1(ep);
    event_out_para o;

    ep1.dest_control_id = 0;
    ep1.event_src_id = GetId();
    ep.ctx->view.notify(ep1, o);
    if (o.return_code == element_ret_success)
    {
        return;
    }

    if (element_click == ep.event_code && ep.event_src_id == _dropButton->GetId()) {
      show_dropdown_menu(*ep.ctx,{});
      ep.ctx->view.set_focus(_box, focus_request::from_click);
    }
    else if (element_text_change == ep.event_code) {
        //show_dropdown_menu(*ep.ctx, ep.text);
    }
    else if (common_control_menulist == ep.event_code) {
      set_cmd(set_cmd_id::value, ep.text);
    }
    else if (key_press == ep.event_code) {
        handle_editbox_key_press(ep, eop);
    }
    else if (get_focus == ep.event_code) {
        if (_show_dropdown_onfocus)
        {
            show_dropdown_menu(*ep.ctx, "");
        }
    }
}

void dropdown_editbox::handle_editbox_key_press(const event_para &ep, event_out_para &eop)
{
    /*auto popMenu = element_ui::CommonUI::GetInstance().GetPopContextMenu();
    if (nullptr != popMenu && GetId() == popMenu->attach_control()) {

        switch (ep.lp) {
        case (int64_t)key_code::enter:
        case (int64_t)key_code::kp_enter: {
            {
                auto *item = popMenu->get_select_item();
                if (nullptr != item) {
                    set_cmd(set_cmd_id::value, item->menu_text());
                    ep.ctx->view.refresh();
                    popMenu->close(ep.ctx->view);

                    event_para ep1(select_menu_item,GetId(), item->menu_text());
                    ep1.ctx = ep.ctx;
                    ep.ctx->view.notify(ep1);
                    eop.return_code = element_ret_success;
                    return;
                }
            }
          
        }
          break;
        case (int64_t)key_code::escape: return;

        case (int64_t)key_code::up:
        case (int64_t)key_code::down: {
            auto &items = popMenu->get_menu_items();
            if (!items.empty()) {
                bool setSelect = false;
                for (int i = 0; i < items.size(); i++) {
                    if (items[i]->is_selected()) {
                        if (ep.lp == (int64_t)key_code::up && i > 0) {
                            items[i]->select(false);
                            items[i - 1]->select(true);
                            ep.ctx->view.refresh();
                        } else if (ep.lp == (int64_t)key_code::down && i < items.size() - 1) {
                            items[i]->select(false);
                            items[i + 1]->select(true);
                            ep.ctx->view.refresh();
                        }
                        setSelect = true;
                        break;
                    }
                }
                if (!setSelect)
                {
                  items[0]->select(true);
                  ep.ctx->view.refresh();
                }
            }
            break;
        }
        }
    } else if (ep.lp == (int64_t)key_code::down) {
        if (_show_dropdown_onfocus)
        {
            show_dropdown_menu(*ep.ctx);
        }
    }

    if (ep.lp == (int64_t)key_code::enter || ep.lp == (int64_t)key_code::kp_enter)
    {
      std::string text = std::any_cast<std::string>(get_cmd(get_cmd_id::get_value));
      if (!text.empty()) {
        event_para ep1(select_menu_item, GetId(), text);
        ep1.ctx = ep.ctx;
        ep.ctx->view.notify(ep1);
        if (popMenu)
        {
          popMenu->close(ep.ctx->view);
        }
      }
      eop.return_code = element_ret_success;
    }*/
}

void dropdown_editbox::set_cmd(set_cmd_id cmd, std::any data)
{
  _box->set_cmd(cmd, data);
}

std::any dropdown_editbox::get_cmd(get_cmd_id cmd) const
{
    return _box->get_cmd(cmd);
}
} // namespace element_ui
