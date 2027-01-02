#include "stdafx.h"

namespace element_ui
{
 namespace
 {
     // Bar height = item height + the separator lane at the bottom.
     constexpr float kBottomTabItemHeight      = 28.f;
     constexpr float kBottomTabSeparatorHeight = 0.f;
     constexpr float kBottomTabBarHeight       = kBottomTabItemHeight + kBottomTabSeparatorHeight;
 }

 bottom_tab_vew::bottom_tab_vew(view *view_)
 {
     _head   = new yoga_tab(view_, ElementUIId_BottomTabBar, true, kBottomTabItemHeight);
     _head->paddingLeft(1.f).paddingBottom(kBottomTabSeparatorHeight);
     _card_view = new card_view;
     YGNodeStyleSetFlexShrink(_card_view->node(), 2.0f);
     addChild(_head).addChild(_card_view);
     _head->set_item_visible(0,false);
     _head->height(kBottomTabBarHeight);
 }

} // namespace element_ui
