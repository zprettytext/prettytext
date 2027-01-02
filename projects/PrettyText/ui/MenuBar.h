#pragma once
#include <elements/element/menu.hpp>

class menu_bar_item : public cycfi::elements::element {
public:
    inline static menu_bar_item* active_item = nullptr;

    menu_bar_item(const std::string& text, int64_t menu_id) 
        : _text(text), _menu_id(menu_id) {}
        
    void draw(cycfi::elements::context const& ctx) override {
        auto rc = _region;
        if (_highlight || (active_item == this && cycfi::elements::basic_menu::is_show_menu(ctx.view, _menu_id))) {
            ctx.canvas.SetColor(cycfi::elements::rgba(80, 80, 80, 255));
            ctx.canvas.FillRoundRect(rc, 4.f);
        }
        ctx.canvas.SetColor(cycfi::elements::rgba(200, 200, 200, 255));
        ctx.canvas.FillText(_text.c_str(), rc, cycfi::elements::align::center | cycfi::elements::align::middle);
    }
    
    bool click(cycfi::elements::context const& ctx, cycfi::elements::mouse_button btn) override {
        if (btn.down && btn.state == cycfi::elements::mouse_button::left) {
           cycfi::elements::basic_menu::show_menu(ctx.view, _menu_id, _region.bottom_left(),false);
           active_item = this;
            return true;
        }
        return false;
    }
    
    bool cursor(cycfi::elements::context const& ctx, cycfi::elements::point p, cycfi::elements::cursor_tracking status, cycfi::elements::cursor_type& cursorType) override {
        bool was_highlight = _highlight;
        _highlight = (status != cycfi::elements::cursor_tracking::leaving);
        
        if (active_item != nullptr && cycfi::elements::basic_menu::is_show_menu(ctx.view)) {
            if (active_item != this) {
                cycfi::elements::basic_menu::check_hide_menu(ctx.view, nullptr);
                cycfi::elements::basic_menu::show_menu(ctx.view, _menu_id, _region.bottom_left(), false);
                active_item = this;
            }
        }

        if (was_highlight != _highlight) {
            ctx.view.refresh(_region);
        }
        return true;
    }
    
    int mouse_interact() const override { return cycfi::elements::mouse_click; }
    cycfi::elements::view_limits limits(cycfi::elements::context const& ctx) const override { 
        // Measure the rendered text instead of UTF-8 byte length; CJK glyphs are
        // multi-byte and would otherwise get an oversized (spaced-out) box.
        float width = std::max(40.f, (float)ctx.canvas.MeasureText(_text.c_str()).size.x + 16.f);
        return {{width, 24.f}, {width, 24.f}}; 
    }
    
private:
    std::string _text;
    int64_t _menu_id = 0;
    bool _highlight = false;
};

inline cycfi::elements::h_layout* make_menu_bar(const std::vector<std::pair<std::string, int64_t>>& menus) {
    auto bar = new cycfi::elements::h_layout;
    bar->alignItems(YGAlignCenter);
    for (const auto& m : menus) {
        bar->addChild(new menu_bar_item(m.first, m.second));
    }
    return bar;
}
