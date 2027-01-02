// ---------------------------------------------------------------------------
// ExplorerSideBarApp.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "ExplorerSideBarApp.h"

#include "FileIconCache.h"
#include "SearchHighlight.h"
#include "ShellContextMenu.h"

#include "elements/element/dialog.hpp"
#include "elements/element/infotip.hpp"
#include "PrettyUtils/helper/ZwFileClipboard.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string.h>   // _wcsicmp / _wcsnicmp
#include <utility>
#include <vector>

namespace editor_app {

namespace {

// True when `folder` is `path` itself or a folder under it, i.e. moving a directory there
// would detach it from the tree.
bool IsSameOrInside(const std::wstring& folder, const std::wstring& path) {
    std::wstring f(folder);
    std::wstring p(path);
    while (!f.empty() && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    if (f.empty() || p.empty()) return false;
    if (0 == ::_wcsicmp(f.c_str(), p.c_str())) return true;
    return f.size() > p.size() && 0 == ::_wcsnicmp(f.c_str(), p.c_str(), p.size()) &&
           f[p.size()] == L'\\';
}

// The sidebar box filters the nodes already in the tree; the global search box
// lives at the top of the document tab.
const char* ExplorerHintText() {
    return PR_STR(PR_STR_EXPLORER_FILTER_HINT);
}

// Case-insensitive [begin, end) ranges of `needle` inside `hay`.

// Cleans a path typed by hand: trims blanks, drops the quotes Explorer adds when
// copying a path and turns "C:" into the drive root.
std::wstring NormalizeFavoritePath(const std::string& text) {
    std::wstring path = ZW_UTF2W(text.c_str());

    size_t begin = 0;
    size_t end   = path.size();
    while (begin < end && std::iswspace(path[begin])) ++begin;
    while (end > begin && std::iswspace(path[end - 1])) --end;
    path = path.substr(begin, end - begin);

    if (path.size() >= 2 && (path.front() == L'"' || path.front() == L'\'')) {
        const wchar_t quote = path.front();
        if (path.back() == quote) path = path.substr(1, path.size() - 2);
    }
    if (path.size() == 2 && path[1] == L':') path += L'\\';
    return path;
}

} // namespace

// dropdown_editbox whose inner edit box is exposed so the app can show the
// current provider mode in the placeholder.
class ExplorerBox : public element_ui::dropdown_editbox {
public:
    explicit ExplorerBox(int64_t id) : element_ui::dropdown_editbox(id) {}
    void set_hint(const std::string& text) {
        if (nullptr == _box) return;
        _box->set_placeholder(text);
        // The text renderer caches the placeholder as its text on first measure,
        // so an empty box must be re-set for the new placeholder to show up.
        if (_box->get_text().empty()) _box->set_text("");
    }
};

ExplorerSideBarApp::ExplorerSideBarApp(view* view_) : BaseApp(view_) {}

ExplorerSideBarApp::~ExplorerSideBarApp() {
    FileIconCache::Singleton().RemoveListener(_iconListener);
    ExplorerModel::Singleton().RemoveObserver(this);
}

bool ExplorerSideBarApp::Create(const EditorAppInitParas& paras) {
    SetAppType(paras._appType);
    return true;
}

void ExplorerSideBarApp::InitView(element& parent) {
    _treeView = new element_ui::TreeView(this);
    _treeView->flexShrink(1.0f);

    _searchBox = new ExplorerBox(EditorAppControlId_ExplorerBox);
    _searchBox->marginLeft(5.f);
    _searchBox->marginRight(5.f);
    _searchBox->init_view(&parent, ExplorerHintText());

    parent.addChild(_treeView);
    _treeView->SetTreeData(&ExplorerModel::Singleton().TreeData());

    ExplorerModel::Singleton().AddObserver(this);
    UpdateHint();

    // Shell icons for the tree nodes share the cache used by the result list. The cache
    // calls back on the UI thread when one is merged (guarded by this app's weak pointer,
    // so a closed sidebar is never repainted).
    auto& icons = FileIconCache::Singleton();
    icons.SetScale(GetView()->get_scale());
    icons.RemoveListener(_iconListener);        // InitView may run again (re-dock)
    _iconListener = icons.AddListener(*this, [this] {
        if (nullptr != _treeView) GetView()->refresh(*_treeView);
    });

    GetView()->RegisterEventHandler(element_text_change, EditorAppControlId_ExplorerBox,
        [this](const event_para& p, event_out_para&, bool& h) {
            // Tree filter only: matches the nodes that are already loaded.
            ExplorerModel::Singleton().SetTreeFilter(ZW_UTF2W(p.text));
            h = true;
        });
    GetView()->RegisterEventHandler(key_press, EditorAppControlId_ExplorerBox,
        [this](const event_para& p, event_out_para&, bool& h) {
            if (p.lp == (int64_t)key_code::escape) {
                GetView()->SetControlValue(EditorAppControlId_ExplorerBox, std::string());
                ExplorerModel::Singleton().SetTreeFilter(std::wstring());
                h = true;
            }
        });

    // The tree is the primary surface, so load the roots from here instead of
    // waiting for the body app to be opened. The search service itself is only
    // started by the first query.
    ExplorerModel::Singleton().EnsureLoaded();
}

void ExplorerSideBarApp::UpdateHint() {
    if (nullptr == _searchBox) return;
    _searchBox->set_hint(ExplorerHintText());
}

bool ExplorerSideBarApp::CheckFavoriteTarget(element_ui::TreeBaseItem* item) {
    auto& model = ExplorerModel::Singleton();
    if (nullptr == item || !model.IsFavoriteNode(item)) return true;

    const std::wstring path = model.PathOfItem(item);
    if (path.empty()) return true;
    if (INVALID_FILE_ATTRIBUTES != ::GetFileAttributesW(path.c_str())) return true;

    LOG(WARNING) << "Explorer: favourite target is gone (" << ::GetLastError()
                 << "): " << ZW_W2UTF(path);
    infotip::show(*GetView(), GetView()->get_region().center(),
                  PR_STR(PR_STR_MSG_FAVORITE_MISSING));
    return false;
}

void ExplorerSideBarApp::PromptAddFavoritePath() {
    auto* dialog = new basic_dialog(GetView());
    dialog->dialog_item_click([this](int64_t btn_id, std::string& text) {
        if (btn_id != common_control_ok) return;

        const std::wstring path = NormalizeFavoritePath(text);
        if (path.empty()) return;

        const DWORD attr = ::GetFileAttributesW(path.c_str());
        if (INVALID_FILE_ATTRIBUTES == attr) {
            LOG(WARNING) << "Explorer: favourite path is invalid (" << ::GetLastError()
                         << "): " << ZW_W2UTF(path);
            infotip::show(*GetView(), GetView()->get_region().center(),
                          PR_STR(PR_STR_MSG_INVALID_PATH));
            return;
        }

        ExplorerModel::Singleton().AddToFavorites({ path });
    });
    basic_dialog::show_dialog(dialog, { button_ok | button_cancel | button_edit,
                                        PR_STR(PR_STR_EXPLORER_ADD_FAVORITE_PATH), "",
                                        { "", "C:\\folder_or_file" } });
}

void ExplorerSideBarApp::OnSearchTreeChanged() {
    if (nullptr == _treeView) return;

    auto& model = ExplorerModel::Singleton();
    const uint64_t t0 = ::GetTickCount64();
    // Re-binding the same TreeData drops dangling selections left by Reset().
    _treeView->SetTreeData(&model.TreeData());
    UpdateHint();
    const uint64_t t1 = ::GetTickCount64();
    const float docWidth = _treeView->MeasureDocWidth();   // O(n) caption pass
    const uint64_t t2 = ::GetTickCount64();
    LOG(INFO) << "[Explorer/timing] treeBind=" << (t1 - t0) << "ms docWidth=" << (t2 - t1)
              << "ms width=" << docWidth;

    GetView()->refresh(*_treeView);
}

void ExplorerSideBarApp::OnSearchTreeRefreshed() {
    if (nullptr == _treeView) return;
    UpdateHint();
    GetView()->refresh(*_treeView);
}

void ExplorerSideBarApp::OnSearchStateChanged(int /*state*/) {
    UpdateHint();
    GetView()->refresh();
}

void ExplorerSideBarApp::OnSearchRevealItem(element_ui::TreeBaseItem* item) {
    if (nullptr == _treeView || nullptr == item) return;

    _treeView->DoSelectItem(item, TRUE);

    // Scroll the row into view (TreeView::MakeVisable and TreeData::MakeItemVisable are
    // both commented out in this fork). GetItemRect returns absolute document coordinates
    // - the item iterator keeps _viewPort at 0 - so the row index is rc.top / lineHeight;
    // adding the current scroll line (as this did before) overshot by exactly the scroll
    // offset and left a deeply nested folder off screen.
    auto& data = ExplorerModel::Singleton().TreeData();
    rect  rc;
    if (data.GetItemRect(item, rc)) {
        const float lineHeight =
            _treeView->GetItemHeight() > 0.f ? _treeView->GetItemHeight() : 20.f;
        const float pageHeight =
            _treeView->get_region().height() - _treeView->get_h_scroll_width();
        const int pageRows = (int)std::floor(pageHeight / lineHeight);
        const int row      = (int)std::lround(rc.top / lineHeight);
        const int rows     = std::max(1, (int)std::lround(rc.height() / lineHeight));
        const int first    = _treeView->get_v_scroll_line();

        // Only move when the row is outside the visible page, and keep two rows of
        // context on the side we scrolled towards (same rule as ListView).
        int target = first;
        if (row < first) {
            target = row - 2;
        } else if (pageRows > 0 && row + rows > first + pageRows) {
            target = row - pageRows + rows + 2;
        }
        if (target < 0) target = 0;
        if (target != first) _treeView->set_v_line(target);
    }
    GetView()->refresh(*_treeView);
}

// ---------------------------------------------------------------------------
// TreeViewClient
// ---------------------------------------------------------------------------
ZwReturn ExplorerSideBarApp::Notify(element_ui::TreeViewNotifyType notifyType,
                                       element_ui::TreeViewNotify& notifyItem) {
    switch (notifyType) {
    case element_ui::TreeViewNotifyType_GetItemText:
        if (notifyItem._item)
            notifyItem._rc.left = notifyItem._rc.left + 28.f;
        break;

    case element_ui::TreeViewNotifyType_LButtonDown: {
        auto* real = notifyItem._item ? notifyItem._item->GetRealItem() : nullptr;
        if (nullptr == real) break;
        auto& model = ExplorerModel::Singleton();
        // The expander area is x <= 18 for every node. A favourite's shell icon is
        // wider (it starts at 11), so a click anywhere on that icon expands it too.
        const bool favorite = model.IsFavoriteNode(real);
        const bool favoriteFolder = favorite &&
            real->GetType() == element_ui::FileDirTreeItemType_Dir;
        const float left = notifyItem._rc.left - notifyItem.scroll.x;
        const bool iconHit = notifyItem._hitTestPos == 1 ||
            (favoriteFolder && notifyItem._ptCursor.x - left < 28.f);
        if (iconHit) {
            const bool hasChildren = real->GetChildList() &&
                                     real->GetChildList()->Size() > 0;
            const bool expanding = !hasChildren || !real->IsExpanded();
            notifyItem._item->SwichExpanded(notifyItem._item);
            model.SetItemExpanded(real, expanding);
            if (expanding && ExplorerModel::DirChildren_None != model.ChildrenState(real)) {
                model.EnsureChildrenLoaded(real);
            }
        }
    } break;

    case element_ui::TreeViewNotifyType_SelectItem: {
        auto& model = ExplorerModel::Singleton();
        auto* real  = notifyItem._item ? notifyItem._item->GetRealItem() : nullptr;
        // The favourites group behaves like any other node: only the expander
        // toggles it, a click on the row does nothing.
        if (model.IsFavoritesGroup(real)) break;
        // A pinned favourite can outlive its target: report that instead of
        // browsing a folder that no longer exists.
        if (!CheckFavoriteTarget(real)) break;
        model.SelectTreeItem(notifyItem._item);
        break;
    }

    case element_ui::TreeViewNotifyType_LButtonDoubleClick: {
        auto& model = ExplorerModel::Singleton();
        if (!CheckFavoriteTarget(notifyItem._item ? notifyItem._item->GetRealItem() : nullptr)) {
            break;
        }
        const std::wstring path = model.PathOfItem(notifyItem._item);
        if (path.empty()) break;
        const DWORD attr = ::GetFileAttributesW(path.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            model.EnsureChildrenLoaded(notifyItem._item->GetRealItem());
            notifyItem._item->SwichExpanded(notifyItem._item);
            model.SetItemExpanded(notifyItem._item->GetRealItem(),
                                  notifyItem._item->GetRealItem()->IsExpanded() != FALSE);
            model.SetFolder(path);
        } else {
            const std::string u8 = ZW_W2UTF(path);
            GetView()->PostTask([this, u8] {
                event_para ep(EditorAppNotify_OpenFile, 0, -1);
                ep.text = u8;
                GetView()->notify(ep);
            });
        }
        break;
    }

    default:
        return ZwReturn::ZwReturn_Fail;
    }
    return ZwReturn::ZwReturn_Success;
}

void ExplorerSideBarApp::OnContextMenu(element_ui::TreeViewNotify& notifyItem) {
    auto& model = ExplorerModel::Singleton();
    HWND  owner = GetView()->GetHostWindow();

    element_ui::TreeBaseItem* contextNode =
        notifyItem._item ? notifyItem._item->GetRealItem() : nullptr;

    // Right-clicked node plus the rest of the selection when it belongs to it.
    std::vector<element_ui::TreeBaseItem*> nodes;
    std::vector<element_ui::TreeBaseItem*> selected;
    if (nullptr != contextNode && _treeView->GetNoReferSelectItems(selected) &&
        std::find(selected.begin(), selected.end(), contextNode) != selected.end()) {
        nodes = selected;
    } else if (nullptr != contextNode) {
        nodes.push_back(contextNode);
    }

    std::vector<std::wstring> paths;
    for (auto* node : nodes) {
        const std::wstring path = model.PathOfItem(node);
        if (path.empty()) continue;
        if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    }

    std::wstring contextPath;
    if (nullptr != contextNode) contextPath = model.PathOfItem(contextNode);

    ShellMenuOptions options;
    options.allowExpandCollapse = true;
    // The favourites group also accepts a directory or file path typed by hand.
    options.allowAddFavoritePath = model.IsFavoritesGroup(contextNode);
    if (1 == paths.size()) {
        const DWORD attr = ::GetFileAttributesW(paths.front().c_str());
        const bool isDir = (INVALID_FILE_ATTRIBUTES != attr) && (attr & FILE_ATTRIBUTE_DIRECTORY);
        // "Open" is the shell action for any single item; opening it in the
        // editor only applies to a file.
        options.allowOpen = true;
        options.allowOpenInEditor = !isDir;
    }
    // Files and folders can be pinned; entries already inside the favourites group
    // offer removal instead.
    if (!paths.empty()) {
        bool anyFavorite = false;
        for (const auto& p : paths)
            if (model.IsFavorite(p)) { anyFavorite = true; break; }
        options.allowAddToFavorites      = !anyFavorite;
        options.allowRemoveFromFavorites = anyFavorite;
    }
    // A single favourite row can be given a different caption.
    options.allowRenameFavorite = (1 == paths.size()) && model.IsFavoriteNode(contextNode);

    POINT pt = { 0, 0 };
    ::GetCursorPos(&pt);
    const ShellMenuResult result = ShowFileContextMenu(owner, paths, contextPath, pt, options);

    switch (result.cmd) {
    case ShellMenuCmd_AddToFavorites:
        AddSelectionToFavorites(GetView(), paths);
        return;
    case ShellMenuCmd_RenameFavorite: {
        if (paths.empty()) return;
        const std::wstring path = paths.front();
        // Prefilled with the caption that is showing now, so confirming an unchanged
        // alias keeps it instead of falling back to the leaf name.
        PromptFavoriteName(GetView(), model.FavoriteCaption(path), [path](const std::wstring& name) {
            ExplorerModel::Singleton().SetFavoriteAlias(path, name);
        });
    }
        return;
    case ShellMenuCmd_AddFavoritePath:
        PromptAddFavoritePath();
        return;
    case ShellMenuCmd_RemoveFromFavorites:
        model.RemoveFromFavorites(paths);
        return;
    case ShellMenuCmd_Open:
        // Shell default action: the registered app for a file, Explorer for a folder.
        ShellOpenPath(paths.front());
        break;
    case ShellMenuCmd_OpenInEditor: {
        if (!paths.empty()) {
            const std::string u8 = ZW_W2UTF(paths.front());
            GetView()->PostTask([this, u8] {
                event_para ep(EditorAppNotify_OpenFile, 0, -1);
                ep.text = u8;
                GetView()->notify(ep);
            });
        }
    } break;
    case ShellMenuCmd_CopyPath:
        CopyMenuText(owner, JoinMenuPaths(paths, false));
        break;
    case ShellMenuCmd_CopyFileName:
        CopyMenuText(owner, JoinMenuPaths(paths, true));
        break;
    case ShellMenuCmd_ExpandAll:
        model.ExpandAll(true);
        break;
    case ShellMenuCmd_CollapseAll:
        model.ExpandAll(false);
        break;
    default:
        break;
    }

    if (result.shellInvoked) model.RefreshAfterShellAction();
}

void ExplorerSideBarApp::DrawTreeItem(context const& ctx,
                                         const element_ui::TreeViewNotify& notifyItem) {
    if (!notifyItem._item) return;

    auto* pItem   = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
    auto& fontMgr = DWriteFontMgr::Singleton();
    rect  rc(notifyItem._rc);

    const bool isDir = (pItem->GetType() == element_ui::FileDirTreeItemType_Dir ||
                        pItem->GetType() == element_ui::FileDirTreeItemType_Disk);
    const bool hasChildren = pItem->_childList && pItem->_childList->Size() > 0 &&
                             pItem->_childList->_childLogicHeight > 0;
    const bool expanded = hasChildren && pItem->IsExpanded();
    // Folders that are known to be empty get no expand glyph at all (files never
    // show one either).
    const bool canExpand =
        isDir && (hasChildren || ExplorerModel::DirChildren_None !=
                                      ExplorerModel::Singleton().ChildrenState(pItem));

    if (canExpand) {
        const int val = expanded ? IcoFontIds::TriangleDown : IcoFontIds::TriangleRight;
        ctx.canvas.SetColor(rgb(190, 190, 190));
        fontMgr.DrawIcoFont(ctx, { rc.left + 2.f, rc.bottom - 1.f }, val);
    }

    // Shell icon of the node (same cache as the result list). Drives get the
    // volume icon, directories the folder icon, files the icon of their type.
    std::wstring caption = ZW_UTF2W(pItem->_text);
    auto&        model   = ExplorerModel::Singleton();
    constexpr float kTreeIconSize = 16.f;
    const float     iconTop = rc.top + (rc.height() - kTreeIconSize) * 0.5f;

    // The favourites group is a synthetic root with no path: use a conspicuous
    // yellow star instead of the shell's Favorites folder icon.
    if (model.IsFavoritesGroup(notifyItem._item)) {
        const rect iconRc{ rc.left + 11.f, iconTop,
                           rc.left + 11.f + kTreeIconSize, iconTop + kTreeIconSize };
        ctx.canvas.SetColor(rgba(255, 200, 0, 255));
        ctx.canvas.DrawFontIcon(icons::favorite, iconRc, 16.f);
        DrawItemCaption(ctx, rc, pItem, caption);
        return;
    }

    std::wstring key;
    if (model.IsFavoriteNode(notifyItem._item)) {
        // Flat favourite record: the caption is the full path, so resolve the icon
        // from that path (folder for directories, type icon for files).
        const std::wstring favPath = model.PathOfItem(notifyItem._item);
        key = favPath.empty() ? L"<file>" : FileIconCache::KeyForPath(favPath);
    } else if (pItem->GetType() == element_ui::FileDirTreeItemType_Disk) {
        // Roots (quick-access folders and drives): resolve the icon from the path so
        // Desktop / Pictures / a volume show their real shell icon.
        const std::wstring path = ExplorerModel::Singleton().PathOfItem(notifyItem._item);
        // A root without a path is the favourites group (handled above).
        key = path.empty() ? L"<favorites>" : FileIconCache::KeyForPath(path);
    } else {
        key = FileIconCache::KeyFor(caption, isDir);
    }

    cycfi::elements::pixmap* shellIcon = FileIconCache::Singleton().Get(key);
    if (nullptr != shellIcon) {
        const extent size = shellIcon->size();
        ctx.canvas.DrawImage(*shellIcon, { 0, 0, size.x, size.y },
                             { rc.left + 11.f, iconTop,
                               rc.left + 11.f + kTreeIconSize, iconTop + kTreeIconSize });
    } else {
        // Glyph until the shell answers (also the placeholder for empty types).
        const int glyph = isDir ? (expanded ? IcoFontIds::FolderOpen : IcoFontIds::Folder)
                                : IcoFontIds::File;
        ctx.canvas.SetColor(rgba(190, 190, 190, 190));
        fontMgr.DrawIcoFont(ctx, { rc.left + 12.5f, rc.bottom - 1.f }, glyph);
    }

    DrawItemCaption(ctx, rc, pItem, caption);
}

void ExplorerSideBarApp::DrawItemCaption(context const& ctx, const rect& rc,
                                             element_ui::TreeBaseItem* item,
                                             std::wstring& caption) {
    auto& model = ExplorerModel::Singleton();

    // The tree is the browse tree: only the sidebar's own filter marks captions.
    // The global query belongs to the result list and must not paint the tree.
    std::vector<std::pair<size_t, size_t>> hits;
    if (!model.TreeFilter().empty()) {
        FindMatchRanges(caption, model.TreeFilter(), hits);
    }

    const float textLeft = rc.left + 28.f;

    // Highlight backgrounds first, then draw the caption once. Splitting the
    // caption into measured runs made the word gaps drift, so only the
    // background is segmented now. Offsets come from the caption font so they
    // line up with the drawn text.
    for (const auto& hit : hits) {
        const float x0 = textLeft + element_ui::TreeCaptionTextWidth(caption.substr(0, hit.first));
        if (x0 > rc.right) break;
        const float x1 = x0 + element_ui::TreeCaptionTextWidth(
                                  caption.substr(hit.first, hit.second - hit.first));
        ctx.canvas.SetColor(rgba(255, 193, 7, 80));
        ctx.canvas.FillRoundRect(rect{ x0 - 1.f, rc.top + 2.f, x1 + 1.f, rc.bottom - 2.f }, 2.f);
    }

    element_ui::DrawTreeCaption(ctx, rc, textLeft, item, caption, rgb(190, 190, 190));
}

rect ExplorerSideBarApp::GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem) {
    if (!notifyItem._item) return notifyItem._rc;
    auto* pItem = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
    return element_ui::TreeCaptionRegion(notifyItem, 28.f, std::wstring(ZW_UTF2W(pItem->_text)));
}

std::string ExplorerSideBarApp::GetItemTooltip(element_ui::TreeBaseItem* item) {
    // The tree only shows leaf names and drive labels, so the tooltip carries the
    // full path. Nodes without a path (the favourites group) fall back to the
    // clipped-caption behaviour.
    const std::wstring path = ExplorerModel::Singleton().PathOfItem(item);
    return path.empty() ? std::string() : ZW_W2UTF(path);
}

std::vector<std::wstring> ExplorerSideBarApp::GetDragPaths() {
    _dragOutPaths.clear();
    std::vector<std::wstring> paths;
    if (nullptr == _treeView) return paths;

    std::vector<element_ui::TreeBaseItem*> items;
    _treeView->GetNoReferSelectItems(items);

    auto& model = ExplorerModel::Singleton();
    for (auto* item : items) {
        if (nullptr == item) continue;
        // A drive root cannot be moved or copied anywhere; the shell would only refuse (or
        // offer to create a shortcut), so it never starts a drag.
        if (element_ui::FileDirTreeItemType_Disk == item->GetType()) continue;
        // The favourites group has no path; a favourite maps to its target.
        const std::wstring path = model.PathOfItem(item);
        if (!path.empty() && PathFileExists(path.c_str())) paths.push_back(path);
    }
    // Remembered for OnDragFinished: it is the only reliable way to tell whether the drop
    // took the files away, whatever effect the target reports back.
    _dragOutPaths = paths;
    return paths;
}

element_ui::TreeBaseItem* ExplorerSideBarApp::GetDropTargetItem(
    element_ui::TreeBaseItem* hitItem, const std::vector<std::wstring>& paths) {
    if (nullptr == hitItem) return nullptr;

    auto& model = ExplorerModel::Singleton();
    const std::wstring path = model.PathOfItem(hitItem);
    // The favourites group has no path, and a favourite may point at a file.
    if (path.empty() || !PathIsDirectory(path.c_str())) return nullptr;

    // Everything already lives in this folder: the drop would be skipped, so the cursor shows
    // "forbidden" instead of offering an operation that does nothing.
    if (AreAllInFolder(paths, path)) return nullptr;

    // A folder cannot be moved into itself or into one of its own children.
    for (const auto& source : paths) {
        if (PathIsDirectory(source.c_str()) && IsSameOrInside(path, source)) return nullptr;
    }
    return hitItem;
}

bool ExplorerSideBarApp::OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                                     const std::vector<std::wstring>& paths, bool move) {
    if (nullptr == targetDirItem) return false;

    auto& model = ExplorerModel::Singleton();
    const std::wstring target = model.PathOfItem(targetDirItem);
    if (target.empty() || !PathIsDirectory(target.c_str())) return false;

    if (!MoveOrCopyFiles(paths, target, GetView()->GetHostWindow(), move)) return false;

    // Targeted update: the rows a move took away go, the dropped folders are inserted where
    // they belong. A full rebuild would collapse the tree, jump the scroll position and make
    // the whole pane flicker.
    model.ApplyDropResult(target, paths);
    return true;
}

void ExplorerSideBarApp::OnDragFinished(unsigned long effect) {
    // Only the paths that actually left the disk need anything done here. `effect` cannot be
    // used for that: a move to the desktop comes back as DROPEFFECT_NONE, and a drop into the
    // folder a node already lives in reports DROPEFFECT_MOVE although nothing moved at all
    // (MoveOrCopyFiles skips it). A copy, a no-op and a cancelled drag all leave `gone` empty.
    std::vector<std::wstring> gone;
    for (const auto& path : _dragOutPaths) {
        if (!PathFileExists(path.c_str())) gone.push_back(path);
    }
    _dragOutPaths.clear();

    LOG(INFO) << "[Explorer/drag] drag finished, effect=" << effect << " gone=" << gone.size();
    if (gone.empty()) return;

    // Targeted removal: the tree keeps its scroll position, expansion state and selection.
    // Nothing is added here - a drop inside this tree already inserted its rows in
    // OnDropFiles, and one outside it has nothing to add.
    ExplorerModel::Singleton().RemoveMovedNodes(gone);
    if (nullptr != _treeView) _treeView->Invalid();
}

} // namespace editor_app
