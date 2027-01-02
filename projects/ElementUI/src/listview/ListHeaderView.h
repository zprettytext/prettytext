#pragma once
#include "ListData.h"
namespace element_ui {
  class ELEMENTUI_CLASS ListHeaderView:public element
  {
  protected:
    ListData* _listData = nullptr;
    int hoverItem = -1;
    // Column boundary (right edge of `hoverBoundary`) under the cursor, -1 = none.
    int hoverBoundary = -1;
    // Column being resized by dragging its right edge (-1 = none).
    int   _resizeColumn     = -1;
    float _resizeStartX     = 0.f;
    float _resizeStartWidth = 0.f;
    // Pixel width of every column when the drag started. A drag only edits the
    // two columns on either side of the grabbed divider, so their pair keeps its
    // total width and no other divider moves.
    std::vector<float> _resizeStartWidths;
    // Index of the column whose right edge is within the grab distance of `x`.
    int   GetResizeColumn(float x) const;
  public:
    //overwrite element
    view_limits limits(context const& ctx) const override;
    void draw(context const& ctx) override;
    int mouse_interact() const override { return cycfi::elements::mouse_click; }
    //int mouse_interact() const override;
    bool click(context const& ctx, mouse_button btn) override;
    // Column resize: the pressed column edge follows the mouse.
    void drag(context const& ctx, mouse_button btn) override;
    //void layout(context const& ctx) override;
    bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType) override;
    //void begin_focus(focus_request /*req*/)  override;
    //bool end_focus() override;
    std::any  get_cmd(get_cmd_id cmd) const override;
    //bool key(context const& ctx, key_info k) override;
    //bool text(context const& ctx, text_info info) override;
    //bool get_ime_input_pos(context const& ctx, point& pos) override;


  public:
    ListHeaderView(ListData* listData);
    virtual ~ListHeaderView() {};
  };
}