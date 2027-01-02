#pragma once

// Left rail / sidebar card_view tab order (tabs are added in this order).
enum SideTabIndex : int {
    SideTab_FileDirTree = 0,
    SideTab_FileSearch,
    SideTab_NoteBook,
    SideTab_Apps,
    SideTab_Explorer,
    SideTab_Count
};

struct SideBarItem : radio_button_styler {
    enum SideBarItem_Type : uint32_t { None, NoteBook, FileDirTree, FileSearch, Apps, SideTab_Explorer };
    SideBarItem(SideBarItem_Type sideBarType) : radio_button_styler(""), _sideBarType(sideBarType) {}
    view_limits limits(context const &ctx) const override 
    { 
        return {{35.f, 45.f}, {35.f, 45.f}};
    }

    std::any get_cmd(get_cmd_id cmd) const
    {
        if (get_cmd_id::tooltip_position == cmd) {
            // Keep the tip outside the item: a tip covering the pointer makes
            // hit_test report nullptr and tooltip hide/show flickers on every move.
            point pt = _region.center();
            pt.x = _region.right + 2.f;
            return pt;
        }

        return toggle_selector::get_cmd(cmd);
    }

    void draw(context const &ctx) override
    {
        auto &cnv   = ctx.canvas;
        auto bounds = _region;

        bool value   = _state.value;
        bool hilite  = _state.hilite;
        bool enabled = _state.enabled;

        bounds = bounds.inset(1, 4);
        cnv.SetLineWidth(1.f);

        if (_state.value) {
            auto rc = _region;
            rc.right = rc.left + 3.f;
            cnv.SetColor(rgb(0x33, 0x76, 0xcd));
            cnv.FillRect(rc);
        }

        cnv.SetColor(colors::white);
        switch (_sideBarType) {
        case SideBarItem::FileDirTree: cnv.DrawFontIcon(icons::file_tree, bounds, 20); break;
        case SideBarItem::FileSearch: cnv.DrawFontIcon(icons::folder_search, bounds, 20); break;
        case SideBarItem::NoteBook: cnv.DrawFontIcon(icons::note, bounds, 20); break;
        case SideBarItem::Apps: cnv.DrawFontIcon(icons::apps, bounds, 20); break;
        case SideBarItem::SideTab_Explorer: cnv.DrawFontIcon(icons::my_computer, bounds, 20); break;
        default: break;
        }

        // cnv.SetColor(colors::dark_slate_blue);
        // cnv.FillRoundRect(bounds, 3.f);
    }

private:
    SideBarItem_Type _sideBarType = None;
};
