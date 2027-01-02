#pragma once
#include "editor/app/search/GlobalSearchEditbox.h"
#include "ElementUI/src/listview/ListView.h"

namespace editor_app
{
class QuickOpenItem : public element_ui::ListItemBase
{
public:
    int fileNameOffset = 0;
    char _text[1];
};

class QuickOpenPlane : public cycfi::elements::composition_layer, public element_ui::ListViewClient
{
public:
    QuickOpenPlane(cycfi::elements::view *view_);
    void layout();
    ~QuickOpenPlane() { hide(); }
    void show(cycfi::elements::view& view_);
    void HidePlane();
    void SetItems(const std::vector<std::string>& items);
    void UpdateSearch(const std::string& text);

    // ListViewClient interface
    void DrawListItem(cycfi::elements::context const& ctx, int column, cycfi::elements::rect rc, const element_ui::ListItemBase* item) override;
    void OnNotify(const event_para& p, element_ui::ListItemBase* item) override;

    void OpenItem(const std::string& text);


    element* hit_test(context const& ctx, const point& p, int event_type = event_mouse) override;

private:
   GlobalSearchEditbox* _searchBox = nullptr;
   cycfi::elements::v_layout* _layout = nullptr;
   element_ui::ListData* _listData = nullptr;
   element_ui::ListView* _listView = nullptr;
   std::string _searchText;
};

} // namespace editor_app
