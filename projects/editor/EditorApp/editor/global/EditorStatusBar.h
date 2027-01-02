#pragma once

namespace editor_app {
    class EditorStatusBar:public element_ui::StatusBar
    {
    public:
      EditorStatusBar(view* view_);
        // Drops the items only a text editor fills (file size, language, tab width,
        // line:column, unicode, enter mode, encoding). The bar is shared by every tab, so an
        // app that owns none of them must not inherit the previous editor's values. Info and
        // the index-service item belong to the apps / ExplorerModel and are left alone.
        static void ClearTextItems();
        //overwrite element
        //view_limits limits(context const& ctx) const override;
        //void layout(context const& ctx) override;
      
        //void draw(context const& ctx) override;
        int mouse_interact() const override { return mouse_click; }
         bool click(context const& ctx, mouse_button btn) override;
        //void drag(context const& ctx, mouse_button btn) override;
        //void GetLinePointInfo(const point& pos, LinePointInfo& linePointInfo);
        //bool cursor(context const& ctx, point p, cursor_tracking  status, cursor_type& cursorType)  override;
        //void begin_focus(focus_request /*req*/)  override;
        //bool end_focus() override;
        //std::any  get_cmd(get_cmd_id cmd) const override;
        //point get_doc_range() override;
        //bool key(context const& ctx, key_info k) override;
        //bool text(context const& ctx, text_info info) override;
        //bool get_ime_input_pos(context const& ctx, point& pos) override;
    };
}