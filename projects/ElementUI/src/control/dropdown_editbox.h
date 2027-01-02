#pragma once

namespace element_ui
{
struct dropdown_editbox_button_styler : button_styler_base {
    view_limits limits(context const &ctx) const override { return {{30, 35}, {30, 35}}; }

    void draw(context const &ctx) override
    {
        auto &cnv   = ctx.canvas;
        auto bounds = _region;

        bool value   = _state.value;
        bool enabled = _state.enabled;
        bool hilite  = _state.hilite;

        bounds = bounds.inset(3, 6);
        cnv.SetLineWidth(1.f);

        if (_state.value) {
            cnv.SetColor(colors::dark_slate_blue);
            cnv.FillRoundRect(bounds, 5.f);
        } else if (hilite) {
            cnv.SetColor(rgb(70, 70, 70));
            cnv.FillRoundRect(bounds, 3.f);
        }

        auto textc = rgba(150, 150, 150, 255);
        cnv.SetColor(textc);
        bounds = bounds.inset(4.5f, 5.0f);
        bounds = bounds.move(-1, 0);
        cnv.DrawFontIcon(icons::angle_down, bounds, 14);
    }
    int mouse_interact() const override { return mouse_click| mouse_no_impact_focus; }
};

//using dropdown_editbox_button = decltype(momentary_button(dropdown_editbox_button_styler()));

class ELEMENTUI_CLASS dropdown_editbox : public h_layout
{
public:
    dropdown_editbox(int64_t id = 0)
    {
        set_id(id);
        paddingLeft(2.0).paddingRight(1.0);
    }

    void init_view(element *parent, const std::string &placeholder)
    {
        parent->addChild(this);
        _box        = get_editbox();
        _box->set_placeholder(placeholder);
        _dropButton = get_button();
        _box->attach_control(GetId());
        _dropButton->attach_control(GetId());
        addChild(_box).addChild(_dropButton);
        YGNodeStyleSetFlexShrink(node(), 1.0f);
    }
    int64_t transform_focus() const override { return _box->GetId(); }
    virtual basic_input_box *get_editbox()
    {
       return new basic_input_box();
    }

    virtual basic_button* get_button()
    {
      return new dropdown_editbox_button_styler();
    }

    void draw(context const &ctx)
    {
        auto &cnv = ctx.canvas; // The canvas
        auto stat = cnv.new_state();
        cnv.SetColor(rgba(120, 120, 120, 128));
        cnv.SetLineWidth(1.f);
        rect rc = _region;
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

    // Utility function for relinquishing focus
    void notify(const event_para& ep, event_out_para& eop) override;

protected:
   
    void show_dropdown_menu(context const& ctx, const std::string& filter_text = "");
    void handle_editbox_key_press(const event_para& ep, event_out_para& eop);


protected:
  basic_input_box* _box = nullptr;
  basic_button* _dropButton = nullptr;
  bool _show_dropdown_onfocus = false;
};
} // namespace element_ui
