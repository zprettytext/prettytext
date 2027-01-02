#pragma once

#include "PrettyUtils/ui/theme/ThemeManager.h"

#include <elements/support/theme.hpp>

namespace editor_app {

// Converts a theme colour (byte-ordered r,g,b,a) into an elements colour.
inline cycfi::elements::color ToElemColor(pretty_theme::Color c)
{
  return cycfi::elements::rgba(pretty_theme::ColorR(c), pretty_theme::ColorG(c),
                               pretty_theme::ColorB(c), pretty_theme::ColorA(c));
}

// Pushes the resolved global style into the process-wide elements chrome theme.
// Fields the style does not define keep their library defaults.
inline void ApplyChromeTheme()
{
  using pretty_theme::ColorId;
  const pretty_theme::Style& s =
      pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);

  // elements.dll declares set_theme() but never exports it, so write through the
  // global returned by get_theme() (a non-const static inside the library).
  cycfi::elements::theme& global =
      const_cast<cycfi::elements::theme&>(cycfi::elements::get_theme());
  cycfi::elements::theme t = global;
  t.panel_color                = ToElemColor(s.Get(ColorId::ChromePanel));
  t.frame_color                = ToElemColor(s.Get(ColorId::ChromeFrame));
  t.frame_hilite_color         = ToElemColor(s.Get(ColorId::ChromeFrameHilite));
  t.indicator_color            = ToElemColor(s.Get(ColorId::ChromeIndicator));
  t.indicator_bright_color     = ToElemColor(s.Get(ColorId::ChromeIndicatorBright));
  t.indicator_hilite_color     = ToElemColor(s.Get(ColorId::ChromeIndicatorHilite));
  t.icon_color                 = ToElemColor(s.Get(ColorId::ChromeIcon));
  t.label_font_color           = ToElemColor(s.Get(ColorId::ChromeLabel));
  t.scrollbar_color            = ToElemColor(s.Get(ColorId::ChromeScrollbar));
  t.scrollbar_width            = s.metrics.scrollbarWidth;
  t.frame_corner_radius        = s.metrics.frameCornerRadius;
  t.disabled_opacity           = s.metrics.disabledOpacity;
  t.element_background_opacity = s.metrics.elementBackgroundOpacity;
  global = t;
}

}  // namespace editor_app
