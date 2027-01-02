#pragma once
namespace element_ui
{
struct tab_view_item : radio_button_styler {
    tab_view_item(uint32_t sideBarType) : radio_button_styler(""), _sideBarType(sideBarType) 
    {}

    tab_view_item(const std::string &text) : radio_button_styler(text)
    {

    }
    view_limits limits(context const &ctx) const override 
    { 
        if (_sideBarType != EuiTabNotify_Start)
        {
            return { {25.f, 45.f}, {25.f, 45.f} };
        }
        else
        {
            std::string text = std::any_cast<std::string>(get_cmd(get_cmd_id::get_text));
            auto  size = ctx.canvas.MeasureText(_text.c_str());
            return { {size.size.x, 30.f}, {size.size.x + 20.f, 30.f} };
        }
        
    }

    void draw(context const &ctx) override
    {
        auto &cnv   = ctx.canvas;
        auto bounds = _region;

        bool value   = _state.value;
        bool hilite  = _state.hilite;

        bounds = bounds.inset(1, 4);
        cnv.SetLineWidth(1.f);

        if (_state.value) {
            auto rc  = _region;
            rc.top = rc.bottom - 3.f;
            cnv.SetColor(rgb(0x33, 0x76, 0xcd));
            cnv.FillRect(rc);
        }

        cnv.SetColor(colors::white);
        if (_sideBarType != EuiTabNotify_Start)
        {
            switch (_sideBarType) {
            case EuiTabNotify_FileDirTree: cnv.DrawFontIcon(icons::right, bounds, 20); break;
            case EuiTabNotify_FileSearch: cnv.DrawFontIcon(icons::magnifying_glass, bounds, 20); break;
            default: break;
            }
        }
        else
        {
            std::string text = std::any_cast<std::string>(get_cmd(get_cmd_id::get_text));
            cnv.FillText(text, bounds, align::middle | align::center);
        }
    }

private:
    uint32_t _sideBarType = EuiTabNotify_Start;
};

template <typename T>
class tab_view_base:public T
{
public:
    void add_item(const element_ptr head_item, const element_ptr tab_item)
    {
        head_item->set_cmd(set_cmd_id::attach_control_id, this->GetId());
        _heads->addChild(head_item);
        auto exe = _tables->add_tab();
        exe->addChild(tab_item);
    }

    void select(int index)
    {
      _tables->select(index);
      for (size_t i = 0; i < _tables->childCount(); i++) {
        ((element_ptr)_heads->getChild(i))->set_cmd(set_cmd_id::value, i == index);
      }
    }

    void notify(const event_para& ep, event_out_para& eop) override
    {
        if (ep.event_code == element_select)
        {
            _tables->select((uint32_t)ep.lp);
        }
    }

protected:
    element*         _heads  = nullptr;
    card_view*       _tables = nullptr;
};

class tab_view_top : public tab_view_base<v_layout>
{
public:
  tab_view_top()
  {
    _heads = new h_layout;
    _tables = new card_view;
    YGNodeStyleSetFlexShrink(_tables->node(), 1.0f);
    addChild(_heads).addChild(_tables);
  }
  void set_header_id(int64_t id)
  { 
      _heads->set_id(id);
  }
};

class tab_view_left : public tab_view_base<h_layout>
{
public:
    tab_view_left()
    {
      _heads  = new v_layout;
      _tables = new card_view;
      YGNodeStyleSetFlexShrink(_tables->node(), 1.0f);
      addChild(_heads).addChild(_tables);
    }
};
} // namespace element_ui