#pragma once

#include <elements/element/element.hpp>
#include <elements/element/text.hpp>
#include <elements/support/theme.hpp>
#include <elements/support/receiver.hpp>
#include <elements/support/font.hpp>

namespace element_ui
{
  struct yoga_tab_item;
  struct ELEMENTUI_CLASS yoga_tab : element
  {
  public:
    using for_each_callback = std::function<bool(element& e, rect const& r, int index)>;
    yoga_tab(view* view_, int64_t id, bool is_bottom = false, float item_height = 30.f);
    void AddTabView(bool set_focus, element* relview, bool closable = true);
    view_limits             limits(context const& ctx) const override;
    void draw(context const& ctx) override;

    void delete_item(int index);
    int normal_child_count();
    yoga_tab_item* get_item(int index);
    void select(int index);
    int get_select() { return _select; }
    int first_visible_tab();

    void on_drag(yoga_tab_item *src, context const &ctx, mouse_button btn);
    void on_drag_end(yoga_tab_item *src, context const &ctx, mouse_button btn);
    int64_t drag_over_item() const { return _drag_over_item; }
    void move_child(int from, int to);

    void notify(const event_para& ep, event_out_para& eop) override;
    void set_item_visible(int index, bool visible);
    bool is_item_closable(int index);
    int  get_new_select_index_when_hide(uint32_t index);
    bool is_bottom() const { return _is_bottom; }
  private:
    void inner_select(int index);
    inline int get_new_index(int size, int delete_index, int index);
  private:
    view* _view = nullptr;
    int   _select = -1;
    int64_t _drag_over_item = 0;
    bool _is_bottom         = false;
    float _item_height      = 30.f;
  };
}

