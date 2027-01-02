#include "stdafx.h"
#include "SearchEditbox.h"

namespace editor_app {

std::string toLower(const std::string &s)
{
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char c) { return std::tolower(c); });
    return result;
}

void SearchEditbox::show_dropdown_menu(context const &ctx, const std::string &filter_text)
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

    if (items.empty()) {
        return;
    }

    basic_menu::check_hide_menu(ctx.view, nullptr);
    // Built here instead of show_text_menu() so the menu carries a control id:
    // the arrow keys locate it again through view::FindControl.
    basic_menu *menu = basic_menu::make_text_menu(ctx.view, common_control_menulist, items, true, _region.width());
    menu->owner_id(GetId());
    menu->set_id(EditorAppControlId_ViewSearchMenu);
    basic_menu::show_menu(ctx.view, menu, _region.bottom_left(), _region.width());
}

basic_menu *SearchEditbox::find_dropdown_menu(context const &ctx)
{
    // A menu removed from the layer list is no longer found, so a list closed
    // elsewhere can never leave a stale pointer behind.
    return dynamic_cast<basic_menu *>(ctx.view.FindControl(EditorAppControlId_ViewSearchMenu));
}

int SearchEditbox::dropdown_index(basic_menu *menu)
{
    const int64_t highlighted = menu->hight_item();
    const int count           = menu->childCount();
    for (int i = 0; i < count; ++i) {
        element *child = menu->getChild(i);
        if (nullptr != child && child->GetId() == highlighted) {
            return i;
        }
    }
    return -1;
}

void SearchEditbox::highlight_dropdown_item(context const &ctx, basic_menu *menu, int index)
{
    const int count = menu->childCount();
    if (count <= 0) {
        return;
    }
    if (index < 0) {
        index = 0;
    }
    else if (index >= count) {
        index = count - 1;
    }
    element *child = menu->getChild(index);
    if (nullptr == child) {
        return;
    }
    menu->hight_item(child->GetId());
    ctx.view.refresh(menu->get_region());
}


void SearchEditbox::notify(const event_para &ep, event_out_para &eop)
{
    bool Aa = false;
    bool Wb = false;
    ep.ctx->view.GetControlValue(EditorAppControlId_ViewSearchCase, Aa);
    ep.ctx->view.GetControlValue(EditorAppControlId_ViewSearchWordBold, Wb);

    // Toggle the history list; a second click on the arrow closes it again.
    if (element_click == ep.event_code && nullptr != _historyButton
        && ep.event_src_id == _historyButton->GetId()) {
        if (nullptr != find_dropdown_menu(*ep.ctx)) {
            basic_menu::check_hide_menu(ep.ctx->view, nullptr);
        }
        else {
            show_dropdown_menu(*ep.ctx, "");
        }
        ep.ctx->view.set_focus(_box, focus_request::from_click);
        return;
    }

    if (element_click == ep.event_code && ep.event_src_id == _dropButton->GetId()) {
        event_para ep2(0, EditorAppControlId_ViewSearch, ep.ctx);
        ep2.text = _box->value();
        ep2.lp = Aa;
        ep2.wp = Wb;
        ep.ctx->view.notify(ep2);
        return;
    }

    if (ep.event_src_id == GetId())
    {
        return;
    }

    // The dropdown keys are handled before the event is forwarded: on Enter the
    // app handler would start a search for the text typed so far and throw away
    // the entry picked from the list.
    if (key_press == ep.event_code && handle_editbox_key_press(ep, eop)) {
        return;
    }

    event_para ep1(ep);
    event_out_para o;
    //ep1.event_code = ep1.event_src_id;
    ep1.dest_control_id = 0;
    ep1.event_src_id = GetId();
    ep1.lp              = Aa;
    ep1.wp              = Wb;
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
        // Typing makes the highlighted entry stale: the list would otherwise
        // still be committed with Enter while the text no longer matches it.
        if (nullptr != find_dropdown_menu(*ep.ctx)) {
            basic_menu::check_hide_menu(ep.ctx->view, nullptr);
        }
    }
    else if (common_control_menulist == ep.event_code) {
      set_cmd(set_cmd_id::value, ep.text);
    }
    // get_focus is deliberately not handled: gaining the focus must not open the
    // history list. It opens on Down or on the drop button only.
}

bool SearchEditbox::handle_editbox_key_press(const event_para &ep, event_out_para &eop)
{
    const key_code key = (key_code)ep.lp;
    if (key != key_code::down && key != key_code::up
        && key != key_code::enter && key != key_code::kp_enter
        && key != key_code::escape) {
        return false;
    }
    if (nullptr == ep.ctx) {
        return false;
    }
    context const &ctx = *ep.ctx;
    basic_menu *menu   = find_dropdown_menu(ctx);

    switch (key) {
    case key_code::escape:
        if (nullptr == menu) {
            return false;
        }
        basic_menu::check_hide_menu(ctx.view, nullptr);
        eop.return_code = element_ret_success;
        return true;

    case key_code::down:
        if (nullptr == menu) {
            // First press opens the history list with its first entry selected.
            show_dropdown_menu(ctx, "");
            menu = find_dropdown_menu(ctx);
            if (nullptr == menu) {
                eop.return_code = element_ret_success;
                return true;
            }
            highlight_dropdown_item(ctx, menu, 0);
        }
        else {
            highlight_dropdown_item(ctx, menu, dropdown_index(menu) + 1);
        }
        eop.return_code = element_ret_success;
        return true;

    case key_code::up:
        if (nullptr == menu) {
            return false;
        }
        highlight_dropdown_item(ctx, menu, dropdown_index(menu) - 1);
        eop.return_code = element_ret_success;
        return true;

    case key_code::enter:
    case key_code::kp_enter: {
        if (nullptr == menu) {
            // No list: the default Enter path searches the typed text.
            return false;
        }
        const int index = dropdown_index(menu);
        element *entry  = (index >= 0) ? menu->getChild(index) : nullptr;
        if (nullptr == entry) {
            // Open but nothing selected: drop the list and search the typed text.
            basic_menu::check_hide_menu(ctx.view, nullptr);
            return false;
        }
        // Same path as clicking the entry: fills the box and runs the search.
        mouse_button btn{};
        btn.down  = true;
        btn.state = mouse_button::left;
        entry->click(ctx, btn);
        eop.return_code = element_ret_success;
        return true;
    }

    default:
        return false;
    }
}

void SearchEditbox::set_cmd(set_cmd_id cmd, std::any data)
{
  _box->set_cmd(cmd, data);
}

void SearchEditbox::SelectAllText()
{
    // init_view() always creates a search_editbox for _box.
    static_cast<search_editbox *>(_box)->select_all_text();
}

std::any SearchEditbox::get_cmd(get_cmd_id cmd) const
{
    return _box->get_cmd(cmd);
}
} // namespace element_ui
