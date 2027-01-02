#pragma once
#include "EditorApp/editor/draw/ChromeTheme.h"
namespace editor_app {
struct search_option_button : check_box_styler
{   
    using check_box_styler::check_box_styler;
    view_limits limits(context const& ctx) const override { return { {25, 25}, {25, 25} }; }
    void draw(context const& ctx) override
    {
        auto &canvas_      = ctx.canvas;
        auto canvas_state  = canvas_.new_state();
        auto const &style_ = pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);
      
       
        auto value    = _state.value;
        auto hilite   = _state.hilite;
        auto tracking = _state.tracking;
       
        color icon_c = (value || tracking)
                           ? ((hilite) ? ToElemColor(style_.Get(pretty_theme::ColorId::ChromeIndicatorHilite))
                                       : ToElemColor(style_.Get(pretty_theme::ColorId::ChromeIndicatorBright)))
                           : colors::black.opacity(style_.metrics.elementBackgroundOpacity);

        bool select = value;
        if (tracking) {
            icon_c = icon_c.level(0.6);
            if (_state.pendding_valid) {
                select = _state.pendding_value;
            }
        }
        rect textrc = _region;
        if (select) {
            rect rc = _region.inset(2.0,3.5);
            canvas_.SetColor(ToElemColor(style_.Get(pretty_theme::ColorId::ChromeFrameHilite)).level(0.6));
            canvas_.FillRoundRect(rc, 2);
        }

        auto text_c = ToElemColor(style_.Get(pretty_theme::ColorId::ChromeLabel));
        canvas_.SetColor(text_c);
        canvas_.FillText(_text.c_str(), textrc, align::center | align::middle);
    }
};



struct SearchEditbox_button_styler : button_styler_base {
    view_limits limits(context const &ctx) const override { return {{30, 35}, {30, 35}}; }

    void draw(context const &ctx) override
    {
        auto &cnv   = ctx.canvas;
    

        bool value   = _state.value;
        bool enabled = _state.enabled;
        bool hilite  = _state.hilite;

     
        cnv.SetLineWidth(1.f);

        if (hilite) {
            cnv.SetColor(rgb(70, 70, 70));
            cnv.FillRoundRect(_region.inset(3, 3), 3.f);
        }

        auto textc = rgba(150, 150, 150, 255);
        cnv.SetColor(textc);
        cnv.DrawFontIcon(icons::magnifying_glass, _region.inset(3, 3), 14);
    }
    int mouse_interact() const override { return mouse_click| mouse_no_impact_focus; }
};

class search_editbox : public basic_input_box
{
public:
    view_limits limits(context const &ctx) const override
    {
        return {{30, 30}, {600, 30}};
    }

    // Selects the whole term so a new one can be typed over it. The selection
    // highlight is resolved from the text state while drawing, so no renderer
    // or caret update is needed here.
    void select_all_text()
    {
        if (0 == _text.getLength())
        {
            return;
        }
        _text.selectAll();
    }
};



// Arrow that opens the search text history, the same list the editbox shows on
// the Down key.
struct search_history_button : button_styler_base
{
    view_limits limits(context const& ctx) const override { return { {20, 25}, {20, 25} }; }

    void draw(context const& ctx) override
    {
        auto &canvas_      = ctx.canvas;
        auto const &style_ = pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);

        if (_state.hilite || _state.value) {
            canvas_.SetColor(ToElemColor(style_.Get(pretty_theme::ColorId::ChromeFrameHilite)).level(0.6));
            canvas_.FillRoundRect(_region.inset(2, 3.5), 2);
        }

        canvas_.SetColor(ToElemColor(style_.Get(pretty_theme::ColorId::ChromeLabel)));
        canvas_.DrawFontIcon(icons::angle_down, _region.inset(4, 6), 12);
    }

    int mouse_interact() const override { return mouse_click | mouse_no_impact_focus; }
};

class search_button : public element_ui::dropdown_editbox_button_styler
{
public:
    void draw(context const &ctx) override
    {
        auto &cnv   = ctx.canvas;
        auto bounds = _region;

        bool value   = _state.value;
        bool enabled = _state.enabled;
        bool hilite  = _state.hilite;

        bounds = bounds.inset(3, 3);
        cnv.SetLineWidth(1.f);

        if (_state.value) {
            cnv.SetColor(colors::dark_slate_blue);
            cnv.FillRoundRect(_region, 5.f);
        }
        else if (hilite) {
            cnv.SetColor(rgb(70, 70, 70));
            cnv.FillRoundRect(_region, 3.f);
        }

        auto textc = rgba(150, 150, 150, 255);
        cnv.SetColor(textc);
        bounds = bounds.inset(4.5f, 5.0f);
        bounds = bounds.move(-1, 0);
        cnv.DrawFontIcon(icons::magnifying_glass, bounds, 14);
    }
};


class SearchEditbox : public h_layout
{
public:
    SearchEditbox()
    {
        set_id(EditorAppControlId_ViewSearch);
        paddingLeft(2.0).paddingRight(1.0);
    }

    void init_view(element *parent, bool isAb, bool isWb)
    {
        parent->addChild(this);
        _box = new search_editbox();
        _dropButton = new SearchEditbox_button_styler();
        _box->attach_control(GetId());
        _dropButton->attach_control(GetId());
        // Sits between the text and the option toggles, next to the magnifier.
        _historyButton = new search_history_button();
        _historyButton->set_id(EditorAppControlId_ViewSearchHistory);
        _historyButton->attach_control(GetId());
        auto op1  = new search_option_button("Aa");
        op1->set_id(EditorAppControlId_ViewSearchCase);
        op1->set_cmd(set_cmd_id::value, isAb);
        auto op2  = new search_option_button("WB");
        op2->set_cmd(set_cmd_id::value, isWb);
        op2->set_id(EditorAppControlId_ViewSearchWordBold);

        addChild(_box).addChild(_historyButton).addChild(op1).addChild(op2).addChild(_dropButton);
        YGNodeStyleSetFlexShrink(node(), 1.0f);
        alignItems(YGAlignCenter);
    }

    void draw(context const &ctx)
    {
        auto &cnv = ctx.canvas; // The canvas
        cnv.SetColor(rgba(120, 120, 120, 128));
        cnv.SetLineWidth(1.f);
        rect rc = _region;
        // Same vertical inset as element_ui::dropdown_editbox, so this frame and
        // the replace row's frame end up the same height.
        rc      = rc.inset(1.f, 4.f);
        cnv.DrawRoundRect(rc, 3.0f);
    }
    void set_region(const rect& val) override
    {
      element::set_region(val);
    }
   
    // Control
    void set_cmd(set_cmd_id cmd, std::any data) override;
    std::any get_cmd(get_cmd_id cmd) const override;

    // Selects the current term so the user can type over it right away.
    void SelectAllText();

    // Utility function for relinquishing focus
    void notify(const event_para& ep, event_out_para& eop) override;
    int64_t transform_focus() const override { return _box->GetId(); }
protected:
    void show_dropdown_menu(context const& ctx, const std::string& filter_text = "");
    // Drives the history dropdown with the keyboard. Returns true when the key
    // was consumed and must not reach the app level handlers.
    bool handle_editbox_key_press(const event_para& ep, event_out_para& eop);
    // The dropdown currently on screen, found through its control id so a list
    // closed elsewhere never leaves a stale pointer.
    basic_menu* find_dropdown_menu(context const& ctx);
    // Index of the highlighted entry, -1 when nothing is highlighted.
    int  dropdown_index(basic_menu* menu);
    // Highlights the entry at index, clamped to the available items.
    void highlight_dropdown_item(context const& ctx, basic_menu* menu, int index);

protected:
  basic_input_box* _box = nullptr;
  basic_button* _dropButton = nullptr;
  basic_button* _historyButton = nullptr;
};

class replace_button : public button_styler_base
{
public:
    replace_button(const std::string &text, int64_t id)
    {
        _text = text;
        set_id(id);
    }

    view_limits limits(context const &ctx) const override { return { {30, 30}, {30, 30} }; }

    void draw(context const &ctx) override
    {
        auto &canvas_     = ctx.canvas;
        auto canvas_state = canvas_.new_state();
        auto const &style_ = pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);

        bool value   = _state.value;
        bool hilite  = _state.hilite;
        bool enabled = _state.enabled;

        if (hilite || value) {
            canvas_.SetColor(ToElemColor(style_.Get(pretty_theme::ColorId::ChromeFrameHilite)).level(0.6));
            canvas_.FillRoundRect(_region.inset(2, 3), 3.f);
        }

        canvas_.SetColor(ToElemColor(style_.Get(pretty_theme::ColorId::ChromeLabel)).level(enabled ? 1.f : 0.5f));
        //canvas_.FillText(_text.c_str(), _region, align::center | align::middle);
        if (EditorAppControlId_ViewReplaceButton == GetId())
        {
            canvas_.DrawFontIcon(icons::replace, _region, 14);
        }
        else
        {
            canvas_.DrawFontIcon(icons::replace_all, _region, 14);
        }
        
    }

    int mouse_interact() const override { return mouse_click | mouse_no_impact_focus; }

private:
    std::string _text;
};

class replace_editbox : public basic_input_box
{
public:
    view_limits limits(context const &ctx) const override { return {{30, 30}, {600, 30}}; }
   

};


class ReplaceView : public h_layout
{
public:
    ReplaceView()
    {
        paddingLeft(2.0).paddingRight(1.0);
    }



    void init_view(element *parent, const std::string &replaceLabel, const std::string &replaceAllLabel)
    {
        parent->addChild(this);
        //parent->paddingLeft(28.f);
       
        auto cc = new element_ui::dropdown_editbox(EditorAppControlId_ViewReplace);
        cc->init_view(this, PR_STR(PR_STR_CMD_REPLACE_TEXT));
        _box = cc->get_editbox();
        _box->attach_control(GetId());

        _replaceButton    = new replace_button(replaceLabel, EditorAppControlId_ViewReplaceButton);
        _replaceButton->set_cmd(set_cmd_id::tooltip, std::string(replaceLabel));
        _replaceAllButton = new replace_button(replaceAllLabel, EditorAppControlId_ViewReplaceAllButton);
        _replaceAllButton->set_cmd(set_cmd_id::tooltip, std::string(replaceAllLabel));
        _replaceAllButton->marginRight(30.f);
        addChild(_replaceButton).addChild(_replaceAllButton);
        YGNodeStyleSetFlexShrink(node(), 1.0f);
    }

    void notify(const event_para &ep, event_out_para &eop) override
    {
        if (ep.event_src_id == GetId()) {
            return;
        }

        event_para ep1(ep);
        event_out_para o;
        if (element_click == ep.event_code
            && (ep.event_src_id == _replaceButton->GetId()
                || ep.event_src_id == _replaceAllButton->GetId())) {
            // Keep the button's own id so the handlers registered for
            // EditorAppControlId_ViewReplaceButton / ... fire.
            ep1.dest_control_id = 0;
            ep.ctx->view.notify(ep1, o);
            return;
        }

        if (key_press == ep.event_code
            && (ep.lp == (int64_t)cycfi::elements::key_code::enter
                || ep.lp == (int64_t)cycfi::elements::key_code::kp_enter)) {
            ep1.dest_control_id = 0;
            ep1.event_src_id = GetId();
            ep.ctx->view.notify(ep1, o);
            return;
        }
    }

private:
    basic_input_box *_box            = nullptr;
    replace_button  *_replaceButton  = nullptr;
    replace_button  *_replaceAllButton = nullptr;
};
} // namespace editor_app
