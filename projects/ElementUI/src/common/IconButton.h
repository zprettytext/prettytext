#pragma once
#include <functional>

namespace element_ui {

// Account icon button. Local id avoids touching the external elements enum.
constexpr int64_t common_control_account = common_control_report_issue + 1;

// Signed-in state for the account button's badge. The shell installs a provider at startup and
// the button asks it while drawing, so the badge is never stale and the toolbar keeps no copy
// of the state. (ElementUI stays free of any dependency on the sync store.)
//
// The state lives in ElementUI.dll on purpose: a function-local static behind an inline
// function in this header is emitted once per module, so the executable would set a copy of it
// that the button - drawn by code in the DLL - never reads.
ELEMENTUI_CLASS void SetAccountSignedInProvider(std::function<bool()> provider);
ELEMENTUI_CLASS bool AccountSignedIn();

// Hover text for the account button. The shell supplies the signed-in identity; an empty
// result falls back to the tooltip installed at creation time.
ELEMENTUI_CLASS void SetAccountTooltipProvider(std::function<std::string()> provider);
ELEMENTUI_CLASS std::string AccountTooltipText();

template <typename Base>
struct IconButton : public Base {
  int mouse_interact() const override { return Base::mouse_interact() & ~cycfi::elements::mouse_focus; }
  IconButton(int64_t id)  
  {
      this->set_id(id);
  }
  std::any get_cmd(get_cmd_id cmd) const override
  {
    if (this->GetId() == common_control_account && cmd == get_cmd_id::tooltip) {
      const auto text = AccountTooltipText();
      if (!text.empty()) return text;
    }
    return Base::get_cmd(cmd);
  }
  view_limits limits(context const& ctx) const override
  {
    return { {30, 35}, {30, 35} };
  }
  void draw(context const& ctx) override
  {
    auto& cnv = ctx.canvas;
    auto bounds = this->_region;

    bool value = this->_state.value;
    bool hilite = this->_state.hilite;
    bool enabled = this->_state.enabled;
   

    bounds = bounds.inset(1, 4);
    cnv.SetLineWidth(1.f);
   
    /*if (state.value) {
      cnv.SetColor(colors::dark_slate_blue);
      cnv.FillRoundRect(bounds,3.f);
    }
    else */ if (hilite) {
      cnv.SetColor(rgb(70, 70, 70));
      cnv.FillRoundRect(bounds, 3.f);
    }

    auto textc = rgba(192, 192, 192, 255);
    cnv.SetColor(textc);
    bounds = bounds.inset(6.5f, 7.0f);
    if (this->GetId() == common_control_left_layout) {
      cnv.DrawRect(bounds);
      rect rc = { bounds.left, bounds.top,bounds.left + 5, bounds.bottom };
      if (this->_state.value)
      {
         cnv.FillRect(rc);
      }
      else
      {
        cnv.DrawRect(rc);
      }
     
    }
    if (this->GetId() == common_control_right_layout) {
        /*cnv.DrawRect(bounds);
        rect rc = {bounds.left + bounds.width() - 5, bounds.top, bounds.right, bounds.bottom};
        if (this->_state.value) {
            cnv.FillRect(rc);
        }
        else {
            cnv.DrawRect(rc);
        }*/
        cnv.DrawFontIcon(icons::ai2, bounds, 16);
    }
    else if (this->GetId() == common_control_bottom_layout) {
      cnv.DrawRect(bounds);
      rect rc = { bounds.left, bounds.bottom - 5,bounds.right, bounds.bottom };
      if (this->_state.value)
      {
        cnv.FillRect(rc);
      }
      else
      {
        cnv.DrawRect(rc);
      }
    }
     else if (this->GetId() == common_control_report_issue) {
       cnv.DrawFontIcon(icons::bug, bounds, 16);
     }
    else if (this->GetId() == common_control_account) {
      cnv.DrawFontIcon(icons::user1, bounds, 15);
      // Badge on the icon's bottom-right corner: green check when signed in, red cross
      // otherwise. Drawn over the glyph so no icon swap is needed; sizes follow the icon box.
      const float r     = 4.4f;
      const point badge{ bounds.right - r + 0.4f, bounds.bottom - r + 0.4f };
      cnv.SetLineWidth(1.55f);
      if (AccountSignedIn()) {
        cnv.SetColor(rgba(76, 175, 80, 255));
        cnv.FillEllipse(badge, { r, r });
        cnv.SetColor(rgba(255, 255, 255, 255));
        cnv.DrawLine({ badge.x - 2.1f, badge.y + 0.13f }, { badge.x - 0.52f, badge.y + 1.7f });
        cnv.DrawLine({ badge.x - 0.52f, badge.y + 1.7f }, { badge.x + 2.2f, badge.y - 1.7f });
      } else {
        cnv.SetColor(rgba(220, 53, 69, 255));
        cnv.FillEllipse(badge, { r, r });
        cnv.SetColor(rgba(255, 255, 255, 255));
        cnv.DrawLine({ badge.x - 1.9f, badge.y - 1.9f }, { badge.x + 1.9f, badge.y + 1.9f });
        cnv.DrawLine({ badge.x + 1.9f, badge.y - 1.9f }, { badge.x - 1.9f, badge.y + 1.9f });
      }
      cnv.SetLineWidth(1.f);
    }
    else if (this->GetId() == common_control_search_prev) {
      cnv.DrawFontIcon(icons::angle_left,bounds,14);
    }
    else if (this->GetId() == common_control_search_next) {
      cnv.DrawFontIcon(icons::angle_right, bounds, 14);
    }
    else if (this->GetId() == common_control_show_replace) {
      cnv.DrawFontIcon(icons::angle_down, bounds, 14);
    }
    else if (this->GetId() == common_control_close_view_saerch) {
        cnv.DrawFontIcon(icons::close, bounds, 14);
    }
  }
}; 

inline auto new_tibutton(int64_t id)
{
  return  new IconButton<button_styler_base>(id);
}

inline auto new_tagger_tibutton(int64_t id)
{
  return new IconButton<basic_toggle_button<basic_button>>(id);//new basic_toggle_button<proxy<IconButton, basic_button>>(new IconButton(type));
}
}
