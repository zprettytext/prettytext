/*=============================================================================
   Copyright (c) 2016-2023 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "stdafx.h"
#include "yoga.hpp"
#include <yoga/Yoga.h>
#if 0
namespace element_ui
{
  struct yoga_button : element {
    yoga_button(int type) : _type(type) {}
    view_limits limits(context const& ctx) const override { return { {30, 30}, {30, 30} }; }
    void draw(context const& ctx)
    {
      switch (_type) {
      case 0: ctx.canvas.SetColor(rgba(0, 123, 111, 255)); break;
      case 1: ctx.canvas.SetColor(rgba(123, 0, 111, 255)); break;
      case 2: ctx.canvas.SetColor(rgba(123, 123, 0, 255)); break;
      case 3: ctx.canvas.SetColor(rgba(0, 0, 111, 255)); break;
      case 4: ctx.canvas.SetColor(rgba(123, 0, 0, 255)); break;
      case 5: ctx.canvas.SetColor(rgba(0, 123, 0, 255)); break;
      case 6: ctx.canvas.SetColor(rgba(123, 123, 111, 255)); break;
      case 7: ctx.canvas.SetColor(rgba(0, 0, 0, 255)); break;
      default: break;
      }

      auto state = _state;
      bool value = state.value;
      bool hilite = state.hilite;
      bool enabled = state.enabled;
      if (state.hilite)
      {
        ctx.canvas.SetColor(rgba(255, 255, 255, 255));
      }
      ctx.canvas.FillRect(ctx.boundss);
    }

    bool cursor(context const& ctx, point /* p */, cursor_tracking status, cursor_type& cursorType) override
    {
      hilite(ctx, status != cursor_tracking::leaving);
      return false;
    }
    int mouse_interact() const override { return mouse_click; }

    bool click(context const& ctx, mouse_button btn)
    {
      if (!is_enabled())
        return false;

      if (btn.state != mouse_button::left || !ctx.boundss.includes(btn.pos)) {
        tracking(false);
        ctx.view.refresh(_region);
        return false;
      }

      if (btn.down) {
        tracking(true);
        on_tracking(ctx, begin_tracking);
      }
      else {
        tracking(false);
        on_tracking(ctx, end_tracking);

        ctx.view.notify({ element_click,  GetId(), true });
        ctx.view.refresh(ctx);
      }

      if (state(btn.down && ctx.boundss.includes(btn.pos)))
        ctx.view.refresh(ctx);
      return true;
    }

    rect get_bounds(context const& ctx)
    {
      rect rc = { 0.f,0.f, YGNodeLayoutGetWidth(_node), YGNodeLayoutGetHeight(_node) };
      return rc.move(_offset.x + ctx.boundss.left, _offset.y + ctx.boundss.top);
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

    point   _offset = {};
    int     _type = 0;
    YGNode* _node = nullptr;
    button_state      _state = {};
  };

  yoga::yoga()
  {
    const YGConfigRef config = YGConfigNew();
    _root = YGNodeNewWithConfig(config);
    // YGNodeStyleSetPositionType(_root, YGPositionTypeAbsolute);
    YGNodeStyleSetFlexWrap(_root, YGWrapWrap);

    for (int i = 0; i < 8; i++) {
      auto yp = new yoga_button(i);
      yp->width(80);
      yp->height(20);
      addChild(yp);
    }

    YGNodeStyleSetFlexDirection(_root, YGFlexDirectionRow);
    YGNodeCalculateLayout(_root, YGUndefined, YGUndefined, YGDirectionLTR);
  }

  view_limits yoga::limits(context const& ctx) const
  {
    return { {40, 80}, {full_extent, 200} };
  }

  void yoga::draw(context const& ctx)
  {
    point offset = { ctx.boundss.left, ctx.boundss.top };

    for_each_visible(ctx, _root, ctx.boundss, offset, [&ctx](element& e, rect const& bounds) {
      context etx{ ctx, &e, bounds };
      e.draw(etx);
      return true;
      });
  }

  void yoga::layout(context const& ctx)
  {
    YGNodeStyleSetWidth(_root, ctx.boundss.width());
    YGNodeStyleSetHeight(_root, ctx.boundss.height());
    YGNodeCalculateLayout(_root, YGUndefined, YGUndefined, YGDirectionLTR);

    point offset = { 0, 0 };
    bool want_control = false;

    for_each_element(_root, offset, [&want_control](element& e, rect const& bounds) {
      yoga_button* p = (yoga_button*)&e;
      p->set_offset(bounds.left, bounds.top);
      return false;
      });
  }

  int yoga::mouse_interact() const
  {
    point offset = { 0, 0 };
    int interaction = mouse_none;

    for_each_element(_root, offset, [&interaction](element& e, rect const& bounds) {
      auto child_interaction = e.mouse_interact();
      if ((child_interaction & mouse_click) || (child_interaction & mouse_focus))
      {
        interaction |= child_interaction;
        return true;
      }
      return false;
      });

    return interaction;
  }

  bool yoga::new_focus(context const& ctx, element* e, focus_request req)
  {
    if (nullptr != _focus) {
      if (_focus->end_focus(ctx))
        ctx.view.refresh(ctx);
      else
        return false;
    }

    // start a new focus
    _focus = e;
    if (nullptr != _focus) {
      _focus->begin_focus(ctx,req);
      ctx.view.refresh(ctx);
    }
    return true;
  }

  bool yoga::click(context const& ctx, mouse_button btn_ele)
  {
    //if (btn.down) // button down
    //{
    //  composite_base::hit_info info = hit_element(ctx, btn.pos, true);
      if (info.element_ptr && info.leaf_element_ptr) {
        bool leaf_wants_focus = (info.leaf_element_ptr->mouse_interact() & mouse_focus);
        bool switched_focus = true;
        if (_focus != info.element_ptr) {
          auto focus = leaf_wants_focus ? info.element_ptr : nullptr;
          switched_focus = new_focus(ctx, focus, restore_previous);
        }

        if (switched_focus) {
          if (info.element_ptr->mouse_interact() & mouse_click) {
            context ectx{ ctx, info.element_ptr, info.bounds };
            if (info.element_ptr->click(ectx, btn, new_focus_ele)) {
              if (btn.down)
                _click_tracking = info.element_ptr;
             
              return true;
            }
          }
    //    }
    //  }
    //  new_focus_ele = this;
    //}
    //else if (_click_tracking != nullptr) // button up
    //{
    //  yoga_button* b = (yoga_button*)_click_tracking;
    //  rect bounds = b->get_bounds(ctx);
    //  context ectx{ ctx, _click_tracking, bounds };
    //  if (_click_tracking->click(ectx, btn, new_focus_ele)) {
    //    _click_tracking = nullptr;
    //    return true;
    //  }
    //}
    //_click_tracking = nullptr;
    return false;
  }

  void yoga::for_each_visible(context const& ctx, YGNode* node, const rect limit_regin, point offset,
    for_each_callback f) const
  {
    rect rc;
    yoga_button* myData = (yoga_button*)YGNodeGetContext(node);

    rc.left = offset.x + YGNodeLayoutGetLeft(node);
    rc.top = offset.y + YGNodeLayoutGetTop(node);
    offset.x = rc.left;
    offset.y = rc.top;

    rc.right = rc.left + YGNodeLayoutGetWidth(node);
    rc.bottom = rc.top + YGNodeLayoutGetHeight(node);

    if (!intersects(ctx.boundss, rc)) {
      return;
    }

    if (nullptr != myData && f(*myData, rc))
    {
      return;
    }

    for (int i = 0; i < YGNodeGetChildCount(node); i++) {
      for_each_visible(ctx, YGNodeGetChild(node, i), limit_regin, offset, f);
    }
  }

  void yoga::for_each_element(YGNode* node, point offset, for_each_callback f) const
  {
    rect rc;
    yoga_button* myData = (yoga_button*)YGNodeGetContext(node);

    rc.left = offset.x + YGNodeLayoutGetLeft(node);
    rc.top = offset.y + YGNodeLayoutGetTop(node);
    offset.x = rc.left;
    offset.y = rc.top;

    rc.right = rc.left + YGNodeLayoutGetWidth(node);
    rc.bottom = rc.top + YGNodeLayoutGetHeight(node);

    if (nullptr != myData && f(*myData, rc)) {
      return;
    }

    for (int i = 0; i < YGNodeGetChildCount(node); i++) {
      for_each_element(YGNodeGetChild(node, i), offset, f);
    }
  }

  /*composite_base::hit_info yoga::hit_element(context const& ctx, point p, bool control) const
  {
    point offset = { ctx.boundss.left, ctx.boundss.top };
    composite_base::hit_info info = composite_base::hit_info{ {}, {}, rect{}, -1 };
    for_each_visible(ctx, _root, ctx.boundss, offset,
      [&](element& e, rect const& bounds) {
        if (1) {
          if (bounds.includes(p)) {
            context ectx{ ctx, &e, bounds };
            if (auto leaf = e.hit_test(ectx, p)) {
              info = composite_base::hit_info{ &e, leaf, bounds, -1 };
              return true;
            }
          }
        }
        return false;
      });
    return info;
  }*/

  void yoga::drag(context const& ctx, mouse_button btn)
  {
    if (_click_tracking != nullptr) {
      point offset = { ctx.boundss.left, ctx.boundss.top };
      yoga_button* my = (yoga_button*)_click_tracking;

      for_each_visible(ctx, _root, ctx.boundss, offset, [&ctx](element& e, rect const& bounds) {
        context etx{ ctx, &e, bounds };
        e.draw(etx);
        return true;
        });

      rect bounds = my->get_bounds(ctx);
      context ectx{ ctx, my, bounds };
      my->drag(ectx, btn);
    }
  }
}
#endif