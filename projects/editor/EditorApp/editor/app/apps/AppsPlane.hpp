#pragma once
#include <elements/element/composition_layer.h>
#include <elements/support/pixmap.hpp>

class AppsPlane : public composition_layer
{
public:
    AppsPlane(view *view_);
    ~AppsPlane(){ HidePlane();}
    void show(view& view_, const point& pos);
    void HidePlane();
    void draw(context const &ctx) override;
    int mouse_interact() const override;
    element* hit_test(context const& ctx, const point& p, int event_type = event_mouse) override;

    void AddItem(const std::string& name, const std::string& xpath);

private:
   h_layout* _layout = nullptr;
};

class PlaneItem : public element
{
public:
    PlaneItem(const std::string& text, const std::string& xpath)
        : _menu_text(text), _xpath(xpath) {}
    void draw(context const &ctx) override;
    bool click(context const &ctx, mouse_button btn) override;
    bool cursor(context const &ctx, point p, cursor_tracking status, cursor_type &cursorType) override;
    int mouse_interact() const override { return mouse_click | mouse_no_impact_focus; }
    virtual view_limits limits(context const &ctx) const { return {{100, 80}, {100, 80}}; }

private:
    std::string _menu_text;
    std::string _xpath;
    bool _selected          = false;
    bool _highlight         = false;
};
