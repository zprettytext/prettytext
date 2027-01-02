#include "stdafx.h"
#include "QuickOpenPlane.h"
#include "editor/global/AppImpl.h"
#include "EditorApp/editor/app/notebook/NotebookApp.h"
#include "EditorApp/editor/app/apps/AppsApp.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"

namespace editor_app
{
QuickOpenPlane::QuickOpenPlane(cycfi::elements::view *view_) 
    : composition_layer(view_, false, false)
{
    set_visible(false);
    background(cycfi::elements::rgba(50, 50, 50, 255));
}

void QuickOpenPlane::layout()
{
    if (_layout)
    {
        return;
    }

    _layout = new cycfi::elements::v_layout;
    corner_radius(4.f);
    paddingTop(2.f);
    paddingLeft(5.f);
    paddingRight(5.f);
    paddingBottom(5.f);

    _searchBox = new GlobalSearchEditbox();
    _searchBox->init_view(_layout, false, false);
    
    // Create ListData and ListView
    _listData = new element_ui::ListData();
    _listView = new element_ui::ListView(_listData);
    _listView->SetItemHeight(25.0f);
    _listView->SetListViewClient(this);
    YGNodeStyleSetFlexShrink(_layout->node(), 1.0f);
    _listView->InitView(*_layout,false);
    
    addChild(_layout);

    _view->RegisterEventHandler(0, EditorAppControlId_GlobalSearch,
        [this](const event_para& p, event_out_para& o, bool& h) mutable {
        if (p.event_code == element_text_change) {
            UpdateSearch(p.text);
        }
        if (p.event_code == key_press) {
            switch (p.lp) {
            case (int64_t)key_code::enter:
            case (int64_t)key_code::kp_enter: {
                int sel = _listView->GetSelection();
                if (sel >= 0) {
                    auto& itemList = _listData->GetItemList();
                    auto item = (QuickOpenItem*)itemList.GetItemByPosition(sel);
                    if (item) {
                        OpenItem(item->_text);
                    }
                }
            } break;
            case (int64_t)key_code::up: {
                int sel = _listView->GetSelection();
                if (_listData && _listData->GetItemCount() > 0) {
                    if (sel <= 0) {
                        _listView->SetSelection(_listData->GetItemCount() - 1);
                    } else {
                        _listView->SetSelection(sel - 1);
                    }
                    _listView->MakeSelectionVisible();
                    _view->refresh(*_listView);
                }
            } break;
            case (int64_t)key_code::down: {
                int sel = _listView->GetSelection();
                if (_listData && _listData->GetItemCount() > 0) {
                    if (sel < 0 || sel >= _listData->GetItemCount() - 1) {
                        _listView->SetSelection(0);
                    } else {
                        _listView->SetSelection(sel + 1);
                    }
                    _listView->MakeSelectionVisible();
                    _view->refresh(*_listView);
                }
            } break;
          }
        }

        
        });
}

void QuickOpenPlane::SetItems(const std::vector<std::string>& items)
{
    layout();
    _listData->Reset();
    char buf[4096];
    for (auto& text : items)
    {
        int len = sizeof(QuickOpenItem) + text.size();
        auto _curFileCententResult = (QuickOpenItem*)buf;
        strcpy_s(_curFileCententResult->_text, text.length() + 1, text.c_str());
        size_t pos = text.find_last_of("/\\");
        _curFileCententResult->fileNameOffset = (pos != std::string::npos) ? (int)(pos + 1) : 0;
        _listData->AddItem(_curFileCententResult, len);
    }

    if (!items.empty()) {
        _listView->SetSelection(0);
    }
    else {
        _listView->ClearSelection();
    }
    
    _listView->set_v_line(0);
    if (isVisible())
    {
        _view->refresh(*this);
    }
}

void QuickOpenPlane::UpdateSearch(const std::string& text)
{
    _searchText = text;
    auto recentFiles = AppImpl::Singleton().GetRecentOpenFiles();
    std::vector<std::pair<int, std::string>> matches;

    if (text.empty()) {
        for (const auto& file : recentFiles) {
            matches.push_back({ 1000000, file });
        }
    }
    else {
        for (const auto& file : recentFiles) {
            std::string filename = file;
            size_t pos = filename.find_last_of("/\\");
            if (pos != std::string::npos) {
                filename = filename.substr(pos + 1);
                int score = CalculateMatchDegree(filename, text);
                if (score > 0) {
                    matches.push_back({score, file});
                }
            }
        }

        auto app = dynamic_cast<editor_app::NotebookApp *>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Notebook));
        if (nullptr != app) {
            auto paths = app->GetTopMatchPaths(text, 15);
            matches.insert(matches.end(), paths.begin(), paths.end());
        }

        auto appsApp = dynamic_cast<editor_app::AppsApp *>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Apps));
        if (nullptr != appsApp) {
            auto apps = appsApp->GetTopMatchApps(text, 10);
            matches.insert(matches.end(), apps.begin(), apps.end());
        }

        std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
            return a.first > b.first;
        });
    }

    std::vector<std::string> filtered;
    std::set<std::string> uniquePaths;
    for (const auto& m : matches) {
        if (uniquePaths.find(m.second) == uniquePaths.end()) {
            filtered.push_back(m.second);
            uniquePaths.insert(m.second);
        }
    }

    SetItems(filtered);
}

void QuickOpenPlane::OnNotify(const event_para& p, element_ui::ListItemBase* item)
{
    if (p.event_code == EuiListViewNotify_LButtonClick || p.event_code == EuiListViewNotify_LButtonDoubleClick)
    {
        auto qitem = static_cast<const QuickOpenItem*>(item);
        if (qitem)
        {
            OpenItem(qitem->_text);
        }
    }
}

void QuickOpenPlane::OpenItem(const std::string& text)
{
    event_para ep(EditorAppNotify_OpenFile, 0, -1);
    ep.text = text;
    _view->notify(ep);
    HidePlane();
}

void QuickOpenPlane::DrawListItem(cycfi::elements::context const& ctx, int column, cycfi::elements::rect rc, const element_ui::ListItemBase* item)
{
    auto qitem = static_cast<const QuickOpenItem*>(item);
    if (!qitem)
    {
       return;
    }

    auto &canvas = ctx.canvas;
    std::string texts = qitem->_text;
    std::string dir = texts.substr(0, qitem->fileNameOffset);
    std::string fileName = texts.substr(qitem->fileNameOffset);

    std::vector<int> indices;
    if (!_searchText.empty()) {
        indices = GetMatchIndices(fileName, _searchText);
    }

    cycfi::elements::rect text_rc = rc.inset(3, 0);
    float x     = text_rc.left;
    canvas.SetColor(cycfi::elements::colors::white.opacity(0.8));
    uint32_t codepoint = icons::doc;
    if (std::string::npos != texts.find("apps://"))
    {
        codepoint = icons::web;
        auto appsApp = dynamic_cast<editor_app::AppsApp *>(
            editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_Apps));

        InvokeParas notifyParas;
        notifyParas.strv = texts;
        auto ddd = (pixmap*)appsApp->Invoke(EditorAppCmd_GetIcon, notifyParas);
        if (ddd)
        {
            auto sz = ddd->size();
            ctx.canvas.DrawImage(*ddd, {0, 0, sz.x, sz.y}, { x, text_rc.top + 5.f, x + 16, text_rc.top + 5.f + 16 });
            codepoint = 0;
        }
    }
    else if (std::string::npos != texts.find("note://")) {
        codepoint = icons::note;
    }
    if (codepoint != 0)
    {
        ctx.canvas.DrawFontIcon(codepoint, { x, text_rc.top, x + 14, text_rc.bottom }, 14);
    }
    x += 18.f;
    size_t last = 0;
    for (int idx : indices) {
        if (idx > last) {
            std::string part = fileName.substr(last, idx - last);
            canvas.SetColor(cycfi::elements::colors::white.opacity(0.8));
            auto metrics = canvas.MeasureText(part.c_str());
            canvas.FillText(part.c_str(), {x, text_rc.top, x + metrics.size.x + 1, text_rc.bottom},
                cycfi::elements::align::left | cycfi::elements::align::middle);
            x += metrics.size.x;
        }

        std::string matched = fileName.substr(idx, 1);
        //canvas.SetColor(cycfi::elements::rgba(0xe4, 0x78, 0x33, 255)); // Highlight color
        canvas.SetColor(cycfi::elements::rgba(0x38, 0xb0, 0xde, 255)); // Highlight color
        auto metrics = canvas.MeasureText(matched.c_str());
        canvas.FillText(matched.c_str(), {x, text_rc.top, x + metrics.size.x + 1, text_rc.bottom},
            cycfi::elements::align::left | cycfi::elements::align::middle);
        x += metrics.size.x;
        last = idx + 1;
    }

    if (last < fileName.length()) {
        std::string part = fileName.substr(last);
        canvas.SetColor(cycfi::elements::colors::white.opacity(0.8));
        auto metrics = canvas.MeasureText(part.c_str());
        canvas.FillText(part.c_str(), {x, text_rc.top, text_rc.right, text_rc.bottom},
            cycfi::elements::align::left | cycfi::elements::align::middle);
        x += metrics.size.x;
    }
    x += 3;
    canvas.SetColor(cycfi::elements::colors::white.opacity(0.3));
    canvas.FillText(dir.c_str(), {x, text_rc.top, text_rc.right, text_rc.bottom},
        cycfi::elements::align::left | cycfi::elements::align::middle | align::shorter);
}

void QuickOpenPlane::show(cycfi::elements::view &view_)
{
    if (isVisible())
    {
        return;
    }

    layout();
    
    // Clear search box
    
    UpdateSearch("");

    auto pos = view_.get_region().top_left();
    pos.x += view_.get_region().width() / 2 - 300.f; 
    pos.y += 50.f; 

    view_.push_layer(this);
    view_.SetControlValue(EditorAppControlId_GlobalSearch, std::string(""));
    cycfi::elements::point sizex = {600.f, 400.f};
    cycfi::elements::rect dialog_rc = cycfi::elements::rect(pos.x, pos.y, pos.x + sizex.x, pos.y + sizex.y);
    set_offset(dialog_rc.top_left());
    view_.layout(this,nullptr, dialog_rc);
    set_cursor(cycfi::elements::cursor_type::arrow);
    view_.set_focus(_searchBox, focus_request::from_click);
}

void QuickOpenPlane::HidePlane()
{
    get_view()->remove(this);
    if (_listData) {
        _listData->Reset();
    }
}

cycfi::elements::element *QuickOpenPlane::hit_test(context const &ctx, const point &p,
    int event_type/* = event_mouse*/)
{
    if ((event_type& event_lb_down) && !_region.isPointInsideRect(p))
    {
        HidePlane();
    }
    return element::hit_test(ctx, p, event_type);
}


} // namespace editor_app
