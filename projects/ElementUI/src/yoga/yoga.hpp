#pragma once

#include <elements/element/element.hpp>
#include <elements/element/text.hpp>
#include <elements/support/theme.hpp>
#include <elements/support/receiver.hpp>
#include <elements/support/font.hpp>
#include <PrettyUtils/PrettyUtils.h>
#include <yoga/YGNode.h>

namespace element_ui 
{
   struct NodeData {
   public:
     NodeData(color c):node_c(c) {}
     color node_c;
   };

   struct ELEMENTUI_CLASS yoga : element
   {
   public:
      using for_each_callback = std::function<bool(element &e, rect const &r)>;
      yoga();
      view_limits             limits(context const& ctx) const override;
      void draw(context const &ctx) override;
      //void                    layout(context const& ctx) override;

      int mouse_interact() const override;
     
      bool click(context const &ctx, mouse_button btn) override;

	  void for_each_visible(context const &ctx, YGNode *node, const rect limit_regin,point offset,
        for_each_callback f) const;

	 void for_each_element(YGNode *node, point offset, for_each_callback f) const;
  	  /* composite_base::hit_info hit_element(context const &ctx, point p, bool control) const;*/
	  void  drag(context const& ctx, mouse_button btn) override;
     bool new_focus(context const &ctx, element* e, focus_request req);
    private:
      YGNode*                 _root = nullptr;
      element*                _focus =nullptr;
      int                     _saved_focus = -1;
      element*                _click_tracking = nullptr;
      element*                _cursor_tracking = nullptr;
   };
}

