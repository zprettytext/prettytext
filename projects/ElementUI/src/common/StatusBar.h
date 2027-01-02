#pragma once
namespace element_ui {
    typedef struct _tagStatusBarItem {
        float         width = 0.0;
        std::string   displayText;
        bool          isPercent = false;
        bool          processClick = false;
        // Text alignment inside the slot (cycfi::elements::align).
        int           textAlign = align::middle | align::left | align::shorter;
    } StatusBarItem;

    typedef struct _tagStatusBarItemPos {
        float         computerStart = 0.0;
        float         computerWidth = 0.0;
    } StatusBarItemPos;

    class ELEMENTUI_CLASS StatusBar:public element
    {
    protected:
        std::vector<StatusBarItem>      _items;
        std::vector<StatusBarItemPos>   _itemPosInfo;
        view* _view = nullptr;
    public:
        static StatusBar* Create(view* view_);
        static void Set(StatusBar* bar);
        static StatusBar* Get();
        static void CheckUpdateItemDisplayText(int index, const std::string& displayText);

        void AddItem(const StatusBarItem& it);
        void UpdateItemDisplayText(int index, const std::string& displayText);
        // Empties the slots [firstIndex, lastIndex] (both inclusive). The bar does not know
        // who fills the slots, so the owner decides the range.
        void ClearItemDisplayTexts(int firstIndex, int lastIndex);
        // Recomputes _itemPosInfo; empty slots reserve no width.
        void RecalcItemPositions();
        //overwrite element
        view_limits limits(context const& ctx) const override;
        void set_region(const rect& val) override;
      
        void draw(context const& ctx) override;
        //int mouse_interact() const override;
        bool click(context const& ctx, mouse_button btn) override;
        //void drag(context const& ctx, mouse_button btn) override;
        //void GetLinePointInfo(const point& pos, LinePointInfo& linePointInfo);
        bool cursor(context const& ctx, point p, cursor_tracking  status, cursor_type& cursorType)  override;
        int get_hit_item(const point& pt);
        //void begin_focus(focus_request /*req*/)  override;
        //bool end_focus() override;
        std::any  get_cmd(get_cmd_id cmd) const override;
        //point get_doc_range() override;
        //bool key(context const& ctx, key_info k) override;
        //bool text(context const& ctx, text_info info) override;
        //bool get_ime_input_pos(context const& ctx, point& pos) override;
    public:
        StatusBar(view* view_):_view(view_) {}
        virtual ~StatusBar() {};
    };
}