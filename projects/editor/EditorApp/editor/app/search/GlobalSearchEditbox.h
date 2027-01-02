#pragma once
namespace editor_app {


struct GlobalSearchEditbox_button_styler : button_styler_base {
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

class global_search_editbox : public basic_input_box
{
public:
    view_limits limits(context const &ctx) const override
    {
        return {{30, 30}, {600, 30}};
    }
};

class GlobalSearchEditbox : public h_layout
{
public:
    GlobalSearchEditbox()
    {
        set_id(EditorAppControlId_GlobalSearch);
        paddingLeft(2.0).paddingRight(1.0);
    }

    void init_view(element *parent, bool isAb, bool isWb)
    {
        parent->addChild(this);
        _box = get_editbox();
        _dropButton = get_button();
        _box->attach_control(GetId());
        _dropButton->attach_control(GetId());
      
        addChild(_box);
        YGNodeStyleSetFlexShrink(node(), 1.0f);
        alignItems(YGAlignCenter);
    }

    virtual basic_input_box *get_editbox()
    {
       return new global_search_editbox();
    }

    virtual basic_button* get_button()
    {
      return new GlobalSearchEditbox_button_styler();
    }

    void draw(context const &ctx)
    {
        auto &cnv = ctx.canvas; // The canvas
        auto stat = cnv.new_state();
        cnv.SetColor(rgba(120, 120, 120, 128));
        cnv.SetLineWidth(1.f);
        rect rc = _region;
        rc      = rc.inset(1.f, 1.f);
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
    int64_t transform_focus() const override { return _box->GetId(); }
protected:
    void show_dropdown_menu(context const& ctx, const std::string& filter_text = "");
    void handle_editbox_key_press(const event_para& ep, event_out_para& eop);

protected:
  basic_input_box* _box = nullptr;
  basic_button* _dropButton = nullptr;
  bool _show_dropdown_onfocus = true;
};
} // namespace element_ui
