/*=============================================================================
   Copyright (c) 2016-2023 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "stdafx.h"
#include "yoga_tab.hpp"
#include <yoga/Yoga.h>

namespace element_ui
{

    enum yoga_tab_item_type { none, nomal, add, start };
    struct yoga_tab_item : element ,public ZwWeakPtr {
        yoga_tab_item(yoga_tab_item_type type, element* relview, float height = 30.f)
            : _type(type), _rel_view(relview), _item_height(height)
        {
          setSize(30.f, _item_height);
        }
       
        float get_width(view *view_)
        {
            float width        = 160.f;
            std::wstring title;

            auto ss = _rel_view->get_cmd(get_cmd_id::title);
            if (ss.type() == typeid(std::wstring)) {
                title = std::any_cast<std::wstring>(ss);
            }
            bool has_icon = false;
            auto has_icon_res = _rel_view->get_cmd(get_cmd_id::has_icon);
            if (has_icon_res.type() == typeid(bool)) {
                has_icon = std::any_cast<bool>(has_icon_res);
            }
            if (title.empty()) {
                title = _text;
            }
            if (title.length() > 50)
            {
                title = title.substr(0, 50) + L"...";
            }

            canvas cvs{view_->GetNativeCanvas()};
            auto size = cvs.MeasureText(ZW_W2UTF(title).c_str());
            width     = size.size.x + 40.f;
            if (has_icon)
            {
                width += 20.f;
            }
            return width;
        }

        void drag(context const &ctx, mouse_button btn) override
        {
          if (_type == yoga_tab_item_type::nomal)
          {
            _close_height = _closable && get_close_region(ctx).includes(btn.pos);
            if (!_close_click)
            {
              parent_ele()->on_drag(this, ctx, btn);
            }
          }
        }

        view_limits limits(context const& ctx) const override { return { {30, _item_height}, {30, _item_height} }; }
        void draw(context const& ctx)
        {
            ctx.canvas.SetColor(rgba(65, 66, 67, 255));
            auto parent = parent_ele();
            auto state = _state;
            bool value = state.value;
            bool hilite = state.hilite;
            bool enabled = state.enabled;

            if (state.hilite) {
                ctx.canvas.SetColor(rgba(95, 96, 97, 255));
            }

            rect rc = _region;
            if (_type == yoga_tab_item_type::add) {
                float w = rc.width();
                float h = rc.height();
                point p = { rc.left + w / 2, rc.top + h / 2 };
                float r = 13.f;
                if (parent_ele()->is_bottom())
                {
                    r = 10.f;
                }

                ctx.canvas.FillEllipse(p, { r, r });
                ctx.canvas.SetColor(rgba(192, 192, 192, 255));

                ctx.canvas.DrawLine({ rc.left + w / 2, rc.top + 9 }, { rc.left + w / 2, rc.bottom - 9 });
                ctx.canvas.DrawLine({ rc.left + 9, rc.top + h / 2 }, { rc.right - 9, rc.top + h / 2 });
                return;
            }
            else if (_type == yoga_tab_item_type::start) {
                ctx.canvas.SetColor(rgba(75, 76, 77, 255));
                if (state.hilite) {
                    ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                }

                ctx.canvas.FillRoundRect(rc.inset(2, 2), 5);
                ctx.canvas.SetColor(rgba(192, 192, 192, 255));

                ctx.canvas.DrawFontIcon(icons::down_open, rc.move(0, 2), 14);
                return;
            }
            else if (_type == yoga_tab_item_type::nomal) {
                if (state.value) {
                    if (!parent_ele()->is_bottom())
                    {
                        ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                        ctx.canvas.BeginPath({rc.left + 5, rc.top});
                        ctx.canvas.AddLinePath({rc.right - 5, rc.top}); //-

                        ctx.canvas.AddArcPath({rc.right, rc.top + 5}, {5.f, 5.f});

                        ctx.canvas.AddLinePath({rc.right, rc.bottom - 8}); //|
                        ctx.canvas.AddArcPath({rc.right + 8, rc.bottom}, {8.f, 8.f}, false);

                        ctx.canvas.AddLinePath({rc.left - 8, rc.bottom}); //-
                        ctx.canvas.AddArcPath({rc.left, rc.bottom - 8}, {8.f, 8.f}, false);

                        ctx.canvas.AddLinePath({rc.left, rc.top + 5}); //|
                        ctx.canvas.AddArcPath({rc.left + 5, rc.top}, {5.f, 5.f});
                        ctx.canvas.EndPath();
                        ctx.canvas.FillPath();
                        ctx.canvas.DeletePath();
                        draw_trailing_slot(ctx);
                    }
                    else if (parent_ele()->normal_child_count() > 1)
                    {
                        ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                        ctx.canvas.FillRoundRect(rc,2.f);
                        draw_trailing_slot(ctx);
                    }
                    else if (state.hilite || parent->drag_over_item() == GetId()) {
                        ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                        fill_hover_highlight(ctx, rc);
                        ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                        ctx.canvas.DrawLine({rc.right, rc.top + 5}, {rc.right, rc.bottom - 5});
                        if (state.hilite && _closable) {
                            draw_close_button(ctx);
                        }
                    }
                    else {
                        //
                        ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                        ctx.canvas.DrawLine({rc.right, rc.top + 5}, {rc.right, rc.bottom - 5});
                        draw_tab_badge(ctx);
                    }
                }
                else if (state.hilite || parent->drag_over_item() == GetId()) {
                    ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                    fill_hover_highlight(ctx, rc);
                    ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                    ctx.canvas.DrawLine({ rc.right, rc.top + 5 }, { rc.right, rc.bottom - 5 });
                    if (state.hilite && _closable)
                    {
                      draw_close_button(ctx);
                    }
                }
                else {
                    //
                    ctx.canvas.SetColor(rgba(95, 96, 97, 255));
                    ctx.canvas.DrawLine({ rc.right, rc.top + 5 }, { rc.right, rc.bottom - 5 });
                    draw_tab_badge(ctx);
                }

                if (_rel_view)
                {
                    bool has_icon     = false;
                    pixmap* image = nullptr;

                    auto has_icon_res = _rel_view->get_cmd(get_cmd_id::has_icon);
                    if (has_icon_res.type() == typeid(bool)) {
                        has_icon = std::any_cast<bool>(has_icon_res);

                        if (has_icon)
                        {
                            auto has_icon_res = _rel_view->get_cmd(get_cmd_id::icon);
                            if (has_icon_res.type() == typeid(intptr_t)) {
                                image = (pixmap *)std::any_cast<intptr_t>(has_icon_res);
                            }
                        }
                    }
                    int left_offset = 0;                  
                    if (has_icon)
                    {
                        left_offset += 8;
                        if (image) {
                            auto sz = image->size();
                           
                            ctx.canvas.DrawImage(*image, {0, 0, sz.x, sz.y},
                                {rc.left + left_offset, rc.top + 8.f, rc.left + left_offset + 16,
                                    rc.top + 8.f + 16});
                           
                        }
                        else
                        {
                            int64_t icon_id_ = 0;
                            auto icon_id = _rel_view->get_cmd(get_cmd_id::icon_id);
                            if (icon_id.type() == typeid(int64_t)) {
                                icon_id_ = std::any_cast<int64_t>(icon_id);
                            }

                            // An app may tint its tab icon; the default keeps the
                            // neutral gray the whole tab bar uses.
                            color icon_color = rgba(0xCC, 0xCC, 0xCC, 255);
                            auto icon_color_cmd = _rel_view->get_cmd(get_cmd_id::icon_color);
                            if (icon_color_cmd.type() == typeid(color)) {
                                icon_color = std::any_cast<color>(icon_color_cmd);
                            }

                            ctx.canvas.SetColor(icon_color);
                            ctx.canvas.DrawFontIcon(icon_id_,
                                {rc.left + left_offset, rc.top + 8.f, rc.left + left_offset + 16,
                                    rc.top + 8.f + 16},
                                16);
                        }
                        left_offset += 20;
                    }
                    else
                    {
                        left_offset += 10;
                    }
                   
                    std::string  text = get_text(get_cmd_id::title);
                    rc.right -= 20;
                    rc.left += left_offset;
                    ctx.canvas.SetColor(rgba(192, 192, 192, 255));
                    ctx.canvas.FillText(text.c_str(), rc, align::middle | align::left | align::shorter);
                }
            }
        }

        std::string get_text(get_cmd_id cmd) const
        {
            std::string text;
            if (nullptr != _rel_view)
            {
                auto tilte = _rel_view->get_cmd(cmd);
                if (tilte.type() == typeid(std::wstring)) {
                    text = ZW_W2UTF(std::any_cast<std::wstring>(tilte));
                }
            }
           
           /* if (text.empty()) {
                text = _text;
            }*/
           /* if (title.length() > 50) {
                title = title.substr(0, 50) + "...";
            }*/
            return text;
        }

        // Animation frames of the pi agent badge (pi_plugin::PiState), UTF-8 so
        // FillText can draw them directly. The frame counter is advanced by the
        // app (CmdApp::OnIdle, 500 ms per frame); only the loop length is fixed
        // here.
        static const char* badge_frame(int64_t state, int64_t frame)
        {
            // Working: braille spinner, U+280B .. U+280F .
            static const char* const working[] = {
                "\xE2\xA0\x8B",  // U+280B
                "\xE2\xA0\x99",  // U+2819
                "\xE2\xA0\xB9",  // U+2839
                "\xE2\xA0\xB8",  // U+2838
                "\xE2\xA0\xBC",  // U+283C
                "\xE2\xA0\xB4",  // U+2834
                "\xE2\xA0\xA6",  // U+2826
                "\xE2\xA0\xA7",  // U+2827
                "\xE2\xA0\x87",  // U+2807
                "\xE2\xA0\x8F",  // U+280F
            };
            // Tool call: gear, wrench, hammer, tools.
            static const char* const tool[] = {
                "\xE2\x9A\x99\xEF\xB8\x8F",                     // U+2699 U+FE0F
                "\xF0\x9F\x94\xA7",                             // U+1F527
                "\xF0\x9F\x94\xA8",                             // U+1F528
                "\xF0\x9F\x9B\xA0\xEF\xB8\x8F",                 // U+1F6E0 U+FE0F
            };

            if (state == 2) {
                constexpr size_t n = sizeof(working) / sizeof(working[0]);
                return working[static_cast<size_t>(frame) % n];
            }

            constexpr size_t n = sizeof(tool) / sizeof(tool[0]);
            return tool[static_cast<size_t>(frame) % n];
        }

        static color badge_color(int64_t state)
        {
            switch (state) {
            case 2: return rgba(0xC0, 0xA0, 0x40, 255);   // working: amber
            case 3: return rgba(0x60, 0xB0, 0xC0, 255);   // tool call: teal
            case 7: return rgba(0xBC, 0xCC, 0x5E, 255);   // blocked: needs attention
            case 8: return rgba(0x4A, 0xDE, 0x80, 255);   // done: green
            case 9: return rgba(0xD0, 0x50, 0x50, 255);   // error: red
            default: return rgba(0x60, 0x90, 0xD0, 255);  // input: blue
            }
        }

        // Draws the app's status badge in the close-button slot. Returns true when
        // a badge was drawn (the caller then skips the close button).
        bool draw_tab_badge(context const& ctx)
        {
            if (!_rel_view) return false;

            int64_t badge = 0;
            auto v = _rel_view->get_cmd(get_cmd_id::tab_badge);
            if (v.type() == typeid(int64_t)) {
                badge = std::any_cast<int64_t>(v);
            }
            const int64_t state = badge & 0xFF;   // low byte: pi_plugin::PiState
            const int64_t frame = badge >> 8;     // rest: animation frame

            const rect r = get_close_region(ctx);
            ctx.canvas.SetColor(badge_color(state));

            switch (state) {
            // Older plugins used 4/5/6 for input, done and error; all of them
            // land on the idle-at-the-prompt state now.
            case 1:      // input: waiting for the user
            case 4:
            case 5:
            case 6:
                ctx.canvas.DrawFontIcon(static_cast<uint32_t>(icons::input), r.move(1, 1), 13);
                return true;
            case 7:      // blocked: waiting for approval / answer
                ctx.canvas.DrawFontIcon(static_cast<uint32_t>(icons::question2), r.move(1, 1), 13);
                return true;
            case 8:      // done
                ctx.canvas.DrawFontIcon(static_cast<uint32_t>(icons::done), r.move(1, 1), 13);
                return true;
            case 9:      // error
                ctx.canvas.DrawFontIcon(static_cast<uint32_t>(icons::error2), r.move(1, 1), 13);
                return true;
            case 2:      // working
            case 3:      // tool call
                ctx.canvas.FillText(badge_frame(state, frame), r.move(1, 1),
                                    align::center | align::middle);
                return true;
            default:
                return false;   // no badge: the caller keeps the close button
            }
        }

        // Whatever occupies the trailing slot: the close button while the mouse is
        // over the tab, otherwise the app's status badge (falling back to the
        // close button for tabs that have none). A non-closable tab only ever
        // shows its badge.
        void draw_trailing_slot(context const& ctx)
        {
            // Hovering the tab: the close affordance wins.
            if (_state.hilite) {
                if (_closable) {
                    draw_close_button(ctx);
                }
                return;
            }
            // Not hovering: show the app badge; closable tabs without one keep the
            // close button so every tab stays closable at a glance.
            if (!draw_tab_badge(ctx) && _closable) {
                draw_close_button(ctx);
            }
        }

        void draw_close_button(context const& ctx)
        {
            auto state = ctx.canvas.new_state();

            rect r = get_close_region(ctx);

            if (_close_height)
            {
                ctx.canvas.SetColor(rgba(125, 126, 127, 255));
                point p = { r.right - r.width() / 2, r.top + r.height() / 2 };
                ctx.canvas.FillEllipse(p, { r.width() / 2, r.width() / 2 });
            }

            ctx.canvas.SetLineWidth(2);
            ctx.canvas.SetColor(rgba(195, 196, 197, 255));
            ctx.canvas.DrawLine({ r.left + 4, r.top + 4 }, { r.right - 4, r.bottom - 4 });
            ctx.canvas.DrawLine({ r.left + 4, r.bottom - 4 }, { r.right - 4, r.top + 4 });
        }

        // Top tabs follow the rounded tab shape; the bottom strip uses a plain
        // rectangular highlight.
        void fill_hover_highlight(context const& ctx, rect rc)
        {
            if (parent_ele()->is_bottom())
            {
                ctx.canvas.FillRoundRect(rc.inset(2, 0),2);
            }
            else
            {
                ctx.canvas.FillRoundRect(rc.inset(5, 3), 5);
            }
        }

        rect get_close_region(context const& ctx)
        {
            rect r = _region.inset(6, 6).move(-2.f, 0);
            r.left = r.right - r.height();
            return r;
        }

        bool cursor(context const &ctx, point p, cursor_tracking status, cursor_type &cursorType) override
        {
          _close_height = false;
          hilite(ctx, status != cursor_tracking::leaving);
          if (status != cursor_tracking::leaving) {
            if (_type == yoga_tab_item_type::nomal) {
              _close_height = _closable && get_close_region(ctx).includes(p);
            }
            if (_rel_view) {
              std::wstring text;
              auto tilte = _rel_view->get_cmd(get_cmd_id::tooltip);
              if (tilte.type() == typeid(std::wstring)) {
                text = std::any_cast<std::wstring>(tilte);
                if (!text.empty()) {
                  context ctxs(ctx);
                  int64_t id   = GetId();
                  auto weakPtr = GetWeakPtr();
                  TaskManager::Singleton().PostDelayUITask(500, [this, ctxs, p, text, id, weakPtr] {
                    if (weakPtr.WasInvalidated()) {
                      return;
                    }
                    if (_state.hilite) {
                      // popup_tooltip::show_tooltip(ctxs, GetId(), p.move(0.f, 10.f), ZW_W2UTF(text).c_str());
                    }
                  });
                }
              }
            }
          }
          return element::cursor(ctx, p, status, cursorType);
        }
        std::any get_cmd(get_cmd_id cmd) const
        {
            std::string  text = get_text(get_cmd_id::tooltip);
            if (get_cmd_id::tooltip == cmd) {
                return text;
            }
            return element::get_cmd(cmd);
        }

        int mouse_interact() const override { return mouse_click| mouse_no_impact_focus; }

        bool click(context const& ctx, mouse_button btn) override
        {
            if ( btn.state == mouse_button::right)
            {
              if (parent_ele()->childCount() == parent_ele()->indexOfChild(node()) + 1)
              {
                  return false;
              }

              if (!btn.down)
              {
                    int64_t menu_id = ElementUIId_DocTabFileMenu;
                    if (get_type() == yoga_tab_item_type::nomal) {
                      if (_rel_view) {
                          menu_id = std::any_cast<int64_t>(_rel_view->get_cmd(get_cmd_id::tab_menu));
                      }
                        auto menu = basic_menu::show_menu(ctx.view, menu_id, btn.pos);
                        if (menu)
                        {
                            // Route by the owning tab bar (DocTabBar/BottomTabBar), same as
                            // the close button and left click. Using the menu id here would
                            // leave app menus (ElementUIId_DocTabAppMenu) without a handler.
                            int index = parent_ele()->indexOfChild(node()) - 1;
                            int64_t tab_bar_id = parent_ele()->GetId();
                            menu->menu_item_click([this, index, tab_bar_id](event_para &ep) {
                                ep.lp           = index;
                                ep.event_src_id = tab_bar_id;
                                get_view()->notify(ep);
                            });
                        }
                    }
              }

              // Right click only opens the menu; it must not change the active tab.
              return true;
            }

            if (_type == yoga_tab_item_type::nomal) {
                if (btn.down) {
                    _close_click = _close_height;

                    if (!_close_click) {
                        event_para ep(EuiNotify_Yoga_Normal_Tab_Click, parent_ele()->GetId(), &ctx);
                        ep.lp = parent_ele()->indexOfChild(node()) - 1;
                        ctx.view.notify(ep);
                        parent_ele()->select(ep.lp);
                    }
                }
                else {
                    if (_close_click && is_close_height()) {
                        event_para ep(EuiNotify_Yoga_CloseTab, parent_ele()->GetId(), &ctx);
                        ep.lp = parent_ele()->indexOfChild(node()) - 1;
                        ctx.view.notify(ep);
                    }
                    else if (btn.indrag) {
                        parent_ele()->on_drag_end(this, ctx, btn);
                    }
                }
            }
            else if (_type == yoga_tab_item_type::add) {
                if (!btn.down) {
                    if (!parent_ele()->is_bottom())
                    {
                        basic_menu::show_menu(ctx.view, ElementUIId_DocTabAddMenu, btn.pos, false);
                    }
                    else
                    {
                        basic_menu::show_menu(ctx.view, ElementUIId_BottomTabMenu, btn.pos, false);
                    }
                   
                }
            }
            else if (_type == yoga_tab_item_type::start) {
                if (!btn.down) {
                    event_para paras(EuiNotify_Yoga_Start_Tab_Click, GetId(), &ctx);
                    ctx.view.notify(paras);
                }
            }
            return true;
        }

        void set_offset(float x, float y)
        {
            _offset.x = x;
            _offset.y = y;
        }

        bool state(bool val)
        {
            if (val != _state.value) {
                _state.value = val;
                return true;
            }
            return false;
        }
        void tracking(bool val)
        {
            if (val != _state.tracking) {
                _state.tracking = val;
            }
        }
        void hilite(context const& ctx, bool val)
        {
            if (val != _state.hilite) {
                _state.hilite = val;
                ctx.view.refresh(_region);
            }
        }
        bool select() const { return _state.value; }
        void select(bool v)
        {
            if (_state.value != v) {
                _state.value = v;
            }
        }
        bool pendding_select() const { return _state.pendding_value; }
        void pendding_select(bool v)
        {
            if (_state.pendding_value != v) {
                _state.pendding_value = v;
            }
        }
        bool get_pendding_valid() const { return _state.pendding_valid; }
        void set_pendding_valid(bool v)
        {
            if (_state.pendding_valid != v) {
                _state.pendding_valid = v;
            }
        }
        bool is_close_height() { return _close_height; }
        bool is_closable() const { return _closable; }
        void set_closable(bool val) { _closable = val; }

        yoga_tab* parent_ele()
        {
          return (yoga_tab*)get_parent();
        }

        int64_t get_rel_view_id()
        {
            if (_rel_view)
            {
                return _rel_view->GetId();
            }
            return 0;
        }
        void set_text(std::wstring val) { _text = val; }

        yoga_tab_item_type get_type() { return _type; }
        point   _offset = {};
        yoga_tab_item_type   _type = yoga_tab_item_type::none;
        element* _rel_view = nullptr;
        button_state      _state = {};
        bool _close_height       = false;
        bool _close_click        = false;
        bool _closable           = true;
        float _item_height       = 30.f;
        
        
private:
    std::wstring _text;
    };

    yoga_tab::yoga_tab(view* view_, int64_t id, bool is_bottom, float item_height)
        : _view(view_), _is_bottom(is_bottom), _item_height(item_height)
    {
        set_id(id);
        auto yp = new yoga_tab_item(yoga_tab_item_type::start, nullptr, _item_height);
        YGNodeStyleSetFlexShrink(yp->node(), 0);
        if (_is_bottom) 
        {
            yp->set_visible(false);
        }
        addChild(yp);

        yp = new yoga_tab_item(yoga_tab_item_type::add, nullptr, _item_height);
        YGNodeStyleSetFlexShrink(yp->node(), 0);
        addChild(yp);
        flexDirection(YGFlexDirectionRow).flexWrap(YGWrapNoWrap);
    }

    void yoga_tab::AddTabView(bool set_focus, element* relview, bool closable)
    {
        auto yp = new yoga_tab_item(yoga_tab_item_type::nomal, relview, _item_height);
        yp->set_closable(closable);
        YGNodeStyleSetWidth(yp->node(), yp->get_width(_view));
        YGNodeStyleSetHeight(yp->node(), _item_height);
        YGNodeStyleSetFlexShrink(yp->node(), 1);

        addChild(yp, childCount() - 1);
        if (set_focus)
        {
          inner_select(childCount() - 2);
        }
    }

    view_limits yoga_tab::limits(context const& ctx) const
    {
        float height = 53.f;
        /*if (_is_bottom)
        {
            height = 30.f;
        }*/
        return { {40, height}, {full_extent, height} };
    }

    void yoga_tab::draw(context const& ctx)
    {
        if (!_is_bottom)
        {
            rect rc = _region;
            rc.bottom -= 3;
            ctx.canvas.SetColor(rgba(65, 66, 67, 255));
            ctx.canvas.FillRect(rc);

            rc = _region;
            rc.top += 30;
            ctx.canvas.SetColor(rgba(95, 96, 97, 255));
            ctx.canvas.FillRect(rc);
        }
        /*else
        {
            rect rc = _region;
            rc.top = _region.bottom - 2.f;
            ctx.canvas.SetColor(rgba(95, 96, 97, 255));
            ctx.canvas.FillRect(rc);
        }*/
      
    }

    void yoga_tab::delete_item(int index)
    {
        if (index + 1 == _select)
        {
           _select = -1;
        }
        auto control = getChild(index + 1);
        delete control;
    }

    int yoga_tab::normal_child_count()
    {
        int count = 0;
        for (int i = 0; i < childCount(); i++)
        {
            auto child = getChild(i);
            if (child && ((yoga_tab_item*)child)->get_type() == yoga_tab_item_type::nomal && child->isVisible())
            {
                count++;
            }
        }
        return count;
    }

    void yoga_tab::inner_select(int index)
    {
        if (_select != index)
        {
            yoga_tab_item* f = get_item(_select);
            if (f != nullptr)
            {
              f->select(false);
            }
        }
        _select = index;
        yoga_tab_item* f = get_item(_select);
        if (f)
        {
            if (!f->isVisible())
            {
                f->set_visible(true);
                layout();
            }

            f->select(true);
        }
        reflesh();
    }

    yoga_tab_item* yoga_tab::get_item(int index)
    {
        if (index < 0) {
            return nullptr;
        }
        return (yoga_tab_item*)getChild(index);
    }

  void yoga_tab::select(int index) 
  {
    inner_select(index + 1);
  }

  void yoga_tab::on_drag(yoga_tab_item *src, context const &ctx, mouse_button btn)
  {
     _drag_over_item = 0;
     auto ele = hit_test(ctx, btn.pos);
     if (!ele)
     {
       set_cursor(cursor_type::drag_disable);
       refresh(ctx);
       return;
     }
     
     if (ele->get_parent() == this)
     {
       yoga_tab_item* item = (yoga_tab_item*)ele;
       
       if (item->get_type() == yoga_tab_item_type::nomal)
       {
         set_cursor(cursor_type::drag_move);
         _drag_over_item = item->GetId();
       }
       else
       {
         set_cursor(cursor_type::drag_disable);
       }
       refresh(ctx);
     }
  }

 void yoga_tab::on_drag_end(yoga_tab_item *src, context const &ctx, mouse_button btn)
  {
      int start = -1;
      int end   = -1;

      for (uint32_t i = 0; i < childCount(); i++) {
          if (getChild(i)->GetId() == _drag_over_item) {
              end = i;
              continue;
          }
          if (getChild(i)->GetId() == src->GetId()) {
              start = i;
              continue;
          }
      }
      _drag_over_item = 0;
      if (start > 0 && end > 0 && start != end) {
          event_para paras(EuiNotify_Yoga_Tab_Drag, GetId(), start - 1, end - 1);
          ctx.view.notify(paras);
      }
      set_cursor(cursor_type::arrow);
  }

  void yoga_tab::move_child(int from, int to) 
  {
      from                = from + 1;
      to = to + 1;
      moveChild(from, to);
      _select = to;
  }

  void yoga_tab::notify(const event_para &ep, event_out_para &eop)
  {
      switch (ep.event_code) {
      case update_title: {
          for (uint32_t i = 0; i < childCount(); i++) {
              auto child = (yoga_tab_item*)getChild(i);
              if (child->get_rel_view_id() == ep.event_src_id) {
                    
                    YGNodeStyleSetWidth(child->node(), child->get_width(_view));
                    _view->layout(this,false);
                    break;
              }
          }
          break;
      }
      }
  }

  int yoga_tab::get_new_select_index_when_hide(uint32_t index)
  {
      do {
          uint32_t childs = childCount();
         
          for (int i = index + 2; i < childs - 1; i++)
          {
              auto child = getChild(i);
              if (child && child->isVisible())
                  return i -1 ;
          }
          for (int i = 1; i < index; i++)
          {
              auto child = getChild(i);
              if (child && child->isVisible())
                  return i - 1;
          }
      } while (0);

      return -1;
  }

    void yoga_tab::set_item_visible(int index, bool visible)
{
    get_item(index)->set_visible(visible);
}

  bool yoga_tab::is_item_closable(int index)
  {
      auto item = get_item(index);
      return nullptr != item && item->is_closable();
  }

  // Index of the first visible tab (0-based, excluding the leading start item
  // and the trailing add item), or -1 when no tab is visible.
  int yoga_tab::first_visible_tab()
  {
      for (uint32_t i = 1; i + 1 < childCount(); i++)
      {
          auto item = (yoga_tab_item*)getChild(i);
          if (item && item->get_type() == yoga_tab_item_type::nomal && item->isVisible())
          {
              return (int)i - 1;
          }
      }
      return -1;
  }

  // bool yoga_tab::click(context const& ctx, mouse_button btn_ele)
    //{
    //    //if (btn.down) // button down
    //    //{
    //    //    composite_base::hit_info info = hit_element(ctx, btn.pos, true);
    //    //    if (info.element_ptr && info.leaf_element_ptr) {
    //    //        if (_focus != info.index) {
    //    //            new_focus(ctx, info.index, restore_previous);
    //    //        }

    //    //        if (info.element_ptr->wants_control()) {
    //    //            context ectx{ ctx, info.element_ptr, info.bounds };
    //    //            if (info.element_ptr->click(ectx, btn, new_focus_ele)) {
    //    //                if (btn.down)
    //    //                {
    //    //                    _click_tracking = info.index;
    //    //                    yoga_tab_item* b = (yoga_tab_item*)info.element_ptr;

    //    //                    if (b->get_type() == yoga_tab_item_type::start) {
    //    //                        event_para paras(EuiNotify_Yoga_Start_Tab_Click, GetId(), &ctx );
    //    //                        paras.lp = (int64_t)info.index - 1;
    //    //                        ctx.view.notify(paras);
    //    //                    }
    //    //                    else  if (b->get_type() == yoga_tab_item_type::nomal)
    //    //                    {
    //    //                        int64_t lp = b->is_close_height() ? EuiNotify_Yoga_CloseTab : EuiNotify_Yoga_Normal_Tab_Click;
    //    //                        event_para paras(lp, GetId(), &ctx);
    //    //                        paras.lp = (int64_t)info.index - 1;
    //    //                        ctx.view.notify(paras);
    //    //                    }

    //    //                    if (!b->is_close_height() && b->select())
    //    //                    {
    //    //                        if (_select != info.index && _select != -1)
    //    //                        {
    //    //                            yoga_tab_item* f = get_item(_select);
    //    //                            f->select(false);
    //    //                        }
    //    //                        _select = info.index;
    //    //                    }
    //    //                }
    //    //                new_focus_ele = this;
    //    //                return true;
    //    //            }
    //    //        }
    //    //    }
    //    //}
    //    //else if (_click_tracking != -1) // button up
    //    //{
    //    //    if (_cursor_tracking != -1 && _cursor_tracking != _select)
    //    //    {
    //    //        yoga_tab_item* b = get_item(_cursor_tracking);
    //    //        {
    //    //            if (b->get_type() == yoga_tab_item_type::nomal)
    //    //            {
    //    //                int tmp = _cursor_tracking;
    //    //                cursor_type cursorType = cursor_type::arrow;
    //    //                cancel_mouse_hover(ctx, btn.pos, cursorType);
    //    //                auto node = YGNodeGetChild(_node, _select);
    //    //                YGNodeRemoveChild(_node, node);
    //    //                YGNodeInsertChild(_node, node, tmp);
    //    //                ctx.view.Relayout(true);
    //    //                
    //    //                event_para paras(EuiNotify_Yoga_Tab_Drag, GetId(), _select - 1, tmp - 1);
    //    //                ctx.view.notify(paras);

    //    //                _select = tmp;
    //    //                b = get_item(_select);
    //    //                auto rc = b->get_region();
    //    //                if (!rc.includes(btn.pos))
    //    //                {
    //    //                    _view->set_cursor_pos(rc.top_left().move(rc.width()/2, rc.height() / 2));
    //    //                }
    //    //              
    //    //            }
    //    //        }
    //    //    }
    //    //    yoga_tab_item* b = get_item(_click_tracking);
    //    //    rect bounds = b->get_region();
    //    //    context ectx{ ctx, b, bounds };
    //    //    b->click(ectx, btn, new_focus_ele);
    //    //}
    //    //_click_tracking = -1;
    //    return true;
    //}
}
