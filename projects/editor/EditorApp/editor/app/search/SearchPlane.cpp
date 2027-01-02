#include "stdafx.h"
#include "SearchPlane.h"
#include "ViewSearchApp.h"
#include "editor/global/AppImpl.h"

namespace editor_app
{
namespace
{
constexpr float kPlaneWidth  = 490.f;
constexpr float kRowHeight   = 40.f;
}

SearchPlane::SearchPlane(view *view_) : composition_layer(view_, false, false)
{
    SetTopVisual(true);
    // Reposition through adjust_offset() instead of keeping a stale visual offset.
    owner_adjust_offset(false);
    background(rgba(35, 35, 35, 255));
}

void SearchPlane::layout(bool isAb, bool isWb)
{
    if (_layout)
    {
        return;
    }

    _layout = new v_layout;
    corner_radius(4.f);
    paddingLeft(1.f);
    paddingRight(1.f);
    //_layout->alignItems(YGAlignCenter);
    auto row1 = new h_layout;
    _layout->addChild(row1);

   /* auto search_next_button2 = element_ui::new_tibutton(common_control_show_replace);
    search_next_button2->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_SEARCH_NEXT)));
    row1->addChild(search_next_button2);*/

    auto searchBar = new SearchEditbox();
    searchBar->init_view(row1, isAb, isWb);
    _searchEditbox = searchBar;

    auto search_prev_button = element_ui::new_tibutton(common_control_search_prev);
    search_prev_button->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_SEARCH_PREV)));

    auto search_next_button = element_ui::new_tibutton(common_control_search_next);
    search_next_button->set_cmd(set_cmd_id::tooltip, std::string(PR_STR(PR_STR_TIP_SEARCH_NEXT)));

    auto close_button = element_ui::new_tibutton(common_control_close_view_saerch);

    row1->addChild(search_prev_button);
    row1->addChild(search_next_button);
    row1->addChild(close_button);

    _replaceLayout = new h_layout;
    UpdateReplaceVisible();

    _layout->addChild(_replaceLayout);
    auto replaceRow = new ReplaceView();
    replaceRow->init_view(_replaceLayout, PR_STR(PR_STR_CMD_REPLACE), PR_STR(PR_STR_CMD_REPLACE_ALL));
    addChild(_layout);
}

void SearchPlane::TaggleReplaceView()
{
    _replaceLayout->set_visible(!_replaceLayout->isVisible());
    LayoutView(_region.top_left(),*get_view());
}

point SearchPlane::AnchorPos(const rect& container, element* ownerView)
{
    // End exactly where the editor's text area ends: the editor draws its vertical
    // scrollbar along the right edge, so covering that strip would make it unusable.
    float inset = 0.f;
    if (auto* scroller = dynamic_cast<scroller_base*>(ownerView)) {
        inset = scroller->get_v_scroll_width();
    }
    return container.top_right().move(-(kPlaneWidth + inset), 0);
}

void SearchPlane::adjust_offset()
{
    if (nullptr == _layout || nullptr == _replaceLayout || nullptr == get_view())
    {
        return; // Not shown yet, show() places it.
    }

    element* ownerView = FindOwnerEditorView();
    if (nullptr == ownerView)
    {
        return;
    }

    point pos = AnchorPos(ownerView->get_region(), ownerView);
    if (pos == _region.top_left())
    {
        return;
    }
    LayoutView(pos, *get_view());
}

element* SearchPlane::FindOwnerEditorView()
{
    if (0 == _ownerEditorViewId)
    {
        return nullptr;
    }

    element* ownerView = nullptr;
    AppImpl::Singleton().GetAppMgr().IterateALlEditorApp([this, &ownerView](BaseApp* app) {
        element* editorView = app->GetEditorView();
        if (nullptr != editorView && editorView->GetId() == _ownerEditorViewId)
        {
            ownerView = editorView;
            return false;
        }
        return true;
    });
    return ownerView;
}

void SearchPlane::UpdateReplaceVisible()
{
    if (_replaceLayout == nullptr) {
        return;
    }
    // The command app has no replace workflow, so keep the replace row hidden.
    auto editApp = AppImpl::Singleton().FindEditApp(
        AppImpl::Singleton().GetAppMgr().GetForegroundApp());
    _replaceLayout->set_visible(editApp == nullptr || editApp->GetAppType() != EditorAppType_Cmd);
}

void SearchPlane::show(view &view_, const point &pos, int64_t ownerEditorViewId,bool isAb,bool isWb)
{
    layout(isAb, isWb);
    if (_layout) {
        view_.SetControlValue(EditorAppControlId_ViewSearchCase, isAb);
        view_.SetControlValue(EditorAppControlId_ViewSearchWordBold, isWb);
    }
    _ownerEditorViewId = ownerEditorViewId;
    UpdateReplaceVisible();
    view_.push_layer(this);
    LayoutView(pos, view_);
    set_cursor(cursor_type::arrow);

    // Reopening the plane keeps the previous term: select it so the user can
    // type over it instead of clearing it first.
    SelectAllText();
}

void SearchPlane::SelectAllText()
{
    if (nullptr != _searchEditbox)
    {
        _searchEditbox->SelectAllText();
    }
}

void SearchPlane::LayoutView(const point &pos, view &view_)
{
    float height   = kRowHeight;
    if (_replaceLayout->isVisible())
    {
        height += kRowHeight;
    }
    point sizex    = {kPlaneWidth, height};
    rect dialog_rc = rect(pos.x, pos.y, pos.x + sizex.x, pos.y + sizex.y);
    set_offset(dialog_rc.top_left());
    view_.layout(this, nullptr, dialog_rc);
}

} // namespace editor_app
