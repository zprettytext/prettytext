// ---------------------------------------------------------------------------
// ExplorerApp.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "ExplorerApp.h"
#include "EditorApp/editor/draw/ChromeTheme.h"

#include "../file_search/SearchFileList.h"
#include "../file_search/FileContentSearchApp.h"
#include "FileIconCache.h"
#include "SearchHighlight.h"

#include <elements/support/pixmap.hpp>
#include "ShellContextMenu.h"

#include "PrettyUtils/base/io/ArchivePath.h"
#include "PrettyUtils/base/io/ZipExtract.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"


namespace editor_app {

namespace {

// The content search app is shared by every Explorer tab: its result set may only be fed
// by one enumeration, so the running one is kept here (any view can stop it).
std::mutex                  g_contentSearchMtx;
std::shared_ptr<ZwFileFind> g_contentFinder;
std::atomic<bool>           g_contentSearchBusy{ false };

std::wstring LeafName(const std::wstring& path) {
    const size_t s = path.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? path : path.substr(s + 1);
}

// Drops the surrounding spaces and quotes a pasted path usually carries.
std::wstring TrimPath(const std::wstring& path) {
    static const wchar_t* trims = L" \t\r\n\"'";
    const size_t first = path.find_first_not_of(trims);
    if (std::wstring::npos == first) return std::wstring();
    return path.substr(first, path.find_last_not_of(trims) - first + 1);
}

FILETIME ToFileTime(int64_t mtime) {
    FILETIME ft{};
    ft.dwLowDateTime = (DWORD)(mtime & 0xFFFFFFFF);
    ft.dwHighDateTime = (DWORD)((mtime >> 32) & 0xFFFFFFFF);
    return ft;
}

// Recognises the synthetic ".." row (defined further down with the ListViewClient
// helpers). Declared here because RebuildList() skips it when restoring the selection.
bool IsParentLink(const search_file_info_item* it);

// Fills one materialized row from an entry (shared by full rebuilds and row patches).
void MakeRow(search_file_info_item* it, const FileEntry& e) {
    const std::wstring name = LeafName(e.path);
    it->_find_count    = 0;
    it->_file_size     = (unsigned)e.size;
    it->_modify_time   = ToFileTime(e.mtime);
    it->_fileNameOffset = (int)(e.path.size() - name.size());
    it->_isDir         = e.IsDir();
    ::memcpy(it->_path, e.path.c_str(), (e.path.size() + 1) * sizeof(wchar_t));
}

// Row of `path` in the materialized list, -1 when it is not shown (filtered out or gone).
int FindRowByPath(element_ui::ListData* data, const std::wstring& path) {
    if (nullptr == data) return -1;
    const int count = data->GetItemCount();
    for (int row = 0; row < count; ++row) {
        auto* it = (const search_file_info_item*)data->GetItemList().GetItemByPosition(row);
        if (nullptr == it || IsParentLink(it)) continue;
        if (0 == ::_wcsicmp(it->_path, path.c_str())) return row;
    }
    return -1;
}

} // namespace

namespace {

// Header clicks in results mode are served by the index (the service sorts the
// whole result set), so only the arrow state changes locally; browse mode keeps
// the local in-memory sort.
class ExplorerListData : public element_ui::ListData {
public:
    // Returns true when the owner handled the click (no local reordering).
    std::function<bool(int, element_ui::SortState)> onServerSort;

    void SortItemByIndex(int index, element_ui::SortState state) override {
        const auto& heads = GetHeads();
        if (index < 0 || index >= (int)heads.size()) return;

        if (onServerSort && onServerSort(index, state)) {
            auto next = heads;
            for (int i = 0; i < (int)next.size(); ++i)
                next[i].sortState = (i == index) ? state : element_ui::SortState::None;
            SetHeads(next);
            return;
        }
        element_ui::ListData::SortItemByIndex(index, state);
    }
};

// Header column keys. They are stable across add/remove/reorder; the visible
// caption (ListHeaderItem::name) is localized and must not be used as an id.
constexpr char kColName[]     = "name";
constexpr char kColPath[]     = "path";
constexpr char kColSize[]     = "size";
constexpr char kColModified[] = "modified";

// In-memory header-layout names. Saving/restoring is width-only and matched by
// column key, so the browse (no path column) and results (with path) layouts are
// independent and survive mode switches.
constexpr char kLayoutBrowse[]  = "explorer.browse";
constexpr char kLayoutResults[] = "explorer.results";

// Preview split: narrowest preview pane, and the room the list keeps when the splitter is
// dragged. Below their sum there is no place for a preview and the file opens in a tab.
constexpr float kPreviewMinWidth = 260.f;
constexpr float kListMinWidth    = 320.f;

// Header column -> server sort key (see PrettyTextSrvClient::Query).
uint32_t SortKeyOfColumn(const std::string& key, element_ui::SortState state) {
    const bool desc = (state == element_ui::SortState::Desc);
    if (key == kColPath)     return desc ? 7u : 6u;   // full path desc / asc
    if (key == kColSize)     return desc ? 1u : 2u;   // size desc / asc
    if (key == kColModified) return desc ? 3u : 4u;   // modified desc / asc
    return desc ? 5u : 0u;                           // name desc / asc
}

// Browse mode sorts the in-memory folder list; its path column is absent, so the
// model's column indexes are name/size/modified.
int BrowseSortColumn(const std::string& key) {
    if (key == kColSize)     return 2;
    if (key == kColModified) return 3;
    return 0;
}

element_ui::ListHeaderItem MakeHead(const char* key, const std::string& name,
                                    float width, bool isPercent, float maxWidth) {
    element_ui::ListHeaderItem head{};
    head.key       = key;
    head.name      = name;
    head.width     = width;
    head.isPercent = isPercent;
    head.maxWidth  = maxWidth;
    return head;
}

element_ui::ListHeaderItem MakePathHead() {
    return MakeHead(kColPath, PR_STR(PR_STR_LIST_FOLDER), 36.f, true, 1000.f);
}

std::vector<element_ui::ListHeaderItem> DefaultHeads(bool showPath) {
    std::vector<element_ui::ListHeaderItem> heads;
    heads.push_back(MakeHead(kColName, PR_STR(PR_STR_LIST_NAME), 34.f, true, 1000.f));
    if (showPath) heads.push_back(MakePathHead());
    heads.push_back(MakeHead(kColSize, PR_STR(PR_STR_LIST_SIZE), 10.f, true, 120.f));
    heads.push_back(MakeHead(kColModified, PR_STR(PR_STR_LIST_MODIFY_TIME), 20.f, true, 125.f));
    heads.front().sortState = element_ui::SortState::Asc;   // default order: name asc
    return heads;
}

// Document-tab icon of the explorer: the shell's own "This PC" icon, so the tab
// matches what Windows shows in Explorer and the Start menu. The font glyph is
// kept as the fallback for the (unlikely) case the shell has no stock icon.
cycfi::elements::pixmap* ThisPcIcon() {
    static std::unique_ptr<cycfi::elements::pixmap> icon = [] {
        SHSTOCKICONINFO info{};
        info.cbSize = sizeof(info);
        if (FAILED(::SHGetStockIconInfo(SIID_DESKTOPPC, SHGSI_ICON | SHGSI_LARGEICON, &info))) {
            return std::unique_ptr<cycfi::elements::pixmap>();
        }
        auto pm = std::make_unique<cycfi::elements::pixmap>((void*)info.hIcon, 1.f);
        ::DestroyIcon(info.hIcon);
        if (nullptr == pm->surface()) {
            return std::unique_ptr<cycfi::elements::pixmap>();
        }
        return pm;
    }();
    return icon.get();
}
} // namespace

// Root element of the app. A plain v_layout returns no tab title, so override
// get_cmd() to label the document tab (yoga_tab reads get_cmd_id::title). The
// index state ("index not ready" / "index service off") is tooltip-only: the tab
// title stays short so the tab keeps its measured width and is never elided.
class ExplorerRoot : public v_layout {
public:
    std::wstring _suffix;
    std::any get_cmd(get_cmd_id cmd) const override {
        if (cmd == get_cmd_id::title) {
            return ZW_UTF2W(PR_STR(PR_STR_APP_EXPLORER));
        }
        if (cmd == get_cmd_id::tooltip) {
            return ZW_UTF2W(PR_STR(PR_STR_APP_EXPLORER)) + _suffix;
        }
        if (cmd == get_cmd_id::tab_menu) return (int64_t)ElementUIId_DocTabAppMenu;
        // Document-tab icon, same contract as EditorView::get_cmd for other apps.
        if (cmd == get_cmd_id::has_icon) return true;
        if (cmd == get_cmd_id::icon) {
            if (auto* pm = ThisPcIcon()) return reinterpret_cast<intptr_t>(pm);
            return intptr_t{};
        }
        if (cmd == get_cmd_id::icon_id) return int64_t(icons::my_computer);
        return v_layout::get_cmd(cmd);
    }
};

namespace {

// 2769460 -> "2,769,460"
std::string Thousands(uint64_t v) {
    std::string s = std::to_string(v);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}

// Human-readable file size (binary units, 1 KB = 1024 B):
//   < 1024 B      : integer bytes          (0 B, 512 B)
//   value < 10   : 2 decimals             (1.23 MB)
//   10 <= v < 100 : 1 decimal             (12.1 KB)
//   value >= 100 : integer                (120 KB)
// Trailing zeros are removed (1.50 MB -> 1.5 MB, 1.00 KB -> 1 KB).
std::string FormatFileSize(uint64_t bytes) {
    if (bytes < 1024ull) return std::to_string(bytes) + " B";

    static const char* const kUnits[] = { "KB", "MB", "GB", "TB", "PB" };
    double value = (double)bytes / 1024.0;
    int    unit  = 0;
    while (value >= 1024.0 && unit < (int)(sizeof(kUnits) / sizeof(kUnits[0])) - 1) {
        value /= 1024.0;
        ++unit;
    }

    const int decimals = (value < 10.0) ? 2 : (value < 100.0 ? 1 : 0);
    char      number[64] = { 0 };
    ::sprintf_s(number, "%.*f", decimals, value);

    std::string text(number);
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
    }
    return text + " " + kUnits[unit];
}

} // namespace

namespace {

// Small icon switch between the browse (list) and search result views.
class ExplorerViewButton : public element {
public:
    explicit ExplorerViewButton(std::function<void()> onClick) : _onClick(std::move(onClick)) {}
    view_limits limits(context const&) const override {
        return { { 30.f, 25.f }, { 30.f, 25.f } };
    }
    int mouse_interact() const override { return mouse_click; }
    void set_icon(uint32_t icon) {
        if (icon == _icon) return;
        _icon = icon;
        if (_view) _view->refresh(*this);
    }
    void draw(context const& ctx) override {
       /* ctx.canvas.SetColor(rgba(120, 120, 120, 255));
        ctx.canvas.DrawRoundRect(_region, 3.0f);*/
        ctx.canvas.SetColor(rgba(200, 200, 200, 255));
        ctx.canvas.DrawFontIcon(_icon, _region, 18.f);
    }
    bool click(context const& ctx, mouse_button btn) override {
        if (btn.down && btn.state == mouse_button::left) {
            if (_onClick) _onClick();
            return true;
        }
        return false;
    }
    view* _view = nullptr;

private:
    uint32_t              _icon = icons::list_view;
    std::function<void()> _onClick;
};

// Splitter between the list and the preview pane: a drag box whose own width is the room
// the preview takes, dragged from its left edge. Both sides keep a minimum, recomputed from
// the page width on every drag. drag_box's own cap (parent width - max_size) is switched off
// with max_size 0: on a page narrower than that cap it would drive the width negative and
// keep re-laying out.
class ExplorerPreviewSplitter : public drag_box {
public:
    explicit ExplorerPreviewSplitter(element* subject)
        : drag_box(drag_box::Left)
    {
        paddingLeft(3.f);
        addChild(subject);
        // Same tone as the list header band, so the splitter reads as part of the column
        // separators instead of a floating grip.
        set_color(rgba(60, 61, 62, 255));
        set_cmd(set_cmd_id::max_size, 0.f);
    }

    void drag(context const& ctx, mouse_button btn) override
    {
        const element* parent = get_parent();
        const float page = (nullptr != parent) ? parent->get_region().width() : 0.f;

        // Same scheme as drag_box::drag: the width grows while the left edge moves left.
        float newWidth = _drag_start.x - btn.pos.x + _save_size;
        if (page > 0.f) {
            const float maxWidth = std::max(kPreviewMinWidth, page - kListMinWidth);
            newWidth = std::min(newWidth, maxWidth);
        }
        newWidth = std::max(newWidth, kPreviewMinWidth);

        width(newWidth);
        ctx.view.layout(get_parent(), false);
    }
};

// Search box with a placeholder (the inner edit box is protected in the base).
class ExplorerBodyBox : public element_ui::dropdown_editbox {
public:
    explicit ExplorerBodyBox(int64_t id) : element_ui::dropdown_editbox(id) {}
    void set_hint(const std::string& text) {
        if (nullptr == _box) return;
        _box->set_placeholder(text);
        if (_box->get_text().empty()) _box->set_text("");
    }
};

} // namespace

ExplorerApp::ExplorerApp(view* view_) : BaseApp(view_) {
    auto* listData = new ExplorerListData();
    _listData = listData;
    _listView = new element_ui::ListView(_listData);
    _listData->SetListView(_listView);
    _listView->SetListData(_listData);
    _listView->SetListViewClient(this);

    listData->onServerSort = [this](int column, element_ui::SortState state) -> bool {
        auto& model = ExplorerModel::Singleton();
        const std::string key = ColumnKey(column);
        if (!model.IsSearchView()) {
            // Browse mode: sort the folder listing in the model (the ".." row stays on top) and
            // let the list be rebuilt from it, instead of reordering the widget's own items.
            model.SortList(BrowseSortColumn(key), state == element_ui::SortState::Desc);
            return true;
        }
        model.SetSort(SortKeyOfColumn(key, state));
        return true;
    };

    _listData->SetHeads(DefaultHeads(ExplorerModel::Singleton().IsSearchView()));
}

bool ExplorerApp::ApplyColumns() {
    if (nullptr == _listData || nullptr == _listView) return false;

    const bool showPath = ExplorerModel::Singleton().IsSearchView();
    const bool hasPath  = _listData->FindColumn(kColPath) >= 0;
    if (showPath == hasPath) return false;

    // Save the layout we are leaving before adding/removing the path column.
    _listData->SaveHeaderLayout(hasPath ? kLayoutResults : kLayoutBrowse);

    // Preserve the semantic sort column across the index shift.
    std::string sortedKey;
    element_ui::SortState sortedState = element_ui::SortState::None;
    for (const auto& head : _listData->GetHeads()) {
        if (head.sortState == element_ui::SortState::None) continue;
        sortedKey   = head.key.empty() ? head.name : head.key;
        sortedState = head.sortState;
        break;
    }

    // Path is inserted after Name in results mode; browse mode removes it. The
    // column set changes (indices shift), which the renderers handle by key.
    if (showPath) _listData->AddColumn(MakePathHead(), 1);
    else          _listData->RemoveColumn(kColPath);

    // Restore the width layout saved for the target mode. On the first visit the
    // defaults are used: the previous mode's visible widths may sum to 100% without
    // the path column, so carrying them over would push the total past the viewport.
    if (!_listData->RestoreHeaderLayout(showPath ? kLayoutResults : kLayoutBrowse))
        _listData->SetHeads(DefaultHeads(showPath));

    for (auto& head : _listData->Heads())
        head.sortState = element_ui::SortState::None;

    const int sortedIndex = sortedKey.empty() ? -1 : _listData->FindColumn(sortedKey);
    if (sortedIndex >= 0) {
        _listData->Heads()[sortedIndex].sortState = sortedState;
    } else {
        // The previous sort column is not part of this mode (path is results-only):
        // a name-ascending header matches the browse list's order.
        const int nameIndex = _listData->FindColumn(kColName);
        if (nameIndex >= 0) _listData->Heads()[nameIndex].sortState = element_ui::SortState::Asc;
    }

    const float width = _listView->get_region().width();
    if (width > 0.f) _listData->CalculateColumnWidths(width);
    // A new column set (path added/removed) defaults to visible: keep the preview's name-only
    // list intact, since the pane may stay open (a dirty preview refuses the close).
    if (nullptr != _preview && _preview->IsOpen()) SetListNameOnly(true);
    return true;
}

std::string ExplorerApp::ColumnKey(int column) const {
    if (nullptr == _listData) return {};
    const auto& heads = _listData->GetHeads();
    if (column < 0 || column >= (int)heads.size()) return {};
    return heads[column].key.empty() ? heads[column].name : heads[column].key;
}

void ExplorerApp::UpdateAddressBar() {
    if (nullptr == _addressBar) return;

    auto& model = ExplorerModel::Singleton();
    std::wstring text = model.SelectedItem();
    if (text.empty() && !model.IsSearchView()) text = model.CurrentFolder();
    if (text == _addressText) return;

    _addressText = text;
    _addressBar->set_text(ZW_W2UTF(text));
    GetView()->refresh(*_addressBar);
}

ExplorerApp::~ExplorerApp() {
    // The pane belongs to the view tree that is about to be destroyed: delete its app
    // first, so nothing of it outlives its view. Unsaved edits were already settled when
    // the tab was closed (CanCloseNow), so this does not ask.
    if (nullptr != _preview) _preview->Hide();
    CleanupPreviewCopy();
    DropDragCopy();
    // Drop the icon callback before the widgets go away; the cache also skips an entry whose
    // owner is gone, so the two together cannot repaint a closed tab.
    FileIconCache::Singleton().RemoveListener(_iconListener);
    // A content search this view started enumerates on a worker: stop it instead of
    // letting it keep feeding the shared app after the tab is gone.
    StopContentSearch();
    // If the worker ended while this view was being torn down its completion already
    // cleared the gate; clear it again so a later file-search tab is not gated by a
    // dead host's predicate.
    if (auto* contentApp = dynamic_cast<FileContentSearchApp*>(
            AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch))) {
        contentApp->SetStatusForegroundGate(nullptr);
    }
    ExplorerModel::Singleton().RemoveObserver(this);
}

bool ExplorerApp::Create(const EditorAppInitParas& paras) {
    SetAppType(paras._appType);
    BuildLayout();
    ExplorerModel::Singleton().AddObserver(this);

    GetView()->RegisterEventHandler(
        element_text_change, EditorAppControlId_ExplorerBodySearch,
        [this](const event_para& p, event_out_para&, bool& h) {
            if (_suppressBoxChange) return;
            ApplySearchText(ZW_UTF2W(p.text));
            h = true;
        });

    GetView()->RegisterEventHandler(
        key_press, EditorAppControlId_ExplorerBodySearch,
        [this](const event_para& p, event_out_para&, bool& h) {
            auto& model = ExplorerModel::Singleton();
            if (p.lp == (int64_t)key_code::enter || p.lp == (int64_t)key_code::kp_enter) {
                std::string t;
                GetView()->GetControlValue(EditorAppControlId_ExplorerBodySearch, t);
                const std::wstring text = ZW_UTF2W(t);
                if (IsContentSearchText(text)) {
                    // "/text": search the file contents of the current folder.
                    StartContentSearch(text.substr(1));
                } else if (model.IsSearchView()) {
                    model.RunSearch(text, true);
                } else {
                    // Browsing: a full path typed in the box navigates to that folder.
                    const std::wstring path = TrimPath(text);
                    if (!path.empty() && ::PathIsDirectoryW(path.c_str())) {
                        // Deferred: BrowseTo resets the list while the key event is still on
                        // the stack.
                        GetView()->PostTask([this, path] {
                            ExplorerModel::Singleton().BrowseTo(path);
                        });
                    }
                }
                h = true;
            } else if (p.lp == (int64_t)key_code::escape) {
                if (_contentMode) StopContentSearch();
                // The address bar already shows the folder, so the box only ever holds text the
                // user typed: Escape clears it in both modes.
                SetSearchText(std::wstring());
                model.SetListFilter(std::wstring());
                if (model.IsSearchView()) model.RunSearch(std::wstring());
                h = true;
            }
        });
    return true;
}

bool ExplorerApp::IsContentSearchText(const std::wstring& text) {
    return !text.empty() && text[0] == L'/';
}

void ExplorerApp::ApplySearchText(const std::wstring& text) {
    auto& model = ExplorerModel::Singleton();
    _contentMode = IsContentSearchText(text);
    // A content query filters nothing: the folder listing stays visible until Enter runs
    // the search. Plain text filters the browse list by name (index query in results mode).
    // A full path typed while browsing is a navigation target (Enter browses it), not a
    // name filter. The box no longer mirrors the folder: the address bar does that.
    const bool showsFolder = !model.IsSearchView() && text == model.CurrentFolder();
    model.SetListFilter((_contentMode || showsFolder) ? std::wstring() : text);
    if (!_contentMode && model.IsSearchView()) model.RunSearch(text);
    UpdateMainStatusText();
}

void ExplorerApp::StopContentSearch() {
    // Only the EXIT flag is touched: the worker owns the enumeration and the content app.
    std::shared_ptr<ZwFileFind> finder;
    {
        std::lock_guard<std::mutex> lk(g_contentSearchMtx);
        finder = g_contentFinder;
    }
    if (finder) finder->SetExitFlag(TRUE);
}

void ExplorerApp::StartContentSearch(const std::wstring& query) {
    // The shared content app holds one result set and a running worker reads its buffers, so
    // a search in flight is stopped first: the next Enter starts the new query.
    if (g_contentSearchBusy.load()) {
        StopContentSearch();
        return;
    }

    auto& model = ExplorerModel::Singleton();
    const std::wstring folder = model.CurrentFolder();
    if (query.empty()) {
        infotip::show(*GetView(), GetView()->get_region().center(),
                      PR_STR(PR_STR_MSG_SEARCH_CONTENT_NULL));
        return;
    }
    if (folder.empty() || !PathIsDirectoryW(folder.c_str())) {
        LOG(WARNING) << "Explorer: content search has no folder, current='"
                     << ZW_W2UTF(folder) << "'"
                     << (folder.empty() ? "" : " (not a directory)");
        infotip::show(*GetView(), GetView()->get_region().center(),
                      PR_STR(PR_STR_MSG_INVALID_PATH));
        return;
    }

    auto* contentApp = dynamic_cast<FileContentSearchApp*>(
        AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
    if (nullptr == contentApp) {
        LOG(ERROR) << "Explorer: content search app is unavailable";
        return;
    }

    FileSearchParas paras;
    paras.folder              = ZW_W2UTF(folder);
    paras.contentFilter       = ZW_W2UTF(query);
    paras.isSkipBin           = true;
    // This view enumerates the folder itself and calls OnFindFile per file (the same way
    // the file search tab feeds the app), so no internal queue thread is needed.
    paras.isStartContentSearchThread = false;
    contentApp->SetSearchParas(paras);   // clears the previous result set

    auto finder = std::make_shared<ZwFileFind>();
    finder->AddDir(folder.c_str());
    {
        std::lock_guard<std::mutex> lk(g_contentSearchMtx);
        g_contentFinder = finder;
    }
    g_contentSearchBusy.store(true);

    // Per-file progress on the status bar is published only while this view still owns
    // the info slot (the shared app otherwise keeps its legacy always-publish for the
    // file-search tab). The gate is read on the UI thread by OnFindFile's posted task.
    contentApp->SetStatusForegroundGate(
        [] { return ExplorerModel::Singleton().BodyForeground(); });

    LOG(INFO) << "Explorer: content search '" << ZW_W2UTF(query) << "' in "
              << ZW_W2UTF(folder);

    // The hits land in the app's own document (bottom panel shows them); select that panel.
    {
        event_para ep(EditorAppNotify_SetBottomTabViewSelectItem, 0, 0, 0);
        GetView()->notify(ep);
    }

    std::thread([finder, contentApp] {
        finder->_findCallback =
            [contentApp](std::wstring& dir, WIN32_FIND_DATA* data, int) -> intptr_t {
            if (nullptr != data) contentApp->OnFindFile(dir, *data);
            return 0;
        };
        finder->DoFind(TRUE);           // recursive; the EXIT flag stops it early
        {
            std::lock_guard<std::mutex> lk(g_contentSearchMtx);
            if (g_contentFinder == finder) g_contentFinder.reset();
        }
        g_contentSearchBusy.store(false);
        // Release the progress gate (a later file-search tab must not be gated by this
        // run) and mirror the file-search tab: per-file status updates end back at
        // "ready" - but only while the Explorer view still owns the info slot, so a
        // background completion never overwrites another tab's status.
        TaskManager::Singleton().PostUITask([contentApp] {
            contentApp->SetStatusForegroundGate(nullptr);
            if (ExplorerModel::Singleton().BodyForeground()) {
                element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info,
                                                                  PR_STR(PR_STR_STATUS_READY));
            }
        });
    }).detach();
}

void ExplorerApp::UpdateViewButton() {
    if (nullptr == _viewButton) return;
    auto* button = (ExplorerViewButton*)_viewButton;
    // The icon shows the mode that is currently displayed: list/browse or search.
    button->set_icon(ExplorerModel::Singleton().IsSearchView() ? icons::search2
                                                                  : icons::list_view);
}

void ExplorerApp::SetSearchText(const std::wstring& text) {
    if (nullptr == _searchBox) return;
    _contentMode = IsContentSearchText(text);
    _suppressBoxChange = true;
    GetView()->SetControlValue(EditorAppControlId_ExplorerBodySearch, ZW_W2UTF(text));
    _suppressBoxChange = false;
}

// Keeps the box in sync when the model changes mode on its own (leaving results
// mode and going back to browsing clears the query).
void ExplorerApp::SyncSearchText() {
    if (nullptr == _searchBox) return;
    auto& model = ExplorerModel::Singleton();
    const bool  searching     = model.IsSearchView();
    const bool  browsing      = !searching;
    const bool  enteredSearch = searching && !_wasSearchView;
    const std::wstring& folder = model.CurrentFolder();

    // Leaving the search view, or switching to another folder, clears the box: the address
    // bar below already shows the folder, so the box only carries what the user typed.
    const bool switched = browsing && (_wasSearchView || folder != _browseFolder);
    // Remember the new state first: SetListFilter() below notifies and re-enters this function.
    _wasSearchView = searching;
    if (browsing) _browseFolder = folder;

    if (switched) {
        SetSearchText(std::wstring());
        model.SetListFilter(std::wstring());
    }

    std::string current;
    GetView()->GetControlValue(EditorAppControlId_ExplorerBodySearch, current);

    if (browsing) {
        // Typing in the box still filters the folder listing (that is what it is for); a
        // full path typed to navigate is not a filter.
        const std::wstring typed = ZW_UTF2W(current);
        if (!current.empty() && typed != folder) {
            model.SetListFilter(_contentMode ? std::wstring() : typed);
        }
    } else if (enteredSearch && current.empty()) {
        // Switching back to the search view restores the last keyword. Only on the transition:
        // doing it on every notification would refill the box right after the user cleared it.
        const std::wstring& last =
            model.ResultQuery().empty() ? model.LastSearch() : model.ResultQuery();
        SetSearchText(last);
    }
}

void ExplorerApp::BuildLayout() {
    auto* root = new ExplorerRoot;
    
    _rootEl = root;

    // Column header (Name / Size / Modified) above the rows; the combo takes the
    // remaining height and the list grows inside it.
    // Everything-style search box on top of the document tab, with a view switch
    // button on its left (browse <-> search).
    auto* topRow = new h_layout;
    topRow->marginLeft(3.f);
    topRow->marginRight(3.f);
    //topRow->marginTop(6.f);
    //topRow->marginBottom(4.f);
    auto* viewButton = new ExplorerViewButton([this] {
        // Defer the switch until the click dispatch has unwound: doing it inside
        // the mouse event refreshed the view mid-click (extra frame/flicker).
        TaskManager::Singleton().PostUITask([this] {
            auto& model = ExplorerModel::Singleton();
            if (model.IsSearchView()) {
                model.ToggleView();          // back to browsing the current folder
            } else {
                // Browse -> results: query what is typed in the box, or the last keyword when
                // the box is empty. It shows the current folder while browsing, which is not a
                // keyword. With no keyword at all this shows the whole index.
                std::string text;
                GetView()->GetControlValue(EditorAppControlId_ExplorerBodySearch, text);
                std::wstring query = TrimPath(ZW_UTF2W(text));
                if (query == model.CurrentFolder()) query.clear();
                if (query.empty()) query = model.LastSearch();
                model.EnterSearchView(query);
            }
            // Reflect the new mode immediately even when the result list has not
            // produced its first notification yet (empty query / service loading).
            if (ApplyColumns() && nullptr != _listCombo) GetView()->refresh(*_listCombo);
            UpdateViewButton();
            UpdateAddressBar();
            SyncSearchText();                // restore/clear the box for the new mode
        });
    });
    viewButton->_view = GetView();
    topRow->addChild(viewButton);
    _viewButton = viewButton;
    UpdateViewButton();

    auto* searchBox = new ExplorerBodyBox(EditorAppControlId_ExplorerBodySearch);
    searchBox->init_view(topRow, PR_STR(PR_STR_TIP_EXPLORER_SEARCH));
    searchBox->marginLeft(6.f);
    // Focus only edits the text: the mode switches exclusively through the view button.
    _searchBox = searchBox;
    root->addChild(topRow);

    auto* addressBar = new basic_input_box();
    addressBar->set_id(EditorAppControlId_ExplorerAddress);
    addressBar->read_only(true);
    addressBar->marginLeft(36.f);
    //addressBar->marginRight(6.f);
    addressBar->marginBottom(3.f);
    root->addChild(addressBar);
    _addressBar = addressBar;
    UpdateAddressBar();

    auto* combo  = new element_ui::ListViewCombo;
    YGNodeStyleSetFlexShrink(combo->node(), 1.0f);
    combo->flexGrow(1.0f);
    combo->addChild(new element_ui::ListHeaderView(_listData));
    //_listView->flexGrow(1.0f);
    YGNodeStyleSetFlexShrink(_listView->node(), 1.0f);
    combo->addChild(_listView);
    _listCombo = combo;

    // List on the left, preview on the right. The drag box around the pane is the splitter:
    // dragging its left edge resizes the preview and the list takes the rest. It is hidden
    // while no preview is open, so the list spans the whole page.
    auto* body = new h_layout;
    YGNodeStyleSetFlexShrink(body->node(), 1.0f);
    body->flexGrow(1.0f);
    body->addChild(combo);

    _preview = new AppPreviewPlane(GetView());
    auto weak = GetWeakPtr();
    _preview->SetOnCloseRequest([this, weak] {
        if (weak.WasInvalidated()) return;
        // Deferred: the pane must not lose its app while its click/key is still being
        // dispatched.
        GetView()->PostTask([this, weak] {
            if (weak.WasInvalidated()) return;
            ClosePreview();
        });
    });
    _previewSplit = new ExplorerPreviewSplitter(_preview);
    _previewSplit->width(_previewWidth);
    _previewSplit->set_visible(false);
    body->addChild(_previewSplit);
    root->addChild(body);

    YGNodeStyleSetFlexShrink(root->node(), 1.0f);
    _root = root;
}

void ExplorerApp::OnViewReady() {
    auto& model = ExplorerModel::Singleton();
    model.EnsureLoaded();

    // A fresh explorer opens on the desktop instead of an empty list. The model is
    // shared with the side bar, so a folder the user already opened there wins.
    if (model.CurrentFolder().empty()) {
        const std::wstring& start = ExplorerModel::DefaultStartFolder();
        if (!start.empty()) model.NavigateTo(start);
    }

    UpdateTitleSuffix();
    RebuildList();
    SyncSearchText();                           // browsing starts with an empty box
    // Ask for the service state once: the answer arrives as the message channel's push and
    // every later change is pushed as well (no status poll).
    model.EnsureServiceStatus();

    // File-type icons: rasterised for the current DPI, loaded off the UI thread.
    // The cache calls back on the UI thread when one is merged (guarded by this app's
    // weak pointer, so a closed tab is never repainted).
    auto& icons = FileIconCache::Singleton();
    icons.SetScale(GetView()->get_scale());
    icons.RemoveListener(_iconListener);        // OnViewReady can run again (re-dock)
    _iconListener = icons.AddListener(*this, [this] { OnIconReady(); });

    UpdateMainStatusText();
}

void ExplorerApp::OnIconReady() {
    _rowCache.valid = false;                    // a glyph was replaced by the icon
    if (nullptr != _listView) GetView()->refresh(*_listView);
}

intptr_t ExplorerApp::Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) {
    if (EditorAppCmd_SwitchForeground == cmd) {
        const bool foreground = (notifyParas.iv != 0);
        if (foreground != _isForeground) {
            _isForeground = foreground;
            // The shared status slot is owned by the foreground view: tell the model so
            // background content-search progress/completion never overwrites the slot.
            ExplorerModel::Singleton().SetBodyForeground(foreground);
            // The index-state item follows the body: show it when the Explorer tab is in
            // front, clear it when another tab takes over.
            ExplorerModel::Singleton().UpdateServiceStatusItem();
            if (foreground) {
                // Coming back to the front may be the first time this run that the service is
                // reachable (it is started by a search, possibly from another tab/instance):
                // ask once, the pushes keep it current afterwards.
                ExplorerModel::Singleton().EnsureServiceStatus();
                // Changes made while another app was in front (a rename in Explorer, a
                // download finishing) may have landed between watcher batches or in a folder
                // the watch could not take: re-list once when this tab comes back.
                ExplorerModel::Singleton().RefreshBrowseList();
                UpdateMainStatusText();
            } else {
                // The preview needs no handling here: it is part of this tab's view tree,
                // so a tab switch hides and restores it with the rest of the page.
                // Hand the shared status slot back, like the other apps do.
                element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info,
                                                                 PR_STR(PR_STR_STATUS_READY));
            }
        }
    }
    return BaseApp::Invoke(cmd, notifyParas);
}

void ExplorerApp::UpdateMainStatusText() {
    // The info slot belongs to the foreground view: a background query completion
    // must not overwrite what another tab is showing there.
    if (!_isForeground) return;

    // Same rules as the old footer: results mode always reports the exact total,
    // browse mode only reports a non-empty folder; otherwise the slot keeps the
    // generic "ready" text instead of going blank.
    auto& model = ExplorerModel::Singleton();
    const int rows = model.RowCount();
    std::string text = PR_STR(PR_STR_STATUS_READY);
    if (_contentMode) {
        // The box holds a content query: Enter searches the folder's file contents.
        text = PrettyRes_Format(PR_STR_EXPLORER_CONTENT_SEARCH,
                                { ZW_W2UTF(model.CurrentFolder()) });
    } else if (!model.SearchError().empty()) {
        // Searching never falls back to the file system: the reason is the status.
        text = PrettyRes_Format(PR_STR_EXPLORER_SERVICE_ERROR, { model.SearchError() });
    } else if (model.IndexLoading()) {
        // First switch to the results view: the mapping is being built on a worker thread.
        // The index state has its own status-bar slot (EditorAppStatusBar_IndexService,
        // fed by ExplorerModel::OnServiceState), so keep this one neutral instead of
        // repeating "Loading index..." at both ends of the bar -- and never report
        // "0 items" before the set is published.
        text = PR_STR(PR_STR_STATUS_READY);
    } else if (rows >= 0) {
        // Results view: report the exact total, including the "match everything" query
        // (an empty box lists the whole index).
        text = PrettyRes_Format(PR_STR_EXPLORER_RESULT_COUNT, { Thousands((uint64_t)rows) });
    } else if (!model.ListEntries().empty()) {
        // The ".." row is a control, not an entry: keep it out of the count.
        const auto&  entries = model.ListEntries();
        const size_t rows    = (!entries.empty() && entries.front().parentLink)
                                   ? entries.size() - 1
                                   : entries.size();
        text = PrettyRes_Format(PR_STR_EXPLORER_RESULT_COUNT, { Thousands((uint64_t)rows) });
    }
    element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info, text);
}

// ---------------------------------------------------------------------------
// ExplorerModel::Observer
// ---------------------------------------------------------------------------
void ExplorerApp::OnArchivePasswordRequired(const std::wstring& archive, bool wrong) {
    auto weak = GetWeakPtr();
    AskArchivePassword(archive, wrong, [this, weak, archive](const std::wstring& password) {
        if (weak.WasInvalidated()) return;
        ExplorerModel::Singleton().SetArchivePassword(archive, password);
        ExplorerModel::Singleton().RefreshBrowseList();
    });
}

void ExplorerApp::AskArchivePassword(const std::wstring& archive, bool wrong,
                                     std::function<void(const std::wstring&)> onAccepted) {
    view* v = GetView();
    if (nullptr == v || archive.empty()) return;

    // One prompt at a time; a marker left behind by a dialog that went away without a click is
    // dropped instead of blocking every later prompt.
    if (!_archivePasswordPrompt.empty()) {
        if (basic_dialog::is_show_dialog()) return;
        _archivePasswordPrompt.clear();
    }
    _archivePasswordPrompt = archive;

    auto weak   = GetWeakPtr();
    auto dialog = new basic_dialog(v);
    dialog->dialog_item_click([this, weak, archive, onAccepted](int64_t btn_id, std::string& text) {
        if (weak.WasInvalidated()) return;
        _archivePasswordPrompt.clear();
        if (btn_id == common_control_ok && !text.empty()) {
            if (onAccepted) onAccepted(ZW_UTF2W(text));
        } else {
            // Dismissed: do not ask again until the archive is entered anew.
            ExplorerModel::Singleton().CancelArchivePassword(archive);
        }
    });
    basic_dialog::show_dialog(dialog,
                              {button_ok | button_cancel | button_edit,
                               PR_STR(PR_STR_DLG_ARCHIVE_PASSWORD),
                               wrong ? PR_STR(PR_STR_MSG_ARCHIVE_PASSWORD_WRONG)
                                     : PR_STR(PR_STR_MSG_ARCHIVE_PASSWORD),
                               {std::string(), std::string()}});
}

void ExplorerApp::OnSearchStateChanged(int /*state*/) {
    const bool columnsChanged = ApplyColumns();
    // Browse <-> results replaces the column set the preview was opened on; close it. The
    // close is deferred (it may have to ask about unsaved edits), and a pane the user keeps
    // open was put back to name-only by ApplyColumns.
    if (columnsChanged) {
        ClosePreview();
    }
    if (columnsChanged && nullptr != _listCombo) GetView()->refresh(*_listCombo);
    UpdateTitleSuffix();
    SyncSearchText();
    UpdateViewButton();
    UpdateAddressBar();
    UpdateMainStatusText();
}

void ExplorerApp::OnSearchListChanged() {
    // Results mode renders virtual rows straight from the model; browse mode
    // materializes the folder contents into ListData.
    _rowCache.valid = false;
    const bool columnsChanged = ApplyColumns();
    UpdateAddressBar();
    SyncSearchText();
    UpdateViewButton();
    if (ExplorerModel::Singleton().RowCount() < 0) {
        RebuildList();
        if (nullptr != _listCombo && columnsChanged) GetView()->refresh(*_listCombo);
        else if (nullptr != _listView)               GetView()->refresh(*_listView);
        else                                          GetView()->refresh();
        UpdateMainStatusText();
        return;
    }
    _rowCache.valid = false;               // rows may have arrived or changed
    // Page arrivals change list rows and the exact total: refresh both regions.
    if (nullptr != _listCombo && columnsChanged) GetView()->refresh(*_listCombo);
    else if (nullptr != _listView)               GetView()->refresh(*_listView);
    else                                          GetView()->refresh();
    UpdateMainStatusText();
}

void ExplorerApp::OnSearchListChanged(const ExplorerModel::ListChange& change) {
    const auto& model = ExplorerModel::Singleton();
    // A full change (initial listing, folder switch, sort/filter change) still rebuilds;
    // results mode has no materialized rows. Everything else patches one row in place.
    if (ExplorerModel::ListChange::Full == change.kind ||
        nullptr == _listData || nullptr == _listView || model.RowCount() >= 0) {
        OnSearchListChanged();
        return;
    }

    _rowCache.valid = false;

    auto insertEntry = [this, &model](const FileEntry& e) {
        // The model rebuilt ListEntries before notifying: the entry's position there is the
        // position its row must take (including the synthetic ".." first row).
        const auto& entries = model.ListEntries();
        int target = -1;
        for (int i = 0; i < (int)entries.size(); ++i) {
            if (0 == ::_wcsicmp(entries[i].path.c_str(), e.path.c_str())) {
                target = i;
                break;
            }
        }
        if (target < 0) return;   // hidden by the name filter
        const int itemLen = (int)(sizeof(search_file_info_item) +
                                  (e.path.size() + 1) * sizeof(wchar_t));
        char buffer[8192];
        if (itemLen >= (int)sizeof(buffer)) return;
        auto* it = (search_file_info_item*)buffer;
        MakeRow(it, e);
        _listData->InsertItemAt(target, it, itemLen);
    };

    switch (change.kind) {
    case ExplorerModel::ListChange::Added:
        insertEntry(change.entry);
        break;
    case ExplorerModel::ListChange::Removed: {
        const int row = FindRowByPath(_listData, change.entry.path);
        if (row >= 0) _listData->DeleteItem(row);
        break;
    }
    case ExplorerModel::ListChange::Updated: {
        const int row = FindRowByPath(_listData, change.entry.path);
        if (row >= 0) {
            auto* it = (search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
            if (nullptr != it) {
                MakeRow(it, change.entry);
                GetView()->refresh(*_listView);
            }
        }
        break;
    }
    case ExplorerModel::ListChange::Renamed: {
        const int row = FindRowByPath(_listData, change.oldPath);
        const auto& selected = _listView->GetSelections();
        const bool wasSelected = row >= 0 &&
            std::find(selected.begin(), selected.end(), row) != selected.end();
        if (row >= 0) _listData->DeleteItem(row);
        insertEntry(change.entry);
        if (wasSelected) {
            const int newRow = FindRowByPath(_listData, change.entry.path);
            if (newRow >= 0) _listView->SetSelection(newRow);
        }
        break;
    }
    case ExplorerModel::ListChange::Full:
    default:
        break;
    }
    UpdateMainStatusText();
}

void ExplorerApp::OnSearchSelectionChanged() {
    UpdateAddressBar();
}

void ExplorerApp::UpdateTitleSuffix() {
    const int st = ExplorerModel::Singleton().State();
    std::wstring suffix = ZW_UTF2W(PR_STR(PR_STR_EXPLORER_SUFFIX_CONNECTING));
    if (st == ExplorerModel::State_Indexed) {
        suffix.clear();
    } else if (st == ExplorerModel::State_Offline) {
        suffix = ZW_UTF2W(PR_STR(PR_STR_EXPLORER_SUFFIX_OFFLINE));
    }
    // Tooltip only: the document tab title does not carry the state, so nothing has to
    // be re-measured or repainted here.
    if (nullptr != _rootEl) {
        _rootEl->_suffix = suffix;
    }
}

void ExplorerApp::RebuildList() {
    if (nullptr == _listData) return;
    // Keep the selection across a re-list. The change stream refreshes the folder every few
    // seconds (a busy folder - the index directory, a download folder - changes constantly), and
    // rebuilding the rows used to drop the selection each time, which made a click look like it
    // did not stick. Rows are matched by path: the file system may have added or removed entries
    // in between, so a row index is not stable.
    std::vector<std::wstring> selected;
    if (nullptr != _listView) {
        for (int row : _listView->GetSelections()) {
            auto* item =
                (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
            if (nullptr != item && !IsParentLink(item)) selected.emplace_back(item->_path);
        }
    }

    _listData->Reset();
    for (const auto& e : ExplorerModel::Singleton().ListEntries()) {
        const int itemLen = (int)(sizeof(search_file_info_item) +
                                  (e.path.size() + 1) * sizeof(wchar_t));
        char buffer[8192];
        if (itemLen < (int)sizeof(buffer)) {
            auto* it = (search_file_info_item*)buffer;
            MakeRow(it, e);
            _listData->AddItem(it, itemLen);
        }
    }

    if (nullptr == _listView) return;

    // Re-select the rows that still exist (matched by path). SetSelection() replaces the stale
    // indexes and refreshes the address bar through OnSelectionChanged(); the rest are added on
    // top of it. Only when nothing survived (the selected files were deleted, or a different
    // folder is listed) is the selection dropped.
    const int count = _listData->GetItemCount();
    bool      restored = false;
    for (int row = 0; row < count; ++row) {
        auto* item = (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
        if (nullptr == item || IsParentLink(item)) continue;
        if (std::find(selected.begin(), selected.end(), std::wstring(item->_path)) ==
            selected.end()) {
            continue;
        }
        if (!restored) {
            _listView->SetSelection(row);
            restored = true;
        } else {
            _listView->SelectRange(row, row, true);
        }
    }
    if (!restored && nullptr != _listView) {
        _listView->ClearSelection();
        ExplorerModel::Singleton().SetSelectedItem(std::wstring());
    }

    // The rows were built from ListEntries(), which lags CurrentFolder while a new folder's
    // listing is in flight; label them with the folder they actually came from.
    _listRowsFolder = ExplorerModel::Singleton().ListFolder();
    ApplyPendingSelection();
}

// ---------------------------------------------------------------------------
// ListViewClient
// ---------------------------------------------------------------------------
namespace {

std::wstring FormatTimeW(const FILETIME& ft) {
    FILETIME localFt = ft;
    if (!::FileTimeToLocalFileTime(&ft, &localFt)) {
        LOG(ERROR) << "[Explorer] FileTimeToLocalFileTime failed, using UTC: error="
                   << ::GetLastError();
    }
    SYSTEMTIME st{};
    ::FileTimeToSystemTime(&localFt, &st);
    char buf[64];
    ::sprintf_s(buf, "%4d/%02d/%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return ZW_UTF2W(buf);
}

// Full path plus size and modification time. Folders have no meaningful size, so
// callers leave `size` empty for them.
std::string FileTooltipText(const std::wstring& path, const std::string& size, FILETIME mtime) {
    std::string text = ZW_W2UTF(path);
    if (!size.empty()) {
        text += "\n";
        text += size;
    }
    text += "\n";
    text += ZW_W2UTF(FormatTimeW(mtime));
    return text;
}

// The synthetic ".." row: a directory whose path ends with the literal "..". A real file
// cannot be named like that, so the shared item struct needs no extra field for it.
bool IsParentLink(const search_file_info_item* it) {
    if (!it || !it->_isDir) return false;
    const std::wstring p(it->_path);
    return p.size() >= 3 && p.compare(p.size() - 3, 3, L"\\..") == 0;
}

// "C:\\a\\b\\.." -> "C:\\a".
std::wstring StripDotDot(const std::wstring& path) {
    std::wstring p = path;
    if (p.size() >= 3 && p.compare(p.size() - 3, 3, L"\\..") == 0)
        p.resize(p.size() - 3);
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    return p;
}

// Containing folder of a full path ("C:\\a\\b.txt" -> "C:\\a").
std::wstring RowFolder(const wchar_t* path) {
    const std::wstring full(path);
    const size_t pos = full.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return std::wstring();
    if (pos == 2 && full.size() >= 3 && full[1] == L':') return full.substr(0, 2);
    return full.substr(0, pos);
}

// Text already converted to UTF-8 (formatted once per row). The ellipsis trimming
// object is only created when the text really does not fit: that object plus the
// text layout are the two expensive parts of FillText.
float MeasureRunWidth(context const& ctx, const std::wstring& text) {
    static std::unordered_map<std::wstring, float> cache;   // UI thread only
    if (cache.size() > 8192) cache.clear();
    auto it = cache.find(text);
    if (it != cache.end()) return it->second;
    const float w = ctx.canvas.MeasureText(ZW_W2UTF(text).c_str()).size.x;
    cache.emplace(text, w);
    return w;
}

// Icon slot in front of the name column: [3px][16px icon][4px gap].
constexpr float kIconLeft   = 3.f;
constexpr float kIconSize   = 16.f;
constexpr float kIconGap    = 4.f;
constexpr float kTextIndent = kIconLeft + kIconSize + kIconGap;

// Draws the shell icon of one row, or a glyph placeholder until the shell answers.
// `fullPath` lets shortcuts resolve their target icon instead of the blank .lnk icon.
void DrawRowIcon(context const& ctx, rect rc, const std::wstring& leafName, bool isDir,
                 const std::wstring& fullPath) {
    const float top = rc.top + (rc.height() - kIconSize) * 0.5f;
    const std::wstring key = FileIconCache::KeyForRow(fullPath, leafName, isDir);
    cycfi::elements::pixmap* icon = FileIconCache::Singleton().Get(key);
    if (nullptr != icon) {
        const extent size = icon->size();
        ctx.canvas.DrawImage(*icon, { 0, 0, size.x, size.y },
                             { rc.left + kIconLeft, top,
                               rc.left + kIconLeft + kIconSize, top + kIconSize });
        return;
    }
    // Placeholder while loading (never shifts the text: the slot is reserved).
    ctx.canvas.SetColor(rgba(190, 190, 190, 200));
    DWriteFontMgr::Singleton().DrawIcoFont(
        ctx, { rc.left + kIconLeft + 1.f, rc.bottom - 3.f },
        isDir ? (uint16_t)IcoFontIds::Folder : (uint16_t)IcoFontIds::File);
}

void DrawCellText(context const& ctx, rect rc, const std::wstring& text, const std::string& utf8,
                  float indent = 0.f) {
    ctx.canvas.SetColor(rgba(190, 190, 190, 255));
    rc.left += 2.f + indent;
    const bool fits = MeasureRunWidth(ctx, text) <= rc.width() - 4.0;
    ctx.canvas.FillText(utf8.c_str(), rc,
                        align::middle | align::left | (fits ? 0 : align::shorter));
}

// Short cells (size / date) always fit: no measurement, no trimming.
void DrawCellTextPlain(context const& ctx, rect rc, const std::string& utf8) {
    ctx.canvas.SetColor(rgba(190, 190, 190, 255));
    rc.left += 2.f;
    ctx.canvas.FillText(utf8.c_str(), rc, align::middle | align::left);
}

// Same cell text, with every occurrence of the active query marked by a
// background block. Widths come from the canvas so they match the drawn glyphs.
void DrawCellTextHighlighted(context const& ctx, rect rc, const std::wstring& text,
                             const std::string& utf8, const std::wstring& query,
                             float indent = 0.f) {
    std::vector<std::pair<size_t, size_t>> hits;
    FindMatchRanges(text, query, hits);

    const float textLeft = rc.left + 2.f + indent;
    float       prefixLen = 0.f;              // width of text[0..hit.first)
    size_t      consumed  = 0;
    for (const auto& hit : hits) {
        if (hit.first > consumed) {
            prefixLen += MeasureRunWidth(ctx, text.substr(consumed, hit.first - consumed));
            consumed = hit.first;
        }
        const float x0 = textLeft + prefixLen;
        if (x0 > rc.right) break;
        const float w  = MeasureRunWidth(ctx, text.substr(hit.first, hit.second - hit.first));
        const float x1 = (float)std::min<double>(x0 + w, rc.right);
        ctx.canvas.SetColor(rgba(255, 193, 7, 80));
        ctx.canvas.FillRoundRect(rect{ x0 - 1.f, rc.top + 2.f, x1 + 1.f, rc.bottom - 2.f }, 2.f);
    }
    DrawCellText(ctx, rc, text, utf8, indent);
}

} // namespace

void ExplorerApp::DrawListItem(context const& ctx, int column, rect rc,
                                  const element_ui::ListItemBase* item) {
    auto* it = (const search_file_info_item*)item;
    const std::string key = ColumnKey(column);
    if (key == kColName) {
        const std::wstring name(it->_path + it->_fileNameOffset);
        DrawRowIcon(ctx, rc, name, it->_isDir, it->_path);
        DrawCellText(ctx, rc, name, ZW_W2UTF(name), kTextIndent);
    } else if (key == kColPath) {
        const std::wstring folder = RowFolder(it->_path);
        DrawCellText(ctx, rc, folder, ZW_W2UTF(folder));
    } else if (key == kColSize) {
        // Folder sizes are not meaningful here: leave the cell blank in browse mode
        // too, matching the result list (which blanks them in the row cache).
        if (!it->_isDir) DrawCellTextPlain(ctx, rc, FormatFileSize(it->_file_size));
    } else if (key == kColModified) {
        DrawCellTextPlain(ctx, rc, ZW_W2UTF(FormatTimeW(it->_modify_time)));
    }
}

int ExplorerApp::GetRowCount() {
    return ExplorerModel::Singleton().RowCount();
}

void ExplorerApp::DrawListRow(context const& ctx, int column, rect rc, int row) {
    auto& model = ExplorerModel::Singleton();

    if (!_rowCache.valid || _rowCache.row != row) {
        ExplorerModel::ResultRow r;
        if (!model.GetRow(row, r)) {
            // Nothing to draw for this row right now: the record was just deleted, or the
            // index / result set is being replaced by a reload. Drop the cached text (it
            // must never be reused for another row) and skip painting, so the row keeps its
            // own last pixels until the next refresh instead of blanking the whole list.
            _rowCache.valid = false;
            _rowCache.row   = -1;
            _rowCache.leaf.clear();
            _rowCache.path.clear();
            _rowCache.name.clear();
            _rowCache.name8.clear();
            _rowCache.folder.clear();
            _rowCache.folder8.clear();
            _rowCache.size8.clear();
            _rowCache.time8.clear();
            _rowCache.isDir = false;
            return;
        }
        {
            _rowCache.row     = row;
            _rowCache.valid   = true;
            _rowCache.leaf    = r.name;
            _rowCache.path    = r.folder;
            if (!_rowCache.path.empty() && _rowCache.path.back() != L'\\') {
                _rowCache.path += L'\\';
            }
            _rowCache.path   += r.name;
            _rowCache.isDir   = r.isDir;
            _rowCache.name    = r.isDir ? r.name + L"\\" : r.name;
            _rowCache.name8   = ZW_W2UTF(_rowCache.name);
            _rowCache.folder  = r.folder;
            _rowCache.folder8 = ZW_W2UTF(_rowCache.folder);
            _rowCache.size8   = r.isDir ? std::string() : FormatFileSize(r.size);   // folders: empty
            _rowCache.time8   = ZW_W2UTF(FormatTimeW(ToFileTime(r.mtime)));
        }
    }

    const std::string key = ColumnKey(column);
    if (key == kColName) {
        DrawRowIcon(ctx, rc, _rowCache.leaf, _rowCache.isDir, _rowCache.path);
        DrawCellTextHighlighted(ctx, rc, _rowCache.name, _rowCache.name8, model.ResultQuery(),
                                kTextIndent);
    } else if (key == kColPath) {
        // No match highlighting here: the query matches the name, so marking text in the
        // folder column is noise (Everything highlights the name only). Drawn with the normal
        // cell colour, not the dim one used for the short size/date cells.
        DrawCellText(ctx, rc, _rowCache.folder, _rowCache.folder8);
    } else if (key == kColSize) {
        DrawCellTextPlain(ctx, rc, _rowCache.size8);
    } else if (key == kColModified) {
        DrawCellTextPlain(ctx, rc, _rowCache.time8);
    }
}

void ExplorerApp::OnRowNotify(const event_para& p, int row) {
    auto& model = ExplorerModel::Singleton();
    const std::wstring path = model.RowPath(row);
    if (path.empty()) return;

    // Selection changes happen after this callback in ListView::click(); recording
    // the clicked row is enough to keep the sidebar address bar current.
    if (p.event_code == EuiListViewNotify_LButtonClick ||
        p.event_code == EuiListViewNotify_LButtonDoubleClick ||
        p.event_code == EuiListViewNotify_RButtonClick) {
        model.SetSelectedItem(path);
    }

    if (p.event_code == EuiListViewNotify_LButtonDoubleClick) {
        ExplorerModel::ResultRow r;
        if (!model.GetRow(row, r)) return;
        // A row can outlive its file for a moment: a record that died keeps painting its last
        // known values until the next query replaces the set (see LocalIndex::RowAt), so never
        // try to open - or drill into - a path that is already gone.
        const DWORD attr    = ::GetFileAttributesW(path.c_str());
        const bool  archiveFile = IsArchivePath(path);
        if (INVALID_FILE_ATTRIBUTES == attr && !archiveFile) return;
        const bool isDir = r.isDir ||
                           (INVALID_FILE_ATTRIBUTES != attr && 0 != (attr & FILE_ATTRIBUTE_DIRECTORY));
        if (isDir || archiveFile) {
            // Drill down: leave the search view and browse that folder (a zip archive is
            // browsed like one). Deferred like the tree selection switch: RunSearchNow resets
            // the list while the click callback is still on the stack.
            GetView()->PostTask([this, path] {
                ExplorerModel::Singleton().BrowseTo(path);
            });
            return;
        }
        // Preview in place: opening a tab would take the foreground away from the Explorer.
        GetView()->PostTask([this, path] { OpenPreview(path); });
        return;
    }

    if (p.event_code == EuiListViewNotify_RButtonClick) {
        if (nullptr == _listView) return;
        const auto& selections = _listView->GetSelections();
        if (std::find(selections.begin(), selections.end(), row) == selections.end()) {
            _listView->SetSelection(row);
        }
        GetView()->refresh(*_listView);

        std::vector<std::wstring> paths;
        for (int selection : _listView->GetSelections()) {
            const std::wstring sel = model.RowPath(selection);
            if (!sel.empty() && std::find(paths.begin(), paths.end(), sel) == paths.end())
                paths.push_back(sel);
        }
        if (paths.empty()) paths.push_back(path);

        ShellMenuOptions options;
        if (1 == paths.size()) {
            const DWORD attr = ::GetFileAttributesW(paths.front().c_str());
            const bool isDir = (INVALID_FILE_ATTRIBUTES != attr) && (attr & FILE_ATTRIBUTE_DIRECTORY);
            // "Open" is the shell action for any single item; opening it in the
            // editor only applies to a file.
            options.allowOpen = true;
            options.allowOpenInEditor = !isDir;
            options.allowOpenContainingFolder = !isDir;
            // Results only: show the item in the browse list without leaving the tab. An
            // archive entry's folder is inside the container, not a folder to browse.
            options.allowBrowseContainingFolder = !IsArchiveEntryPath(paths.front());
        }
        ApplyFavoriteMenuOptions(paths, options);

        POINT pt = { 0, 0 };
        ::GetCursorPos(&pt);
        const ShellMenuResult result =
            ShowFileContextMenu(GetView()->GetHostWindow(), paths, path, pt, options);
        RunMenuCommand(result, paths);
    }
}

// Selected rows: (path, isDir). Browse mode reads the materialized rows, results mode asks
// the model for each virtual row; the ".." parent row is a navigation control, not a file.
std::vector<std::pair<std::wstring, bool>> ExplorerApp::SelectionEntries() const {
    std::vector<std::pair<std::wstring, bool>> entries;
    if (nullptr == _listView) return entries;

    auto& model = ExplorerModel::Singleton();
    for (int row : _listView->GetSelections()) {
        if (row < 0) continue;
        if (model.IsSearchView()) {
            std::wstring path = model.RowPath(row);
            if (path.empty()) continue;
            ExplorerModel::ResultRow result;
            entries.emplace_back(std::move(path), model.GetRow(row, result) && result.isDir);
            continue;
        }
        if (nullptr == _listData) continue;
        auto* item = (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
        if (nullptr == item || IsParentLink(item)) continue;
        entries.emplace_back(std::wstring(item->_path), item->_isDir);
    }
    return entries;
}

std::vector<std::wstring> ExplorerApp::SelectionPaths(bool includeArchiveEntries) const {
    std::vector<std::wstring> paths;
    for (auto& entry : SelectionEntries()) {
        // An entry of an archive is not a path the shell can act on (copy extracts a
        // temporary copy first, see CopySelection).
        if (!includeArchiveEntries && IsArchiveEntryPath(entry.first)) continue;
        paths.push_back(std::move(entry.first));
    }
    return paths;
}

// Shift+Delete: permanent delete (no recycle bin), like Explorer. Browsing and search results
// both go through here; the rows disappear from the list when the service reports the change
// (and immediately on the next query), so the view only drops the selection and repaints.
void ExplorerApp::DeleteSelectedFiles() {
    const std::vector<std::wstring> paths = SelectionPaths();
    if (paths.empty()) return;

    std::string first = ZW_W2UTF(paths.front());
    if (paths.size() > 1) {
        first += " (+" + std::to_string(paths.size() - 1) + ")";
    }
    const std::string msg = PrettyRes_Format(PR_STR_EXPLORER_DELETE_CONFIRM,
                                             { first, std::to_string(paths.size()) });
    auto weak = GetWeakPtr();
    const pretty_theme::Style& style =
        pretty_theme::ThemeManager::Instance().GetStyle(pretty_theme::kGlobalStyle);
    basic_dialog::show_msg_box(
        *GetView(), button_yes | button_no, PR_STR(PR_STR_DLG_TITLE_WARNING), msg,
        [this, weak, paths](int64_t btn_id, std::string& /*text*/) {
            if (btn_id != common_control_yes) return;
            if (weak.WasInvalidated()) return;   // the tab was closed while the box was up

            // Double-NUL terminated list of paths for SHFileOperation.
            std::wstring from;
            for (const auto& path : paths) {
                if (path.empty()) continue;
                from += path;
                from.push_back(L'\0');
            }
            from.push_back(L'\0');
            if (from.size() <= 1) return;

            SHFILEOPSTRUCTW op = {};
            op.wFunc  = FO_DELETE;
            op.pFrom  = from.c_str();
            // Shift+Delete: permanently, so no FOF_ALLOWUNDO. The confirmation was ours.
            op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
            const int rc = ::SHFileOperationW(&op);
            if (rc != 0 || op.fAnyOperationsAborted) {
                LOG(ERROR) << "[Explorer] delete failed: rc=" << rc << " aborted="
                           << (op.fAnyOperationsAborted ? 1 : 0) << " count=" << paths.size()
                           << " first=" << ZW_W2UTF(paths.front());
                // No system dialog is shown for us (FOF_NOERRORUI), so a failure such as
                // access denied would otherwise look like the key press did nothing. The hint
                // is deferred: it must not pop while the confirmation box is still closing.
                if (rc != 0) {
                    const std::wstring failedPath = paths.front();
                    const std::string  hint =
                        PrettyRes_Format(PR_STR_EXPLORER_DELETE_FAILED, { ZW_W2UTF(failedPath) });
                    GetView()->PostTask([this, weak, hint] {
                        if (weak.WasInvalidated()) return;
                        ShowToast(hint);
                    });
                }
            } else {
                LOG(INFO) << "[Explorer] deleted " << paths.size() << " item(s) permanently";
            }
            if (nullptr != _listView) _listView->ClearSelection();
            _rowCache.valid = false;
            if (nullptr != _listView) GetView()->refresh(*_listView);
            // Browse rows come from the file system: re-list the folder. Search results come
            // from the index, so their rows disappear when the service reports the change.
            ExplorerModel::Singleton().RefreshBrowseList();
        },
        0.f, icons::attention, ToElemColor(style.Get(pretty_theme::ColorId::Warning)));
}

namespace {

// A folder under %TEMP% for one preview copy. A unique name per preview keeps a file that is
// still open by the previous pane from blocking the extraction of the next one.
std::wstring MakePreviewTempDir() {
    wchar_t temp[MAX_PATH] = {};
    if (0 == ::GetTempPathW(MAX_PATH, temp)) return std::wstring();

    static std::atomic<unsigned> counter{ 0 };
    SYSTEMTIME st{};
    ::GetLocalTime(&st);

    wchar_t name[96] = {};
    ::swprintf_s(name, L"%04u%02u%02u-%02u%02u%02u-%u-%u",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                 ::GetCurrentThreadId(), counter.fetch_add(1));

    std::wstring dir = temp;
    if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
    dir += L"PrettyText\\zip-preview\\";
    dir += name;
    return dir;
}

// Copies of archive entries that are on the clipboard right now. They must outlive the
// clipboard entry (pasting reads those files), so the folder is dropped only when a new copy
// replaces it - never on shutdown.
std::wstring g_clipboardCopyDir;

void DropClipboardCopy() {
    if (g_clipboardCopyDir.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(g_clipboardCopyDir, ec);
    g_clipboardCopyDir.clear();
}

} // namespace

// Extracts an archive entry into `dir` (created when missing) as `dir\<leaf>`.
bool ExplorerApp::ExtractEntryInto(const std::wstring& path, const std::wstring& password,
                                   const std::wstring& dir, std::wstring& outPath,
                                   bool* needPassword) {
    if (needPassword) *needPassword = false;
    ArchivePath ap;
    if (!ParseArchivePath(path, ap) || ap.entry.empty() || dir.empty()) return false;

    const size_t slash = ap.entry.find_last_of(L'\\');
    const std::wstring leaf = (slash == std::wstring::npos) ? ap.entry : ap.entry.substr(slash + 1);
    if (leaf.empty()) return false;

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::wstring dest = dir;
    if (dest.back() != L'\\') dest += L'\\';
    dest += leaf;

    // Zip and zstd are read in-process; other containers go through the bundled 7z.exe.
    std::string error;
    bool        wants_password = false;
    const bool  ok =
        IsZipArchivePath(ap.archive)
            ? PrettyUtil::ExtractZipEntry(ap.archive, ZW_W2UTF(ap.entry), dest, &error)
            : PrettyUtil::ExtractArchiveEntry(ap.archive, ZW_W2UTF(ap.entry), dir, dest, &error,
                                              password, &wants_password);
    if (needPassword) *needPassword = wants_password;
    if (!ok) {
        LOG(WARNING) << "[Explorer] cannot extract " << ZW_W2UTF(ap.entry) << " from "
                     << ZW_W2UTF(ap.archive) << ": " << error;
        return false;
    }

    outPath = dest;
    return true;
}

bool ExplorerApp::ExtractPreviewCopy(const std::wstring& path, const std::wstring& password,
                                     std::wstring& outPath, std::wstring& outDir,
                                     bool* needPassword) {
    const std::wstring dir = MakePreviewTempDir();
    if (dir.empty()) {
        LOG(WARNING) << "[Explorer] no temp folder for the preview copy";
        if (needPassword) *needPassword = false;
        return false;
    }

    if (!ExtractEntryInto(path, password, dir, outPath, needPassword)) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        return false;
    }

    outDir = dir;
    return true;
}

void ExplorerApp::CleanupPreviewCopy() {
    if (_previewTempDir.empty()) return;

    std::error_code ec;
    std::filesystem::remove_all(_previewTempDir, ec);
    if (ec) {
        // Still open (the pane is shutting down) or locked by a scanner: it stays in %TEMP%.
        LOG(WARNING) << "[Explorer] cannot remove the preview copy: " << ec.message();
    }
    _previewTempDir.clear();
}

void ExplorerApp::DropDragCopy() {
    if (_dragCopyDir.empty()) return;

    std::error_code ec;
    std::filesystem::remove_all(_dragCopyDir, ec);
    _dragCopyDir.clear();
}

std::vector<std::wstring> ExplorerApp::GetDragPaths() {
    _dragOutPaths.clear();   // an early return below must not leave the previous list behind
    const std::vector<std::pair<std::wstring, bool>> selected = SelectionEntries();
    if (selected.empty()) return {};

    // Real files and folders go on the data object as they are. An entry inside an archive
    // is not a file on disk: extract it into a temporary folder and drag that copy (the
    // archive itself is never written).
    std::vector<std::wstring> files;
    files.reserve(selected.size());

    std::wstring extract_root;
    size_t       entry_index = 0;

    for (const auto& entry : selected) {
        const std::wstring& path = entry.first;
        if (!IsArchiveEntryPath(path)) {
            files.push_back(path);
            continue;
        }

        if (extract_root.empty()) {
            extract_root = MakePreviewTempDir();
            if (extract_root.empty()) {
                LOG(WARNING) << "[Explorer] no temp folder for the drag copy";
                DropDragCopy();
                return {};
            }
        }

        ArchivePath ap;
        const std::wstring password =
            ParseArchivePath(path, ap) ? ExplorerModel::Singleton().ArchivePassword(ap.archive)
                                       : std::wstring();

        // One sub-folder per entry: two entries with the same leaf name would collide.
        const std::wstring dir = extract_root + L'\\' + std::to_wstring(entry_index++);

        if (entry.second) {
            // Folder inside the archive: extract the whole subtree with its relative paths
            // and drag the top folder.
            std::wstring folder;
            std::string  error;
            if (!PrettyUtil::ExtractArchiveFolder(ap.archive, ZW_W2UTF(ap.entry), dir, folder,
                                                  &error, password, nullptr)) {
                LOG(WARNING) << "[Explorer] cannot extract the archive folder " << ZW_W2UTF(path)
                             << ": " << error;
                continue;
            }
            files.push_back(std::move(folder));
            continue;
        }

        std::wstring copy;
        if (!ExtractEntryInto(path, password, dir, copy, nullptr)) {
            // The password prompt cannot open here (this runs inside the mouse move that
            // starts the drag); previewing or copying the entry establishes it once.
            LOG(WARNING) << "[Explorer] cannot prepare the drag copy of " << ZW_W2UTF(path);
            continue;
        }
        files.push_back(std::move(copy));
    }

    // The previous drag's copies are no longer needed.
    DropDragCopy();

    if (files.empty()) {
        if (!extract_root.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(extract_root, ec);
        }
        return {};
    }

    _dragCopyDir = std::move(extract_root);
    // Remembered for OnDragFinished: checking the paths on disk is the only reliable way to
    // tell whether the drop took them away (the reported effect is not always MOVE).
    _dragOutPaths = files;
    return files;
}

void ExplorerApp::OnDragFinished(unsigned long effect) {
    // Only the paths that actually left the disk need anything done here. `effect` cannot be
    // used for that: a move to the desktop comes back as DROPEFFECT_NONE, and a drop into the
    // folder the file already lives in reports DROPEFFECT_MOVE although nothing moved at all
    // (MoveOrCopyFiles skips it). A copy, a no-op and a cancelled drag all leave `gone` empty.
    std::vector<std::wstring> gone;
    for (const auto& path : _dragOutPaths) {
        if (!PathFileExists(path.c_str())) gone.push_back(path);
    }
    _dragOutPaths.clear();

    LOG(INFO) << "[Explorer/drag] drag finished, effect=" << effect << " gone=" << gone.size();
    if (gone.empty()) return;

    // Targeted removal: the tree and the list keep their scroll position, expansion state and
    // selection. Nothing is added here - the drop target did that when it took the files.
    ExplorerModel::Singleton().RemoveMovedNodes(gone);
}

// Folder a drop on `row` lands in: the folder row itself, or the folder the list is showing
// when the drop lands on a file row (or on the background). Empty = no valid target.
std::wstring ExplorerApp::DropTargetFolder(int row) {
    auto& model = ExplorerModel::Singleton();
    // The results view mixes folders, so a drop has no unambiguous destination there.
    if (model.IsSearchView()) return {};

    if (row >= 0 && nullptr != _listData) {
        auto* item = (search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
        // `_path` is a flexible array member (wchar_t[0]), i.e. already a plain pointer.
        if (nullptr != item && item->_isDir && !IsParentLink(item) &&
            PathIsDirectory(item->_path)) {
            return item->_path;
        }
    }
    const std::wstring& folder = model.CurrentFolder();
    return PathIsDirectory(folder.c_str()) ? folder : std::wstring();
}

element_ui::ListViewClient::DropTarget ExplorerApp::GetDropTarget(
    int hitRow, const std::vector<std::wstring>& paths) {
    element_ui::ListViewClient::DropTarget target;
    if (ExplorerModel::Singleton().IsSearchView()) return target;

    // Everything already lives in the destination: refuse it so the cursor shows "forbidden"
    // rather than offering a drop that would be skipped anyway.
    const std::wstring folder = DropTargetFolder(hitRow);
    if (folder.empty() || AreAllInFolder(paths, folder)) return target;

    target.accepted = true;
    // Only a folder row is highlighted; the background (and a file row) means "the folder
    // the list is showing", which has no row to draw a frame around.
    auto* item = (nullptr != _listData && hitRow >= 0)
                     ? (search_file_info_item*)_listData->GetItemList().GetItemByPosition(hitRow)
                     : nullptr;
    if (nullptr != item && item->_isDir && !IsParentLink(item)) {
        target.row = hitRow;
    }
    return target;
}

bool ExplorerApp::OnDropFiles(int row, const std::vector<std::wstring>& paths, bool move) {
    const std::wstring target = DropTargetFolder(row);
    if (target.empty()) return false;

    if (!MoveOrCopyFiles(paths, target, GetView()->GetHostWindow(), move)) return false;

    // Targeted update of the list and of the tree beside it: a full rebuild would jump the
    // scroll position and flicker both panes.
    ExplorerModel::Singleton().ApplyDropResult(target, paths);
    return true;
}

void ExplorerApp::CopySelection(bool cut) {
    const std::vector<std::wstring> paths = SelectionPaths(/*includeArchiveEntries=*/true);
    if (paths.empty()) return;

    std::vector<std::wstring> files;
    files.reserve(paths.size());

    // An entry inside an archive is not a file on disk: copy it out to a temporary folder and
    // put that copy on the clipboard. Such a selection cannot be cut - the archive is never
    // written.
    std::wstring extract_root;
    size_t       entry_index   = 0;
    bool         effective_cut = cut;

    for (const auto& path : paths) {
        if (!IsArchiveEntryPath(path)) {
            files.push_back(path);
            continue;
        }

        effective_cut = false;
        if (extract_root.empty()) {
            extract_root = MakePreviewTempDir();
            if (extract_root.empty()) {
                LOG(WARNING) << "[Explorer] no temp folder for the clipboard copy";
                ShowToast(PR_STR(PR_STR_MSG_OPEN_FILE_FAILED));
                return;
            }
        }

        ArchivePath ap;
        const std::wstring password =
            ParseArchivePath(path, ap) ? ExplorerModel::Singleton().ArchivePassword(ap.archive)
                                       : std::wstring();

        // One sub-folder per entry: two entries with the same leaf name would collide.
        const std::wstring dir = extract_root + L'\\' + std::to_wstring(entry_index++);
        std::wstring copy;
        bool         need_password = false;
        if (!ExtractEntryInto(path, password, dir, copy, &need_password)) {
            std::error_code ec;
            std::filesystem::remove_all(extract_root, ec);

            if (need_password && !ap.archive.empty()) {
                // Ask, then start over: the next run finds the password in the model.
                auto weak = GetWeakPtr();
                const std::wstring archive = ap.archive;
                AskArchivePassword(archive, !password.empty(),
                                   [this, weak, cut, archive](const std::wstring& entered) {
                                       if (weak.WasInvalidated()) return;
                                       ExplorerModel::Singleton().SetArchivePassword(archive, entered);
                                       GetView()->PostTask([this, weak, cut] {
                                           if (weak.WasInvalidated()) return;
                                           CopySelection(cut);
                                       });
                                   });
                return;
            }
            ShowToast(PR_STR(PR_STR_MSG_OPEN_FILE_FAILED));
            return;
        }
        files.push_back(std::move(copy));
    }

    if (files.empty()) return;

    if (!SetFileClipboard(files, effective_cut)) {
        std::error_code ec;
        std::filesystem::remove_all(extract_root, ec);
        ShowToast(PR_STR(PR_STR_MSG_OPEN_FILE_FAILED));
        return;
    }

    // The clipboard no longer refers to the previous extraction.
    DropClipboardCopy();
    g_clipboardCopyDir = extract_root;
}

void ExplorerApp::PasteSelection() {
    const std::wstring target = PasteTargetFolder();
    if (target.empty()) return;

    // Pasting into an archive would mean writing it, which this feature never does.
    if (IsArchiveFolderPath(target)) {
        LOG(WARNING) << "[Explorer] paste into an archive is not supported: " << ZW_W2UTF(target);
        return;
    }

    if (!ClipboardHasFiles()) {
        ShowToast(PR_STR(PR_STR_MSG_CLIPBOARD_NO_FILES));
        return;
    }

    if (!PasteFileClipboard(target, GetView()->GetHostWindow())) return;
    ExplorerModel::Singleton().RefreshBrowseList();
}

std::wstring ExplorerApp::PasteTargetFolder() {
    auto& model = ExplorerModel::Singleton();
    if (nullptr != _listView && nullptr != _listData) {
        const auto& selections = _listView->GetSelections();
        if (1 == selections.size() && selections.front() >= 0) {
            const int row = selections.front();
            if (model.IsSearchView()) {
                ExplorerModel::ResultRow info;
                if (model.GetRow(row, info) && info.isDir) return model.RowPath(row);
            } else {
                auto* item =
                    (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
                if (nullptr != item && item->_isDir && !IsParentLink(item)) return item->_path;
            }
        }
    }
    return model.CurrentFolder();
}

// Double-click on a file: show it next to the list instead of opening a document tab. The
// app is the same one the tab would create (text editor / markdown / image / web viewer);
// only its host differs, so the Explorer stays the foreground app and the list stays usable.
void ExplorerApp::OpenPreview(const std::wstring& path) {
    if (path.empty() || nullptr == _preview || nullptr == _previewSplit) return;

    if (_preview->IsOpen() && _preview->IsModified()) {
        // The new file replaces the pane: settle the unsaved edits first, then come back
        // with the same request.
        auto weak = GetWeakPtr();
        _preview->RequestClose([this, weak, path] {
            if (weak.WasInvalidated()) return;
            OpenPreview(path);
        });
        return;
    }

    // Both sides need their minimum: below that there is no room for a split, and the file
    // keeps the plain behaviour of a document tab.
    if (!HasRoomForPreview()) {
        event_para ep(EditorAppNotify_OpenFile, 0, -1);
        ep.text = ZW_W2UTF(path);
        GetView()->notify(ep);
        return;
    }

    // A file inside a zip archive has no path the editor could load: preview a temporary copy,
    // read-only, so the archive itself is never written.
    const std::wstring previousCopy = _previewTempDir;
    _previewTempDir.clear();

    std::wstring previewPath = path;
    std::wstring previewCopyDir;
    ArchivePath  archivePath;
    const bool   archiveEntry = ParseArchivePath(path, archivePath) && !archivePath.entry.empty();
    if (archiveEntry) {
        const std::wstring archive  = archivePath.archive;
        const std::wstring password = ExplorerModel::Singleton().ArchivePassword(archive);
        bool               needPassword = false;
        if (!ExtractPreviewCopy(path, password, previewPath, previewCopyDir, &needPassword)) {
            _previewTempDir = previousCopy;   // the pane still open keeps its own copy
            if (needPassword) {
                // Ask, then repeat the request: it finds the password in the model.
                auto weak = GetWeakPtr();
                AskArchivePassword(archive, !password.empty(),
                                   [this, weak, path, archive](const std::wstring& entered) {
                                       if (weak.WasInvalidated()) return;
                                       ExplorerModel::Singleton().SetArchivePassword(archive, entered);
                                       GetView()->PostTask([this, weak, path] {
                                           if (weak.WasInvalidated()) return;
                                           OpenPreview(path);
                                       });
                                   });
                return;
            }
            ShowToast(PR_STR(PR_STR_MSG_OPEN_FILE_FAILED));
            return;
        }
    }
    _previewTempDir = previewCopyDir;

    EditorAppInitParas paras(EditorAppType_FileEditor);
    paras._filePath  = previewPath;
    paras._isPreview = true;
    EditorApp_ResolveFileOpenParas(paras);

    // The title bar is as tall as the list header band, so the two rows line up.
    const float titleHeight = (float)(_listView->get_region().top -
                                      _listCombo->get_region().top);
    _preview->SetTitleBarHeight(titleHeight);
    _preview->SetTitle(path);          // the path the user picked, not the temporary copy
    _preview->SetReadOnly(archiveEntry);
    const bool opened = _preview->Show(paras, _listView);

    // Show() replaced the previous app, so the copy it was reading is no longer open.
    if (!previousCopy.empty()) {
        std::error_code ignored;
        std::filesystem::remove_all(previousCopy, ignored);
    }

    if (!opened) {
        CleanupPreviewCopy();
        ApplyPreviewLayout(false);
        event_para ep(EditorAppNotify_OpenFile, 0, -1);
        ep.text = ZW_W2UTF(path);
        GetView()->notify(ep);
        return;
    }
    ApplyPreviewLayout(true);
}

void ExplorerApp::ApplyPreviewLayout(bool open) {
    if (nullptr == _previewSplit || nullptr == _root) return;

    const element* parent = _previewSplit->get_parent();

    if (open) {
        const float bodyWidth = (nullptr != parent) ? parent->get_region().width() : 0.f;
        // A pane that is already on screen keeps the width the user dragged: replacing the
        // previewed file must not move the splitter (and with it the list's name column).
        const float currentWidth = _previewSplit->get_region().width();
        bool fromNameColumn = false;
        if (_previewSplit->isVisible() && currentWidth > 0.f) {
            _previewWidth    = currentWidth;
            _previewWidthSet = true;
        } else if (!_previewWidthSet) {
            // First preview: split at the name column's right edge, so the column keeps the
            // width the user dragged and the pane takes the rest. The default 420 would give
            // the list the whole page minus 420 and stretch the column over all of it.
            const int nameIndex = (nullptr != _listData) ? _listData->FindColumn(kColName) : -1;
            const float nameWidth = (nameIndex >= 0)
                                        ? _listData->GetHeads()[nameIndex].calculatedWidth
                                        : 0.f;
            if (bodyWidth > 0.f && nameWidth > 0.f) {
                _previewWidth    = bodyWidth - nameWidth;
                _previewWidthSet = true;
                fromNameColumn   = true;
            }
        }
        // The drag box owns the pane's width; keep it inside [kPreviewMinWidth,
        // body - kListMinWidth] so neither side gets less than its minimum. The name
        // column width came from the user's own drag, so it is not raised to the list
        // minimum here.
        float width = _previewWidth;
        if (!fromNameColumn && bodyWidth > 0.f) {
            width = std::min(width, bodyWidth - kListMinWidth);
        }
        width = std::max(width, kPreviewMinWidth);
        _previewSplit->width(width);
        _previewSplit->set_visible(true);
        SetListNameOnly(true);   // before the layout: the list recalculates its columns
    } else {
        const float width = _previewSplit->get_region().width();
        if (width > 0.f) _previewWidth = width;   // reopen with the width the user chose
        _previewSplit->set_visible(false);
        SetListNameOnly(false);
    }

    // Targeted relayout: only this page changes, and the list picks its new width up in
    // ListView::set_region (which recalculates the visible columns).
    _root->layout();
}

void ExplorerApp::SetListNameOnly(bool nameOnly) {
    if (nullptr == _listData) return;

    // The preview split puts the pane right against the list, so the divider after the last
    // visible column would draw a line exactly on that seam.
    _listData->SetHideEdgeDivider(nameOnly);

    auto& heads = _listData->Heads();
    const int  nameIndex = _listData->FindColumn(kColName);
    bool       changed   = false;
    for (int i = 0; i < (int)heads.size(); ++i) {
        const bool visible = !nameOnly || i == nameIndex;
        if (heads[i].visible != visible) {
            heads[i].visible = visible;
            changed = true;
        }
    }
    if (!changed) return;

    const float width = (nullptr != _listView) ? _listView->get_region().width() : 0.f;
    if (width > 0.f) _listData->CalculateColumnWidths(width);
    if (nullptr != _listCombo) GetView()->refresh(*_listCombo);
}

bool ExplorerApp::HasRoomForPreview() const {
    const element* parent = (nullptr != _previewSplit) ? _previewSplit->get_parent() : nullptr;
    const float width = (nullptr != parent) ? parent->get_region().width() : 0.f;
    return width >= kPreviewMinWidth + kListMinWidth;
}

void ExplorerApp::ClosePreview(std::function<void()> onClosed) {
    if (nullptr == _preview || !_preview->IsOpen()) {
        if (onClosed) onClosed();
        return;
    }
    // Asks to save modified edits before the pane goes away; the layout goes back to the
    // full-width list only when it really closed (a cancel keeps it open).
    auto weak = GetWeakPtr();
    _preview->RequestClose([this, weak, onClosed] {
        if (weak.WasInvalidated()) return;
        ApplyPreviewLayout(false);
        CleanupPreviewCopy();       // the app is gone, the extracted copy can go too
        if (onClosed) onClosed();
    });
}

bool ExplorerApp::CanCloseNow() {
    if (nullptr == _preview || !_preview->IsOpen() || !_preview->IsModified()) {
        return true;
    }

    // The pane is closed together with this tab: let the user settle its edits, then ask
    // the host to close the tab again. The layout is restored first, so a tab close the host
    // then refuses does not leave a visible but empty pane behind.
    auto weak = GetWeakPtr();
    _preview->RequestClose([this, weak] {
        if (weak.WasInvalidated()) return;
        ApplyPreviewLayout(false);
        InvokeParas para;
        para.iv = GetId();
        if (auto* sink = GetSink()) {
            sink->OnEditorAppNotify(EditorAppNotifySinkCmd_CloseApp, para);
        }
    });
    return false;
}

// Tooltip layer hint. The tooltip element keeps no timer of its own, so the hide is
// scheduled here; a new hint replaces the previous one through the same owner id.
void ExplorerApp::ShowToast(const std::string& text) {
    if (text.empty() || nullptr == _listView) return;

    // The app id, not the list's: ListView owns its own tooltip under its element id.
    const int64_t ownerId = GetId();
    const cycfi::elements::rect listRegion = _listView->get_region();
    const cycfi::elements::point pos{ listRegion.left + 10.f, listRegion.bottom - 34.f };
    cycfi::elements::tooltip::show(*GetView(), ownerId, pos, text);

    auto weak = GetWeakPtr();
    TaskManager::Singleton().PostDelayUITask(2500, [this, weak, ownerId] {
        if (weak.WasInvalidated()) return;
        cycfi::elements::tooltip::hide(ownerId);
    });
}

void ExplorerApp::SelectAllEntries() {
    if (nullptr == _listView) return;

    const int rowCount = _listView->RowCount();
    int first = 0;
    // The ".." row is a navigation control, not a file: it stays out of the selection.
    if (!ExplorerModel::Singleton().IsSearchView() && nullptr != _listData && rowCount > 0) {
        auto* item = (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(0);
        if (nullptr != item && IsParentLink(item)) {
            first = 1;
        }
    }

    if (first < rowCount) {
        _listView->SelectRange(first, rowCount - 1, false);
    }
    else {
        _listView->ClearSelection();
    }
    GetView()->refresh(*_listView);
}

bool ExplorerApp::OnKey(const key_info& k) {
    // Clipboard shortcuts. Deferred like the other list actions: the shell shows its own UI
    // for a paste and may run a message loop.
    if ((k.modifiers & mod_control) != 0) {
        if (k.key == key_code::a) {
            SelectAllEntries();
            return true;
        }
        const bool copy  = (k.key == key_code::c);
        const bool cut   = (k.key == key_code::x);
        const bool paste = (k.key == key_code::v);
        if (copy || cut || paste) {
            const int command = copy ? 0 : (cut ? 1 : 2);
            auto weak = GetWeakPtr();
            GetView()->PostTask([this, weak, command] {
                if (weak.WasInvalidated()) return;
                if (0 == command)      CopySelection(false);
                else if (1 == command) CopySelection(true);
                else                   PasteSelection();
            });
            return true;
        }
    }

    if (k.key == key_code::_delete && (k.modifiers & mod_shift) != 0) {
        // Deferred like the other list actions: the confirmation dialog must not open while the
        // key event is still on the stack.
        auto weak = GetWeakPtr();
        GetView()->PostTask([this, weak] {
            if (weak.WasInvalidated()) return;
            DeleteSelectedFiles();
        });
        return true;
    }
    return false;
}

void ExplorerApp::OnSelectionChanged() {
    if (nullptr == _listView) return;

    auto& model = ExplorerModel::Singleton();
    std::wstring path;
    const int row = _listView->GetSelection();
    if (row >= 0) {
        if (model.IsSearchView()) {
            path = model.RowPath(row);
        } else if (nullptr != _listData) {
            auto* item = _listData->GetItemList().GetItemByPosition(row);
            if (nullptr != item) {
                auto* it = (const search_file_info_item*)item;
                if (!IsParentLink(it)) path = it->_path;
            }
        }
    }
    model.SetSelectedItem(path);
}

void ExplorerApp::OnNotify(const event_para& p, element_ui::ListItemBase* item) {
    auto* it = (const search_file_info_item*)item;
    if (!it) return;

    if (p.event_code == EuiListViewNotify_LButtonClick ||
        p.event_code == EuiListViewNotify_LButtonDoubleClick ||
        p.event_code == EuiListViewNotify_RButtonClick) {
        ExplorerModel::Singleton().SetSelectedItem(IsParentLink(it) ? std::wstring()
                                                                      : it->_path);
    }

    if (p.event_code == EuiListViewNotify_RButtonClick) {
        ShowContextMenu(p, item);
        return;
    }
    if (p.event_code != EuiListViewNotify_LButtonDoubleClick) return;
    const std::string path = ZW_W2UTF(it->_path);

    // The synthetic ".." row goes up one level. Its stored path is
    // "<current-folder>\.." (StripDotDot gives the current folder), so resolve
    // the actual parent before navigating; simply stripping "\.." reloaded the
    // same folder and looked like nothing happened. NavigateTo() also reveals the
    // parent in the sidebar tree, so both views stay on the same folder.
    if (IsParentLink(it)) {
        const std::wstring current = StripDotDot(it->_path);
        const std::wstring up      = ExplorerModel::ParentFolderOf(current);
        if (!up.empty()) {
            GetView()->PostTask([this, up] {
                ExplorerModel::Singleton().NavigateTo(up);
            });
        }
        return;
    }

    // Folders navigate (and reveal themselves in the tree); a zip archive is entered like a
    // folder (its entries are listed from the archive, see ExplorerModel::FillList); files open.
    const DWORD attr  = ::GetFileAttributesW(it->_path);
    const bool  isDir = it->_isDir ||
                        (attr != INVALID_FILE_ATTRIBUTES && 0 != (attr & FILE_ATTRIBUTE_DIRECTORY));
    if (isDir || IsArchivePath(it->_path)) {
        GetView()->PostTask([this, path] {
            ExplorerModel::Singleton().NavigateTo(ZW_UTF2W(path));
        });
        return;
    }

    // Preview in place: opening a tab would take the foreground away from the Explorer.
    const std::wstring filePath = it->_path;
    GetView()->PostTask([this, filePath] { OpenPreview(filePath); });
}

void ExplorerApp::ShowContextMenu(const event_para& p, element_ui::ListItemBase* item) {
    if (nullptr == _listView || nullptr == _listData || nullptr == item) return;
    if (IsParentLink((const search_file_info_item*)item)) return;   // not a file on disk
    HWND owner = GetView()->GetHostWindow();

    // Keep an existing multi-selection when the clicked row is part of it.
    const int index = _listView->GetItemIndex(p.pt);
    if (index >= 0) {
        const auto& selections = _listView->GetSelections();
        if (std::find(selections.begin(), selections.end(), index) == selections.end()) {
            _listView->SetSelection(index);
        }
        GetView()->refresh(*_listView);
    }

    const std::wstring contextPath = ((const search_file_info_item*)item)->_path;

    std::vector<std::wstring> paths;
    for (int selection : _listView->GetSelections()) {
        auto* row = (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(selection);
        if (nullptr == row) continue;
        const std::wstring path = row->_path;
        if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    }
    if (paths.empty()) paths.push_back(contextPath);

    ShellMenuOptions options;

    // Copy takes any selection (archive entries are extracted to a temporary copy first), cut
    // only real paths, and paste needs files on the clipboard plus a target that is not inside
    // an archive.
    const std::vector<std::wstring> allPaths = SelectionPaths(/*includeArchiveEntries=*/true);
    bool hasArchiveEntry = false;
    for (const auto& path : allPaths) {
        if (IsArchiveEntryPath(path)) {
            hasArchiveEntry = true;
            break;
        }
    }
    options.allowCopy  = !allPaths.empty();
    options.allowCut   = !allPaths.empty() && !hasArchiveEntry;
    options.allowPaste = ClipboardHasFiles() &&
                         !IsArchiveFolderPath(ExplorerModel::Singleton().CurrentFolder());
    // An archive entry has no shell item: show the app commands only (copy/path/open), not
    // the "Shell" sub-menu that would be empty for it.
    options.allowShellMenu = !hasArchiveEntry;

    if (1 == paths.size()) {
        const DWORD attr = ::GetFileAttributesW(paths.front().c_str());
        const bool isDir = (INVALID_FILE_ATTRIBUTES != attr) && (attr & FILE_ATTRIBUTE_DIRECTORY);
        // "Open" is the shell action for a real item; for an archive entry RunMenuCommand
        // opens the extracted copy in the preview pane instead.
        options.allowOpen = true;
        options.allowOpenInEditor = !isDir && !hasArchiveEntry;
        options.allowOpenContainingFolder = !isDir && !hasArchiveEntry;
    }
    if (!hasArchiveEntry) ApplyFavoriteMenuOptions(paths, options);

    POINT pt = { 0, 0 };
    ::GetCursorPos(&pt);
    const ShellMenuResult result = ShowFileContextMenu(owner, paths, contextPath, pt, options);
    RunMenuCommand(result, paths);
}

void ExplorerApp::ApplyFavoriteMenuOptions(const std::vector<std::wstring>& paths,
                                              ShellMenuOptions& options) {
    // Same rule as the tree: an entry already pinned offers removal instead.
    if (paths.empty()) return;
    auto& model = ExplorerModel::Singleton();
    bool  anyFavorite = false;
    for (const auto& path : paths) {
        if (model.IsFavorite(path)) {
            anyFavorite = true;
            break;
        }
    }
    options.allowAddToFavorites      = !anyFavorite;
    options.allowRemoveFromFavorites = anyFavorite;
}

// A result row is shown in place: the list switches to the folder it lives in and the row
// becomes the selection, without opening Explorer or leaving the tab. For a folder result the
// parent is browsed, so the folder itself is the row that gets selected.
void ExplorerApp::BrowseContainingFolderAndSelect(const std::wstring& path) {
    if (path.empty()) return;

    std::wstring folder = ExplorerModel::ParentFolderOf(path);
    if (folder.empty()) return;
    // ParentFolderOf reports a volume root as "C:"; the list needs the trailing separator to
    // read the root instead of the drive's current directory.
    if (folder.size() == 2 && folder[1] == L':') folder += L'\\';

    _pendingSelectFolder = folder;
    _pendingSelectPath   = path;
    _pendingSelectTick   = GetTickCount64();

    // BrowseTo resets the result list, so it must not run inside the menu dispatch. The rows
    // of the target folder may already be materialized (switching back to browse does not
    // re-list an unchanged folder), hence the apply right after the call: a listing that has
    // to arrive still applies it from RebuildList.
    auto weak = GetWeakPtr();
    GetView()->PostTask([this, weak, folder] {
        if (weak.WasInvalidated()) return;
        ExplorerModel::Singleton().BrowseTo(folder);
        // BrowseTo switches the mode without a listing notification when the folder's rows are
        // already materialized (the list is not re-read when nothing changed). Mirror the view
        // button: the browse column set, the search box and the view icon follow the new mode
        // right away instead of waiting for a notification that may never come.
        if (ApplyColumns() && nullptr != _listCombo) GetView()->refresh(*_listCombo);
        UpdateViewButton();
        UpdateAddressBar();
        SyncSearchText();
        ApplyPendingSelection();
    });
}

void ExplorerApp::ApplyPendingSelection() {
    if (_pendingSelectPath.empty() || nullptr == _listView || nullptr == _listData) return;

    // "Browse containing folder" of a result whose folder never materializes (enumeration
    // failed, another folder kept winning the listing) must not fire later by surprise.
    constexpr uint64_t kPendingSelectTimeoutMs = 5000;
    if (GetTickCount64() - _pendingSelectTick > kPendingSelectTimeoutMs) {
        LOG(INFO) << "[Explorer/select] pending selection expired: " << ZW_W2UTF(_pendingSelectPath);
        _pendingSelectFolder.clear();
        _pendingSelectPath.clear();
        return;
    }

    auto& model = ExplorerModel::Singleton();
    if (model.IsSearchView() || _listRowsFolder.empty()) return;

    // Only the pending folder's rows can take the selection. The request stays queued until
    // its listing arrives: a listing already in flight can publish another folder first.
    if (0 != ::_wcsicmp(_listRowsFolder.c_str(), _pendingSelectFolder.c_str())) return;

    const std::wstring path = _pendingSelectPath;
    _pendingSelectFolder.clear();
    _pendingSelectPath.clear();

    const int count = _listData->GetItemCount();
    for (int row = 0; row < count; ++row) {
        auto* item = (const search_file_info_item*)_listData->GetItemList().GetItemByPosition(row);
        if (nullptr == item || IsParentLink(item)) continue;
        if (0 != ::_wcsicmp(item->_path, path.c_str())) continue;
        _listView->SetSelection(row);
        _listView->MakeSelectionVisible();
        GetView()->refresh(*_listView);
        return;
    }
    // The folder is listed but the item is gone (deleted since the search): nothing to
    // select, and the request is spent.
}

void ExplorerApp::RunMenuCommand(const ShellMenuResult& result,
                                    const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;

    switch (result.cmd) {
    case ShellMenuCmd_Open:
        // An archive entry has no shell item. Same behaviour as a double-click: a folder
        // navigates into it, a file opens the extracted copy in the preview pane. Everything
        // else uses the shell's default action.
        if (IsArchiveEntryPath(paths.front())) {
            const std::wstring path = paths.front();
            bool               entryIsDir = false;
            if (nullptr != _listData && nullptr != _listView) {
                for (int row : _listView->GetSelections()) {
                    auto* it = (const search_file_info_item*)
                        _listData->GetItemList().GetItemByPosition(row);
                    if (nullptr != it && path == it->_path) {
                        entryIsDir = it->_isDir;
                        break;
                    }
                }
            }
            if (entryIsDir) {
                GetView()->PostTask([path] { ExplorerModel::Singleton().NavigateTo(path); });
            } else {
                GetView()->PostTask([this, path] { OpenPreview(path); });
            }
        } else {
            ShellOpenPath(paths.front());
        }
        break;
    case ShellMenuCmd_OpenInEditor: {
        const std::string u8 = ZW_W2UTF(paths.front());
        GetView()->PostTask([this, u8] {
            event_para ep(EditorAppNotify_OpenFile, 0, -1);
            ep.text = u8;
            GetView()->notify(ep);
        });
    } break;
    case ShellMenuCmd_BrowseContainingFolder:
        BrowseContainingFolderAndSelect(paths.front());
        break;
    case ShellMenuCmd_OpenContainingFolder:
        // Opens the folder in Explorer with the file selected. Deferred: the shell call
        // runs its own COM work and we are inside a menu command here.
        TaskManager::Singleton().PostDiffStackTask(
            [path = FormatPathW(paths.front(), '\\')] {
                OpenFolderAndSelectFile(path.c_str());
            });
        break;
    case ShellMenuCmd_CopyPath:
        CopyMenuText(GetView()->GetHostWindow(), JoinMenuPaths(paths, false));
        break;
    case ShellMenuCmd_CopyFileName:
        CopyMenuText(GetView()->GetHostWindow(), JoinMenuPaths(paths, true));
        break;
    case ShellMenuCmd_AddToFavorites:
        AddSelectionToFavorites(GetView(), paths);
        break;
    case ShellMenuCmd_RemoveFromFavorites:
        ExplorerModel::Singleton().RemoveFromFavorites(paths);
        break;
    case ShellMenuCmd_Copy:
    case ShellMenuCmd_Cut:
    case ShellMenuCmd_Paste: {
        // Deferred: a paste runs the shell's own UI, and the menu dispatch has to unwind first.
        const bool cut   = (ShellMenuCmd_Cut == result.cmd);
        const bool paste = (ShellMenuCmd_Paste == result.cmd);
        auto weak = GetWeakPtr();
        GetView()->PostTask([this, weak, cut, paste] {
            if (weak.WasInvalidated()) return;
            if (paste) PasteSelection();
            else       CopySelection(cut);
        });
    } break;
    default:
        break;
    }

    if (result.shellInvoked) ExplorerModel::Singleton().RefreshAfterShellAction();
}

std::string ExplorerApp::GetToottipText(int column, const element_ui::ListItemBase* item) {
    if (!item) return {};
    const std::string key = ColumnKey(column);
    if (key != kColName && key != kColPath) return {};
    auto* it = (const search_file_info_item*)item;
    if (key == kColPath && CellTextFits(column, RowFolder(it->_path))) return {};
    const std::string size = it->_isDir ? std::string() : FormatFileSize(it->_file_size);
    return FileTooltipText(it->_path, size, it->_modify_time);
}

std::string ExplorerApp::GetRowTooltip(int column, int row) {
    const std::string key = ColumnKey(column);
    if (key != kColName && key != kColPath) return {};
    const std::wstring path = ExplorerModel::Singleton().RowPath(row);
    if (path.empty()) return {};
    ExplorerModel::ResultRow r;
    if (!ExplorerModel::Singleton().GetRow(row, r)) return ZW_W2UTF(path);
    if (key == kColPath && CellTextFits(column, r.folder)) return {};
    const std::string size = r.isDir ? std::string() : FormatFileSize(r.size);
    return FileTooltipText(path, size, ToFileTime(r.mtime));
}

bool ExplorerApp::CellTextFits(int column, const std::wstring& text) {
    if (nullptr == _listData || nullptr == GetView()) return false;
    const auto& heads = _listData->GetHeads();
    if (column < 0 || column >= (int)heads.size()) return false;
    const float columnWidth = heads[column].calculatedWidth;
    if (columnWidth <= 0.f) return false;   // not laid out yet

    // Same margins the cell renderer uses: 2px padding, 4px before the trim point and,
    // for the name column, the icon slot in front of the text.
    float avail = columnWidth - 6.f;
    if (ColumnKey(column) == kColName) avail -= kTextIndent;
    if (avail <= 0.f) return false;

    canvas cvs{ GetView()->GetNativeCanvas() };
    return cvs.MeasureText(ZW_W2UTF(text).c_str()).size.x <= avail;
}

int ExplorerApp::CompareItem(int column, const element_ui::ListItemBase* item1,
                                const element_ui::ListItemBase* item2) {
    auto* p1 = (const search_file_info_item*)item1;
    auto* p2 = (const search_file_info_item*)item2;
    if (p1->_isDir != p2->_isDir) {
        // Files lead, folders trail, regardless of the column direction.
        // ListData::cbListOrder negates the result for Desc, so pre-negate it here.
        const bool desc = _listData && column >= 0 &&
                          column < (int)_listData->GetHeads().size() &&
                          _listData->GetHeads()[column].sortState == element_ui::SortState::Desc;
        const int group = p1->_isDir ? 1 : -1;
        return desc ? -group : group;
    }
    const std::string key = ColumnKey(column);
    if (key == kColName)
        return _wcsicmp(p1->_path + p1->_fileNameOffset, p2->_path + p2->_fileNameOffset);
    if (key == kColPath)
        return _wcsicmp(p1->_path, p2->_path);
    if (key == kColSize)
        return (p1->_file_size > p2->_file_size) ? 1 : (p1->_file_size < p2->_file_size ? -1 : 0);
    if (key == kColModified)
        return ::CompareFileTime(&p1->_modify_time, &p2->_modify_time);
    return 0;
}

} // namespace editor_app
