#include "stdafx.h"
#define JSON_USE_IMPLICIT_CONVERSIONS 0
#include "nlohmann/json.hpp"
#include "elements/element/dialog.hpp"
#include "AppsApp.h"
#include "EditorApp/editor/app/common/CloudStorageFactory.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"
#include <atomic>
#include <mutex>


namespace editor_app {
using json = nlohmann::json;

namespace {

// Background sync runs off the UI thread, so the callback only raises a flag; the
// tree is rebuilt on the next idle tick.
std::atomic<bool> g_appsDirty{false};
std::once_flag   g_appsListenerOnce;

void OnAppsSyncRound(const syncdb::SyncStats& stats)
{
    // Rows written elsewhere, or a server snapshot adopted without any
    // change-log entry. Our own writes come back as echoes and must not throw
    // away the tree's expansion state.
    if (stats.bootstrapped || stats.pulled > stats.echoed)
        g_appsDirty.store(true);
}

}  // namespace

static bool show_apps_dialog(basic_dialog *dlg, const std::string& tilte, const std::string& name, const std::string& url, const std::string& desc, bool multiInst)
{
    auto dialog = dlg;
    auto vl     = new v_layout;
    vl->justifyContent(YGJustifySpaceBetween);

    // The modal shell hosts the content card; the dialog no longer owns the
    // whole surface, so the body is handed over instead of added as a child.
    dialog->set_body(vl);

    auto leftTitle = new label(tilte);
    leftTitle->marginLeft(5.f);

    auto ttile_bar = new dialog_title_bar(dialog);
    ttile_bar->height(30.f);
    ttile_bar->set_color(rgba(55, 56, 57, 255));
    ttile_bar->justifyContent(YGJustifySpaceBetween);

    auto mbutton1 = new icon_button_styler(icons::close, 1.2f, rgba(0, 0, 0, 0));
    mbutton1->attach_control(dialog->GetId());
    mbutton1->set_id(common_control_close);

    ttile_bar->addChild(leftTitle);
    ttile_bar->addChild(mbutton1);

    vl->addChild(ttile_bar);

    auto mbutton = new default_edit_box();
    mbutton->attach_control(dialog->GetId());
    mbutton->marginLeft(15.f).marginRight(15.f).marginBottom(5.f).marginTop(5.f);
    mbutton->set_id(common_control_edit);
    mbutton->set_text(name);
    mbutton->set_placeholder(PR_STR(PR_STR_APPS_PLACEHOLDER_NAME));
    vl->addChild(mbutton);

    mbutton = new default_edit_box();
    mbutton->attach_control(dialog->GetId());
    mbutton->marginLeft(15.f).marginRight(15.f).marginBottom(5.f).marginTop(5.f);
    mbutton->set_id(common_control_edit2);
    mbutton->set_text(url);
    mbutton->set_placeholder(PR_STR(PR_STR_APPS_PLACEHOLDER_URL));
    vl->addChild(mbutton);

    mbutton = new default_edit_box();
    mbutton->attach_control(dialog->GetId());
    mbutton->marginLeft(15.f).marginRight(15.f).marginBottom(5.f).marginTop(5.f);
    mbutton->set_id(common_control_edit3);
    mbutton->set_text(desc);
    mbutton->set_placeholder(PR_STR(PR_STR_APPS_PLACEHOLDER_DESC));
    vl->addChild(mbutton);
    
    auto check_box = new check_box_styler(PR_STR(PR_STR_APPS_SUPPORT_MULTI_INSTANCE));
    check_box->set_id(common_control_check);
    check_box->select(multiInst);
    vl->addChild(check_box);
   
    auto btns = new h_layout;
    btns->marginTop(10.f);
    btns->justifyContent(YGJustifySpaceEvenly);
    auto btn = new basic_button_styler_base(PR_STR(PR_STR_COMMON_OK));
    btn->attach_control(dialog->GetId());
    btn->set_id(common_control_ok);
    btn->width(80.f);
    btns->addChild(btn);


    btn = new basic_button_styler_base(PR_STR(PR_STR_COMMON_CANCEL));
    btn->set_id(common_control_cancel);
    btn->attach_control(dialog->GetId());
    btn->width(80.f);
    btns->addChild(btn);

    vl->addChild(btns);

    basic_dialog::show_dialog(dialog, 400.f);
    return true;
}

void AppsApp::InitView(element &parent)
{
    _treeView     = new element_ui::TreeView(this);
    auto dropdown = new element_ui::dropdown_editbox(EditorAppControlId_AppsSearch);
    dropdown->marginLeft(5.f);
    dropdown->marginRight(5.f);
    _treeView->flexShrink(1.0f);
    dropdown->init_view(&parent, "");
    parent.addChild(_treeView);

    _treeView->SetTreeData(&_treeData);

    LoadApps();
    GetView()->RegisterEventHandler(element_text_change, EditorAppControlId_AppsSearch,
        [this](const event_para &p, event_out_para &, bool &h) {
            OnSearchTextChange(p.text);
            h = true;
        });

    GetView()->RegisterEventHandler(element_click, common_control_sidebar_apps,
        [this](const event_para &p, event_out_para &, bool &h) {
            if (p.lp == mouse_button::right)
            {
                ShowPlane();
            }
            h = true;
        });

    GetView()->RegisterEventHandler(key_press, EditorAppControlId_AppsSearch,
        [this](const event_para &p, event_out_para &o, bool &h) {
            switch (p.lp) {
            case (int64_t)key_code::enter:
            case (int64_t)key_code::kp_enter: {
                std::vector<element_ui::TreeBaseItem *> v;
                _treeView->GetNoReferSelectItems(v);
                if (!v.empty()) {
                    OpenItem(v[0]);
                }
                o.return_code = element_ret_success;
            } break;
            case (int64_t)key_code::up: _treeView->SelectNeighborItem(*p.ctx, FALSE); break;
            case (int64_t)key_code::down: _treeView->SelectNeighborItem(*p.ctx, TRUE); break;
            }
        });
}

void AppsApp::ShowPlane()
{
    if (nullptr != _appsPlane)
    {
        return;
    }
    _appsPlane = std::make_unique<AppsPlane>(_view);

    std::vector<AppsTreeItem*> allApps;
    _treeData.FindItem(nullptr, true, [&](element_ui::TreeBaseItem* item) -> bool {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo) {
                allApps.push_back(pRealItem);
            }
            return false;
    });

    std::sort(allApps.begin(), allApps.end(), [](AppsTreeItem* a, AppsTreeItem* b) {
        return a->_appsInfo->useCount > b->_appsInfo->useCount;
    });

    int count = 0;
    for (auto* item : allApps) {
        if (count >= 9) break;
        std::string xpath = GetItemXPath(item, false);
        _appsPlane->AddItem(item->_text, xpath);
        count++;
    }

    auto ctrl = _view->FindControl(common_control_sidebar_apps);
    if (ctrl) {
        auto rc   = ctrl->get_region();
        _appsPlane->show(*_view, rc.top_right().move(-10.f,0.f));
    }
}

void AppsApp::HidePlane()
{
    if (nullptr == _appsPlane) {
        return;
    }
    _appsPlane.reset();
}

intptr_t AppsApp::Invoke(EditorApp_Cmd cmd, const InvokeParas &notifyParas)
{
    switch (cmd) {
    case EditorAppCmd_LoadFile: {
        ZwStringA xpath = notifyParas.strv;
        xpath.replace("apps://", "apps/");
        OpenItem(FindItemXPath(xpath, false));
    } break;
    case EditorAppCmd_GetIcon:
    {
        ZwStringA xpath = notifyParas.strv;
        xpath.replace("apps://", "apps/");
        auto item = FindItemXPath(xpath, false);
        if (item) {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo && pRealItem->_appsInfo->icon) {
                return (intptr_t)pRealItem->_appsInfo->icon.get();
            }
        }
    }
       
        break;
    case EditorAppCmd_SetUrlIcon: {
        auto url        = notifyParas.strv;
        auto item       = _treeData.FindItem(nullptr, true, [&url](element_ui::TreeBaseItem *item) -> bool {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo && url.find(pRealItem->_appsInfo->url) != std::string::npos) {
                return true;
            }
            return false;
        });

        if (nullptr != item) {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo && pRealItem->_appsInfo->icon) {
                return (intptr_t)pRealItem->_appsInfo->icon.get();
            }
        }
    }

    break;
    case EditorAppCmd_SetIconData: {
       auto url = ZW_W2UTF(notifyParas.wstrv);
       auto item = _treeData.FindItem(nullptr, true,[&url](element_ui::TreeBaseItem *item) -> bool {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo && pRealItem->_appsInfo->url == url) {
                return true;
            }
            return false;
        });

       if (nullptr != item) {
           auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
           std::string iconData;
           pRealItem->_appsInfo->icon = std::make_unique<pixmap>(notifyParas.strv.data(), notifyParas.strv.size(), 1.f);
           base::Base64Encode(notifyParas.strv, &iconData);
           auto currentIconXpath = GetItemXPath(pRealItem, false);
           _dataMgr.UpdateAppIcon(GetItemXPath(pRealItem->_ppParentItem, false), pRealItem->_text,iconData);
           // Paint the new icon now; the tree is no longer rebuilt for our own writes.
           if (_treeView)
               _treeView->Invalid();
           return 1;
       }
    } break;
    case EditorAppCmd_HidePlane: {
        HidePlane();
    }
    break;
    case EditorAppCmd_AddApp: {
        const std::string url = notifyParas.strv;
        if (url.empty()) {
            return 0;
        }
        bool exists = false;
        _treeData.FindItem(nullptr, true, [&url, &exists](element_ui::TreeBaseItem *item) -> bool {
            auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
            if (pRealItem->_appsInfo && pRealItem->_appsInfo->url == url) {
                exists = true;
                return true;
            }
            return false;
        });
        if (exists) {
            return 0;
        }

        auto *rootItem = (AppsTreeItem *)GetOriginTreeData().GetFirstRootItem();
        if (nullptr == rootItem) {
            LOG(WARNING) << "[AppsApp] cannot add app, missing root item";
            return -1;
        }
        const std::string rootXPath = GetItemXPath(rootItem, false);

        std::string name = ZW_W2UTF(notifyParas.wstrv);
        const size_t begin = name.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) {
            name.clear();
        }
        else {
            name = name.substr(begin, name.find_last_not_of(" \t\r\n") - begin + 1);
        }
        if (name.empty()) {
            const size_t scheme = url.find("://");
            const size_t start  = (scheme == std::string::npos) ? 0 : scheme + 3;
            const size_t end    = url.find_first_of("/?#", start);
            name = url.substr(start, end == std::string::npos ? end : end - start);
            if (name.empty()) {
                name = url;
            }
        }

        std::string uniqueName = name;
        for (int suffix = 2; nullptr != FindItemXPath(rootXPath + "/" + uniqueName); suffix++) {
            uniqueName = name + " (" + std::to_string(suffix) + ")";
        }

        AppsOp op;
        op.fileName = uniqueName;
        SetNotebookOpItem(op, rootItem);
        if (!_dataMgr.AddApp(op.xpath, uniqueName, url, "", false)) {
            LOG(WARNING) << "[AppsApp] failed to add app, url='" << url << "'";
            return -1;
        }
        op.appsInfo = std::make_unique<AppsInfo>();
        op.appsInfo->url = url;
        ImplAddOp(op);
        return 1;
    }
    }
    return 0;
}



AppsApp::AppsApp(view *_view) : BaseApp(_view), _treeData(this){}

bool AppsApp::Create(const EditorAppInitParas &paras)
{
    _treeData.SetReferTree(new element_ui::TreeData(this));
    SetAppType(paras._appType);

    // Subscribed once per process; the callback outlives any single app instance
    // and only touches a flag, so there is nothing to unsubscribe.
    std::call_once(g_appsListenerOnce, [] {
        PrettyUtil::RemoteSyncDb::Singleton().Client().AddSyncListener(OnAppsSyncRound);
    });
    return true;
}

ZwReturn AppsApp::Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify &notifyItem)
{
    if (!notifyItem._item && notifyType != element_ui::TreeViewNotifyType_KeyDown)
        return ZwReturn::ZwReturn_NullPtr;

    switch (notifyType) {
    case element_ui::TreeViewNotifyType_LButtonDown:
        if (notifyItem._hitTestPos == 1) {
            notifyItem._item->SwichExpanded(notifyItem._item);
        }
        break;

    case element_ui::TreeViewNotifyType_LButtonDoubleClick: {
        OpenItem(notifyItem._item);
    } break;

    case element_ui::TreeViewNotifyType_RButtonDown: OnContextMenu(notifyItem); break;

    case element_ui::TreeViewNotifyType_GetItemText:
        notifyItem._rc.left = (notifyItem._item->GetRealItem()->GetLevel() - 1) * 10.f + 32.f;
        // notifyItem.text = ((AppsTreeItem*)notifyItem._item->GetRealItem())->_text;
        break;
    default: return ZwReturn::ZwReturn_Fail;
    }
    return ZwReturn::ZwReturn_Success;
}

void AppsApp::OpenItem(element_ui::TreeBaseItem *pInItem)
{ 
    if (nullptr == pInItem)
    {
        return;
    }
    auto *pRealItem = (AppsTreeItem *)pInItem->GetRealItem();
    if (pRealItem->_appsInfo) {
        event_para ep(EditorAppNotify_OpenWebApp, 0, -1);
        ep.text = pRealItem->_appsInfo->url;
        if (pRealItem->_appsInfo->multiInst) {
            pRealItem->_appsInfo->openIndex++;
            ZwStringA fmtText;
            char sep = (ep.text.find('?') != std::string::npos) ? '&' : '?';
            fmtText.Format("%ctitle=%s-%d", sep, pRealItem->_text, pRealItem->_appsInfo->openIndex);
            ep.text += fmtText;
        }
        ZwStringA fullPath;
        _treeData.GetFullPath(pRealItem, '/', true, fullPath);
        fullPath.replace("apps/", "apps://");
        EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFILES, fullPath);

        _dataMgr.UpdateAppHistory(GetItemXPath(pRealItem->_ppParentItem, false), pRealItem->_text);
        ep.custom_paras.push_back(std::string(pRealItem->_text));
        GetView()->notify(ep);
    }
}

element_ui::TreeData &AppsApp::GetOriginTreeData()
{
    return _treeData;
}

namespace {
    // A folder's caption starts at the 28px gutter; a file draws a 16px app icon
    // plus a 3px gap, so its caption starts at 31px.
    float AppsCaptionLeft(const AppsTreeItem *pRealItem)
    {
        return (pRealItem != nullptr && pRealItem->GetType() == element_ui::FileDirTreeItemType_Dir)
                   ? 28.f
                   : 31.f;
    }
} // namespace

void AppsApp::DrawTreeItem(context const &ctx, const element_ui::TreeViewNotify &notifyItem)
{
    auto *pRealItem = (AppsTreeItem *)notifyItem._item->GetRealItem();
    auto *pItem     = notifyItem._item;
    auto &fontMgr   = DWriteFontMgr::Singleton();
    rect rc(notifyItem._rc);

    if (pItem->_childList && pItem->_childList->Size() > 0 && pItem->_childList->_childLogicHeight > 0) {
        int val = pItem->IsExpanded() ? IcoFontIds::TriangleDown : IcoFontIds::TriangleRight;

        ctx.canvas.SetColor(rgb(190, 190, 190));
        fontMgr.DrawIcoFont(ctx, {rc.left + 2.f, rc.bottom - 1.f}, val);
    }
    if (pRealItem->GetType() == element_ui::FileDirTreeItemType_Dir) {
        int val = pRealItem->IsExpanded() ? IcoFontIds::FolderOpen : IcoFontIds::Folder;
        ctx.canvas.SetColor(rgba(190, 190, 190, 190));
        fontMgr.DrawIcoFont(ctx, {rc.left + 12.5f, rc.bottom - 1.f}, val);
    }
    else {
        auto nrc  = rc.move(12.5f, 0);
        
        nrc.right = nrc.left + 12.5f;
        if (pRealItem->_appsInfo && pRealItem->_appsInfo->icon) {
            auto sz = pRealItem->_appsInfo->icon->size();
            nrc.top += 2.f;
            nrc.right = nrc.left + 16;
            nrc.bottom = nrc.top + 16;
            ctx.canvas.DrawImage(*pRealItem->_appsInfo->icon, {0, 0, sz.x, sz.y}, nrc);
        } else {
            ctx.canvas.SetColor(rgba(190, 190, 190, 190));
            ctx.canvas.DrawFontIcon(icons::web, nrc, 16);
        }
    }

    ZwStringW text(ZW_UTF2W(pRealItem->_text));
    if (1 == pRealItem->_level) {
        text = L"apps";
    }
    element_ui::DrawTreeCaption(ctx, rc, rc.left + AppsCaptionLeft(pRealItem), pRealItem,
                                std::wstring(text), rgb(190, 190, 190));
}

rect AppsApp::GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem)
{
    auto* pRealItem = (AppsTreeItem*)notifyItem._item->GetRealItem();
    std::wstring text(ZW_UTF2W(pRealItem->_text));
    if (1 == pRealItem->_level) {
        text = L"apps";
    }
    return element_ui::TreeCaptionRegion(notifyItem, AppsCaptionLeft(pRealItem), text);
}



void AppsApp::LoadApps()
{
    GetOriginTreeData().Reset();
    _dataMgr.Load(&_treeData, &GetOriginTreeData().GetTopRoot());

    auto fistRootItem = GetOriginTreeData().GetFirstRootItem();
    GetOriginTreeData()._itemIter.Init(fistRootItem, 0);
    fistRootItem->SetExpanded(fistRootItem, TRUE);

    _treeView->SetTreeData(&GetOriginTreeData());
    _treeView->DoSelectItem(fistRootItem, TRUE);
}

void AppsApp::OnContextMenu(element_ui::TreeViewNotify &notifyInfo)
{
    basic_menu *menu = new basic_menu(_view, EditorAppNotify_ViewContextMenu);
    menu->owner_id(GetId());
    menu->set_text_menu(true);
    auto* it = (AppsTreeItem*)notifyInfo._item->GetRealItem();
    if (it->GetType() == element_ui::FileDirTreeItemType_Dir)
    {
        menu->add_simple_menu_item(1, PR_STR(PR_STR_APPS_NEW_APP));
        menu->add_simple_menu_item(2, PR_STR(PR_STR_COMMON_NEW_CATEGORY));
        menu->add_simple_menu_item(4, PR_STR(PR_STR_COMMON_RENAME));
        menu->add_simple_menu_item(5, PR_STR(PR_STR_COMMON_DELETE));
    }
    else
    {
        menu->add_simple_menu_item(6, PR_STR(PR_STR_COMMON_EDIT));
        menu->add_simple_menu_item(5, PR_STR(PR_STR_COMMON_DELETE));
    }

    
   
   

    basic_menu::show_menu(*_view, menu, notifyInfo._ptCursor, 300.f);

   
    menu->menu_item_click([this, it](const event_para &p) {
        switch (p.lp) {
        case 1: {
            auto dialog = new basic_dialog(_view);
            dialog->dialog_item_click([this, it, dialog](int64_t btn_id, std::string &text) {
                if (btn_id == common_control_ok) {
                    AppsOp op;
                    op.fileName = text;
                    SetNotebookOpItem(op, it);

                    std::string name;
                    std::string url;
                    std::string desc;
                    bool multiInst = false; 

                    dialog->get_value(common_control_edit, name);
                    dialog->get_value(common_control_edit2, url);
                    dialog->get_value(common_control_edit3, desc);
                    dialog->get_value(common_control_check, multiInst);
                    if (_dataMgr.AddApp(op.xpath, name, url, desc, multiInst)) {
                        op.appsInfo = std::make_unique<AppsInfo>();
                        op.appsInfo->description = desc;
                        op.appsInfo->url         = url;
                        op.appsInfo->multiInst   = multiInst;
                        ImplAddOp(op);
                    }
                }
            });
            show_apps_dialog(dialog,PR_STR(PR_STR_APPS_ADD_APP),"","","",false);
            break;
        }
        case 2: {
            auto dialog = new basic_dialog(_view);
            dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
                if (btn_id == common_control_ok) {
                    AppsOp op;
                    op.fileName     = text;
                    op.isDir        = true;
                    
                    SetNotebookOpItem(op, it);
                    if (_dataMgr.AddCategory(op.fileName, op.xpath))
                    {
                        ImplAddOp(op);
                    }
                }
            });
            basic_dialog::show_dialog(dialog,
                {button_ok | button_cancel | button_edit, PR_STR(PR_STR_APPS_NEW_CATEGORY_LABEL), "", {"", PR_STR(PR_STR_APPS_PLACEHOLDER_CATEGORY)}});

            break;
        }
       
        case 4: {
            auto dialog = new basic_dialog(_view);
            dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
                if (btn_id == common_control_ok) {
                    AppsOp op;
                    op.isDir         = it->GetRealItem()->GetType() == element_ui::FileDirTreeItemType_Dir;
                    op.fileName      = text;
                    SetNotebookOpItem(op, it);
                    if (_dataMgr.ModifyCategory(op.xpath, op.fileName)) {
                        ImplRenameOp(op);
                    }
                }
            });
            basic_dialog::show_dialog(dialog,
                {button_ok | button_cancel | button_edit, PR_STR(PR_STR_APPS_RENAME_CATEGORY_LABEL), "", {it->_text, PR_STR(PR_STR_APPS_PLACEHOLDER_CATEGORY)}});
        }

        break;
        case 5:
        {
            AppsOp op;
            op.fileName = it->_text;
            op.isDir    = it->GetType() == element_ui::FileDirTreeItemType_Dir;
            SetNotebookOpItem(op, it);
            ImplDeleteOp(op);
        } break;
        case 6: {
            auto dialog = new basic_dialog(_view);
            dialog->dialog_item_click([this, it, dialog](int64_t btn_id, std::string &text) {
                if (btn_id == common_control_ok) {
                    AppsOp op;
                    op.fileName = text;
                    SetNotebookOpItem(op, it);

                    std::string name;
                    std::string url;
                    std::string desc;
                    bool multiInst = false;

                    dialog->get_value(common_control_edit, name);
                    dialog->get_value(common_control_edit2, url);
                    dialog->get_value(common_control_edit3, desc);
                    dialog->get_value(common_control_check, multiInst);
                    if (_dataMgr.ModifyApp(op.parentXpath, it->_text, name, url, desc, multiInst)) {
                        it->_appsInfo->description = desc;
                        it->_appsInfo->url         = url;
                        it->_appsInfo->multiInst   = multiInst;
                        ImplRenameOp(op);
                    }
                }
            });

            show_apps_dialog(dialog, PR_STR(PR_STR_APPS_EDIT_APP), it->_text, it->_appsInfo->url, it->_appsInfo->description, it->_appsInfo->multiInst);
            break;
        }
        default: break;
        }
    });
}

std::vector<std::pair<int, std::string>> AppsApp::GetTopMatchApps(const std::string& pattern, int n)
{
    std::vector<std::pair<int, std::string>> matches;

    _treeData.FindItem(nullptr, true, [&](element_ui::TreeBaseItem* item) -> bool {
        auto *pRealItem = (AppsTreeItem *)item->GetRealItem();
        if (pRealItem->_appsInfo) {
            int score = CalculateMatchDegree(pRealItem->_text, pattern);
            if (score > 0) {
                std::string xpath = GetItemXPath(pRealItem, false);
                if (xpath.size() >= 5 && xpath.compare(0, 5, "apps/") == 0) {
                    xpath.replace(0, 5, "apps://");
                }
                matches.push_back({ score, xpath });
            }
        }
        return false;
    });

    std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });

    if (matches.size() > n) {
        matches.resize(n);
    }
    return matches;
}

bool AppsApp::GetRootFath(ZwStringW &buffer)
{
    auto *ppItem = (AppsTreeItem *)GetOriginTreeData().GetFirstRootItem();
    GetOriginTreeData().GetFullPathW(ppItem, '\\', TRUE, buffer);
    return true;
}

void AppsApp::OnSearchTextChange(const std::string &text)
{
    if (text[0] == '/')
        return;

    if (text.length() > 0) {
        _treeView->SetTreeData(GetOriginTreeData().GetReferTree());
        _treeView->GetSelectItems();

        BOOL wildcardmode = FALSE;
        if (std::string::npos != text.find('?') || std::string::npos != text.find('*'))
            wildcardmode = TRUE;

        GetOriginTreeData().TraversalToReferTree([text, wildcardmode](element_ui::TreeBaseItem *p) -> ZwReturn {
            auto *item = (AppsTreeItem *)p;
            /* if (item->GetLevel() == 1) {
                 return ZwReturn::ZwReturn_Success;
             }*/
            if (wildcardmode) {
                if (0 == rk_fnmatch(text.c_str(), item->_text, 0))
                    return ZwReturn::ZwReturn_Success;
            }
            else {
                if (StrStrIA(item->_text, text.c_str()))
                    return ZwReturn::ZwReturn_Success;
            }
            return ZwReturn::ZwReturn_Fail;
        });
    }
    else {
        _treeView->SetTreeData(&GetOriginTreeData());
    }
    GetView()->refresh(*_treeView);
}

void AppsApp::OnIdle(int64_t idleCnt)
{
    SyncNoteWithCloud();

    // A background round changed apps remotely: rebuild the tree on the UI thread.
    // A dialog or context menu holds item pointers that the rebuild would
    // invalidate, so wait until neither is up.
    if (g_appsDirty.load() && _treeView && _view && !basic_dialog::is_show_dialog() &&
        !basic_menu::is_show_menu(*_view)) {
        g_appsDirty.store(false);
        LoadApps();
    }
}

void AppsApp::SyncNoteWithCloud()
{
    
}

std::string AppsApp::GetItemXPath(element_ui::TreeBaseItem *item, bool isReferTree)
{
    element_ui::TreeData &treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();

    return treeData.GetItemXPath(item, [](element_ui::TreeBaseItem *it) -> std::string {
        auto *pItem = (AppsTreeItem *)it;
        return pItem->_text;
    });
}

element_ui::TreeBaseItem *AppsApp::FindItemXPath(const std::string &path, bool isReferTree)
{
    element_ui::TreeData &treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();
    return treeData.FindItemXPath(path, [](element_ui::TreeBaseItem *it) -> std::string {
        auto *pItem = (AppsTreeItem *)it;
        return pItem->_text;
    });
}

void AppsApp::ImplRenameOp(AppsOp &op)
{
    if (!op.IsValid()) {
        return;
    }

    int newTextLen = op.fileName.length();
    if (newTextLen > strlen(op.realItem->_text)) {

        auto *pNewItem = (AppsTreeItem *)GetOriginTreeData().UpdateReallocItem(op.realItem,
            sizeof(AppsTreeItem) + newTextLen);

        if (pNewItem) {
            strcpy(pNewItem->_text, op.fileName.c_str());
            _treeView->InvalidateItemWidth(pNewItem);
            pNewItem->_appsInfo = std::move(op.realItem->_appsInfo);
            if (op.referItem) {
                op.referItem->SetReferItem(pNewItem);
            }
            _treeView->DoSelectItem(pNewItem, TRUE);
        }
    }
    else {
        strcpy(op.realItem->_text, op.fileName.c_str());
        _treeView->InvalidateItemWidth(op.realItem);
    }
}

void AppsApp::ImplDeleteOp(AppsOp &op)
{
    if (!op.IsValid()) {
        return;
    }

    if (op.isDir) {
        if (!_dataMgr.DeleteCategory(op.xpath)) {
            return;
        }
    }
    else {
        if (!_dataMgr.DeleteApp(op.parentXpath, op.fileName)) {
            return;
        }
    }
    op.realItem->_appsInfo.reset();
    _treeView->GetOriginTree()->DeleteItem(op.realItem);

    if (_treeView->IsDisplayReferTree()) {
        auto item = (AppsTreeItem *)FindItemXPath(op.xpath, true);
        if (item) {
            _treeView->GetReferTree()->DeleteItem(item);
        }
    }
    _treeView->Invalid();
}

void AppsApp::ImplAddOp(AppsOp &op)
{
    if (!op.IsValid()) {
        return;
    }

    ZwStringW path;
    ZwStringW fileName = ZW_UTF2W(op.fileName);
    GetOriginTreeData().GetFullPathW(op.realItem, '\\', TRUE, path);
    path += L"\\";
    path += fileName;

    std::string fullXpath = op.xpath;
    fullXpath += "/";
    fullXpath += op.fileName;

    auto item = (AppsTreeItem *)FindItemXPath(fullXpath);
    if (!item) {
        AppsTreeItem *pNewItem = (AppsTreeItem *)_treeData.GetOriginTree()->InsertNewItemAfter(op.realItem,
            sizeof(AppsTreeItem) + op.fileName.length());

        pNewItem->Init(op.fileName.c_str(), _treeView->GetItemHeight());
        if (op.isDir) {
            pNewItem->SetType(element_ui::FileDirTreeItemType_Dir);
        }
        if (op.appsInfo)
        {
            pNewItem->_appsInfo= std::move(op.appsInfo);
        }

        element_ui::TreeBaseItem *insertItem = pNewItem;
        if (_treeView->IsDisplayReferTree()) {
            if (nullptr == op.referItem) {
                op.referItem = (AppsTreeItem *)FindItemXPath(op.xpath, true);
            }

            if (nullptr != op.referItem) {
                insertItem = _treeData.GetReferTree()->InsertReferChain(pNewItem);
                op.referItem->SetExpanded(op.referItem, TRUE);
            }
        }

        _treeView->DoSelectItem(insertItem, TRUE);
    }
}

void AppsApp::SetNotebookOpItem(AppsOp &op, element_ui::TreeBaseItem *item)
{
     if (nullptr != item)
     {
         if (item->IsReferItem())
         {
             op.referItem = (AppsTreeItem*)item;
             op.realItem = (AppsTreeItem*)op.referItem->GetRealItem();
         }
         else
         {
             op.realItem = (AppsTreeItem*)item->GetRealItem();
         }
     }
     else if (!op.xpath.empty())
     {
         op.realItem = (AppsTreeItem*)FindItemXPath(op.xpath);
     }

     if (op.realItem)
     {
         if (op.xpath.empty())
         {
             op.xpath = GetItemXPath(op.realItem, false);
         }
         op.parentXpath = GetItemXPath(op.realItem->_ppParentItem, false);
     }
}

std::wstring AppsApp::ConvertToXPath(const std::wstring &path)
{
    auto notePath = GetNotebookRootPath();
    int rootLen   = notePath.length() + 1;
    ZWASSERT(path.length() >= rootLen);
    std::wstring recPath = FormatPathW(path.substr(rootLen));
    return notePath + L"/" + recPath;
}

const char *AppsApp::GetItemText(const element_ui::TreeBaseItem *ppItem)
{
    if (nullptr == ppItem) {
        return nullptr;
    }
    return ((AppsTreeItem *)ppItem)->_text;
}

void AppsApp::OnNewItem(element_ui::TreeBaseItem *ppItem)
{
    ((AppsTreeItem *)ppItem)->Init(nullptr, 0);
}

namespace {
    std::wstring AppDragPath(const std::string &xpath)
    {
        std::string path = xpath;
        if (path.rfind("apps/", 0) == 0) {
            path.replace(0, 5, "apps://");
        }
        return ZW_UTF2W(path);
    }

    std::string AppDragXPath(const std::wstring &path)
    {
        std::string xpath = ZW_W2UTF(path);
        if (xpath.rfind("apps://", 0) == 0) {
            xpath.replace(0, 7, "apps/");
        }
        return xpath;
    }
}

std::vector<std::wstring> AppsApp::GetDragPaths()
{
    std::vector<std::wstring> paths;
    if (nullptr == _treeView || _treeView->IsDisplayReferTree()) {
        return paths;
    }
    std::vector<element_ui::TreeBaseItem *> items;
    _treeView->GetNoReferSelectItems(items);
    for (auto *item : items) {
        if (nullptr == item) {
            continue;
        }
        auto *realItem = (AppsTreeItem *)item->GetRealItem();
        if (nullptr == realItem || nullptr == realItem->_appsInfo) {
            continue;
        }
        const std::string xpath = GetItemXPath(item, false);
        if (xpath.empty() || xpath == "apps" || xpath.rfind("apps/", 0) != 0) {
            continue;
        }
        paths.push_back(AppDragPath(xpath));
    }
    return paths;
}

unsigned long AppsApp::GetDragEffects()
{
    return DROPEFFECT_COPY | DROPEFFECT_MOVE;
}

element_ui::TreeBaseItem *AppsApp::GetDropTargetItemAt(element_ui::TreeBaseItem *hitItem,
    const std::vector<std::wstring> &paths, const rect &hitRect, const point &ptr)
{
    if (nullptr == _treeView || _treeView->IsDisplayReferTree() || nullptr == hitItem || paths.empty()) {
        return nullptr;
    }
    auto *hitReal = (AppsTreeItem *)hitItem->GetRealItem();
    if (nullptr == hitReal) {
        return nullptr;
    }
    for (const auto &path : paths) {
        if (0 != path.rfind(L"apps://", 0)) {
            return nullptr; // only apps dragged out of this tree can be reordered
        }
        auto *src = (AppsTreeItem *)FindItemXPath(AppDragXPath(path), false);
        if (nullptr == src || nullptr == src->_appsInfo || src == hitReal) {
            return nullptr;
        }
    }
    return hitItem;
}

bool AppsApp::OnDropFilesAt(element_ui::TreeBaseItem *targetDirItem,
    const std::vector<std::wstring> &paths, bool move, const rect &hitRect, const point &ptr)
{
    if (nullptr == _treeView || _treeView->IsDisplayReferTree() || nullptr == targetDirItem || paths.empty()) {
        return false;
    }
    auto *hitReal = (AppsTreeItem *)targetDirItem->GetRealItem();
    if (nullptr == hitReal) {
        return false;
    }

    for (const auto &path : paths) {
        if (0 != path.rfind(L"apps://", 0)) {
            return false;
        }
    }

    const bool hitIsApp = nullptr != hitReal->_appsInfo;
    element_ui::TreeBaseItem *destParent = hitIsApp
        ? (element_ui::TreeBaseItem *)hitReal->_ppParentItem : targetDirItem;
    if (nullptr == destParent) {
        return false;
    }

    const bool dropAfter = hitIsApp && ptr.y > hitRect.top + hitRect.height() / 2.f;
    element_ui::TreeBaseItem *next = dropAfter
        ? element_ui::TreeBaseItem::GetNextChildItem(targetDirItem) : nullptr;
    std::string beforeName;
    if (dropAfter) {
        if (nullptr != next) {
            auto *nextReal = (AppsTreeItem *)next->GetRealItem();
            if (nullptr == nextReal) {
                return false;
            }
            beforeName = nextReal->_text;
        }
    }
    else if (hitIsApp) {
        beforeName = hitReal->_text;
    }

    const std::string destParentXPath = GetItemXPath(destParent, false);
    element_ui::TreeBaseItem *insertAfter = targetDirItem;
    element_ui::TreeBaseItem *lastMoved    = nullptr;
    bool movedAny = false;

    for (const auto &path : paths) {
        auto *src = (AppsTreeItem *)FindItemXPath(AppDragXPath(path), false);
        if (nullptr == src || nullptr == src->_appsInfo || src == hitReal) {
            continue;
        }
        auto *srcParent = (element_ui::TreeBaseItem *)src->_ppParentItem;
        if (nullptr == srcParent) {
            continue;
        }
        if (dropAfter && src == next) {
            continue; // already right after the hovered row
        }
        if (!hitIsApp) {
            if (srcParent == destParent && nullptr == element_ui::TreeBaseItem::GetNextChildItem(src)) {
                continue; // already the last entry of this folder
            }
        }
        else if (!dropAfter && srcParent == destParent &&
                 element_ui::TreeBaseItem::GetNextChildItem(src) == targetDirItem) {
            continue; // already right before the hovered row
        }

        const std::string srcParentXPath = GetItemXPath(srcParent, false);
        if (!_dataMgr.MoveApp(srcParentXPath, src->_text, destParentXPath, beforeName)) {
            LOG(WARNING) << "[AppsApp] failed to move app '" << src->_text << "' to '" << destParentXPath << "'";
            continue;
        }

        // TakeItem only unlinks the node and returns its next sibling; the moved
        // node itself is still valid and gets re-parented below.
        element_ui::TreeBaseItem::TakeItem(src);
        element_ui::TreeBaseItem *moved = src;
        if (!hitIsApp) {
            element_ui::TreeBaseItem::InsertChildItemAfter(destParent, nullptr, moved);
        }
        else if (dropAfter) {
            element_ui::TreeBaseItem::InsertChildItemAfter(destParent, insertAfter, moved);
            insertAfter = moved;
        }
        else {
            element_ui::TreeBaseItem::InsertChildItemBefore(destParent, targetDirItem, moved);
        }
        lastMoved = moved;
        movedAny  = true;
    }

    if (movedAny) {
        if (!hitIsApp) {
            element_ui::TreeBaseItem::SetExpanded(destParent, TRUE);
        }
        if (nullptr != lastMoved) {
            _treeView->DoSelectItem(lastMoved, TRUE);
        }
        _treeView->Invalid();
    }
    return movedAny;
}

bool AppsApp::CheckDragToNewParent(element_ui::TreeBaseItem *ppItem, element_ui::TreeBaseItem *&parent)
{
    return false;
}

int AppsApp::ItemHitTest(const element_ui::TreeViewNotify &notifyItem)
{
    if (notifyItem._ptCursor.x - notifyItem._rc.left <= 18.f) {
        return 1;
    }

    return 0;
}

} // namespace editor_app
