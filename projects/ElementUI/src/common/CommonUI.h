#pragma once

namespace element_ui
{
class ELEMENTUI_CLASS CommonUI 
{
public:
    IMPL_SINGLE_INSTANCE(CommonUI);
   /* popup_menu* GetPopContextMenu();
    popup_menu* InitPopContextMenu(int64_t menuId = 0);*/
    //void ShowInfoBox(view& view_, const point& pos, const std::string& text, int timeout_ms);
    void DeInit();
private:
   /* std::unique_ptr<popup_menu> _menu;
    std::unique_ptr<popup_infobox> _infobox;*/
};
} // namespace element_ui