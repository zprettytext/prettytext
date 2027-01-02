#include "stdafx.h"
#include "AppsPlane.hpp"
#include "EditorApp/editor/app/apps/AppsApp.h"


AppsPlane::AppsPlane(view *view_) : composition_layer(view_, true, false)
{
    _layout = new h_layout;
    _layout->flexWrap(YGWrapWrap);
    corner_radius(8.f);
    paddingLeft(20.f);
    paddingTop(8.f);
    paddingBottom(8.f);
    addChild(_layout);
}

void AppsPlane::AddItem(const std::string& name, const std::string& xpath   )
{
    _layout->addChild(new PlaneItem(name, xpath));
}

void AppsPlane::show(view &view_, const point &pos)
{
    view_.push_layer(this);
    point sizex = {328.f,256.f};
    rect dialog_rc = rect(pos.x, pos.y, pos.x + sizex.x, pos.y + sizex.y);
    set_offset(dialog_rc.top_left());
    view_.layout(this, nullptr, dialog_rc);
    set_cursor(cursor_type::arrow);
}

void AppsPlane::HidePlane()
{
    auto view_ = get_view();
    view_->remove(this);
    view_->refresh();
}

void AppsPlane::draw(context const &ctx)
{
    auto region = _region;
    region.left += 12.f;  // Make space for the arrow
    ctx.canvas.SetColor(rgba(80, 80, 80, 255));
    ctx.canvas.FillRoundRect(region, 8.f);

    // Triangle arrow beside the panel. The canvas caches the polygon, so this does not
    // rebuild a path geometry on every frame.
    const point arrow[3] = {
        { region.left,      region.top + 10 },
        { region.left - 12, region.top + 18 },
        { region.left,      region.top + 26 },
    };
    ctx.canvas.FillPolygon(arrow, 3);
}

int AppsPlane::mouse_interact() const
{
    return cycfi::elements::mouse_click;
}

cycfi::elements::element *AppsPlane::hit_test(context const &ctx, const point &p,
    int event_type)
{
    auto ele = element::hit_test(ctx, p, event_type);
    if (nullptr == ele && (event_type & element::event_lb_down))
    {
        TaskManager::Singleton().PostUITask([this]{
            auto apps = EditorApp_GetSpecialApp(EditorAppType_Apps);
            if (nullptr != apps) {
                InvokeParas notifyParas;
                apps->Invoke(EditorAppCmd_HidePlane, notifyParas);
            }
            return;
          });
    }

    return ele;
}


void PlaneItem::draw(context const& ctx)
{
    auto& cnv = ctx.canvas;
    if (_highlight )
    {
        auto textrc = _region;
        cnv.SetColor(rgba(70, 70, 70, 255));
        cnv.FillRoundRect(textrc, 8.f);
    }
    else
    {
       /* ctx.canvas.SetColor(rgba(56, 56, 56, 128));
        cnv.FillRoundRect(_region, 8.f);*/
    }

    rect textrc = _region;
    float iconSize = 32.f;
    rect icon_rect = rect(textrc.left + (textrc.width() - iconSize) / 2, textrc.top + 10,
        textrc.left + (textrc.width() - iconSize) / 2 + iconSize, textrc.top + 10 + iconSize);

    auto codepoint    = icons::web;
    auto appsApp = dynamic_cast<editor_app::AppsApp *>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Apps));

    InvokeParas notifyParas;
    notifyParas.strv = _xpath;
    auto icon = (pixmap *)appsApp->Invoke(EditorAppCmd_GetIcon, notifyParas);
   
    if (icon) {
        ctx.canvas.DrawImage(*icon, {0, 0, icon->size().x, icon->size().y}, icon_rect);
    } else {
        ctx.canvas.SetColor(rgba(00, 0x99, 0xCC, 250));
        ctx.canvas.DrawFontIcon(codepoint, icon_rect, 32);
    }

    textrc.top += (10 + iconSize + 5);
    textrc.bottom -= 5;
    ctx.canvas.SetColor(rgba(192, 192, 192, 255));
    cnv.FillText(_menu_text.c_str(), textrc, align::center | align::middle);
}

bool PlaneItem::click(context const& ctx, mouse_button btn)
{
    if (btn.down && btn.state == mouse_button::left) {
        TaskManager::Singleton().PostUITask([this]{
            auto apps = EditorApp_GetSpecialApp(EditorAppType_Apps);
            if (nullptr != apps) {
                InvokeParas notifyParas;
                notifyParas.strv = _xpath.c_str();
                apps->Invoke(EditorAppCmd_LoadFile, notifyParas);
                apps->Invoke(EditorAppCmd_HidePlane, notifyParas);
            }
            return;
        });
        return true;
    }

    return true;
}

bool PlaneItem::cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType)
{
    _highlight = false;
    if (status != cursor_tracking::leaving) {
        _highlight = true;
    }
    return false;
}


