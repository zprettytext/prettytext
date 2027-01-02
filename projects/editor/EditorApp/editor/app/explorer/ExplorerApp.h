#pragma once
// ---------------------------------------------------------------------------
// ExplorerApp - global file search + browse (tab app).
//
// Layout:
//   [ ListView (browse: selected folder / results: query hits) ]
//
// The search box and the tree live in the sidebar (ExplorerSideBarApp), which
// also drives navigation. The tree only enumerates folders; all searching goes
// through this view's list and the model's single search API, see
// docs/explorer-code-guide.md.
// ---------------------------------------------------------------------------
#include "ExplorerModel.h"
#include "ShellContextMenu.h"
#include "editor/app/preview/AppPreviewPlane.h"
#include <utility>

namespace editor_app {

class ExplorerRoot;   // root element: supplies the tab title / mode suffix

class ExplorerApp : public BaseApp,
                       public ExplorerModel::Observer,
                       public element_ui::ListViewClient {
public:
    explicit ExplorerApp(view* view_);
    ~ExplorerApp() override;

    std::string GetName() override { return "ExplorerApp"; }
    bool  Create(const EditorAppInitParas& paras) override;
    element* GetEditorView() override { return _root; }
    void  OnViewReady() override;
    // Foreground switches decide who owns the main window status bar info slot.
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;
    // The floating preview closes with the tab: a dirty preview cancels this close until
    // the user decided about its edits, then asks the host again.
    bool CanCloseNow() override;
    // Search box at the top of the tab (Everything style). Setting the text
    // programmatically must not re-trigger a search.
    element_ui::dropdown_editbox* _searchBox = nullptr;
    element*                      _viewButton = nullptr;   // browse <-> search
    void  UpdateViewButton();
    bool                          _suppressBoxChange = false;
    // Previous mode / browse folder: a switch clears the box (in browse mode its text is a
    // name filter, so a leftover keyword silently hid rows). The folder itself is never
    // mirrored into the box -- the address bar below shows it. The keyword is kept in the
    // model (LastSearch) and restored when switching back to results.
    bool                          _wasSearchView = false;
    std::wstring                  _browseFolder;
    void  SetSearchText(const std::wstring& text);
    void  SyncSearchText();

    // ListViewClient (browse mode: materialized folder rows)
    void DrawListItem(context const& ctx, int column, rect rc,
                      const element_ui::ListItemBase* item) override;
    void OnNotify(const event_para& p, element_ui::ListItemBase* item) override;
    std::string GetToottipText(int column, const element_ui::ListItemBase* item) override;
    int  CompareItem(int column, const element_ui::ListItemBase* item1,
                     const element_ui::ListItemBase* item2) override;

    // ListViewClient (results mode: virtual rows from the model)
    int  GetRowCount() override;
    void DrawListRow(context const& ctx, int column, rect rc, int row) override;
    void OnRowNotify(const event_para& p, int row) override;
    // Full path of a result row (virtual rows have no item object).
    std::string GetRowTooltip(int column, int row) override;
    void OnSelectionChanged() override;
    // Dragging the selection out of the list puts the files/folders on a CF_HDROP data
    // object. An archive entry has no shell path: it is extracted to a temporary folder and
    // that copy is dragged instead (the archive is never written). The copies are dropped
    // when the next drag starts, or with the tab.
    std::vector<std::wstring> GetDragPaths() override;
    // A move is performed by the shell (it removes the source): re-list the folder so the
    // rows that left disappear. A copy leaves everything as it is.
    void OnDragFinished(unsigned long effect) override;
    // Files dropped on the list go into the folder row under the cursor, or into the folder
    // the list is showing when the drop lands on a file row or the background. The results
    // view spans folders, so it does not take drops.
    element_ui::ListViewClient::DropTarget GetDropTarget(
        int hitRow, const std::vector<std::wstring>& paths) override;
    bool OnDropFiles(int row, const std::vector<std::wstring>& paths, bool move) override;
    // Ctrl+A selects every row; Shift+Delete deletes the selected files/directories for good
    // (no recycle bin). Other keys fall through to the list.
    bool OnKey(const key_info& k) override;

    // ExplorerModel::Observer
    void OnSearchStateChanged(int state) override;
    // Prompts for the password of an encrypted archive and re-lists it.
    void OnArchivePasswordRequired(const std::wstring& archive, bool wrong) override;
    void OnSearchListChanged() override;
    // Incremental browse-list update from a directory watch event.
    void OnSearchListChanged(const ExplorerModel::ListChange& change) override;
    void OnSearchSelectionChanged() override;

private:
    void BuildLayout();
    // Selected rows as (path, isDir), from the materialized browse rows or the virtual
    // result rows. The ".." parent row is skipped: it is a navigation control, not a file.
    std::vector<std::pair<std::wstring, bool>> SelectionEntries() const;
    // Paths of the current selection (browse: the materialized rows, results: the virtual rows).
    // Entries inside an archive are skipped unless included: they are not files the shell
    // can act on.
    std::vector<std::wstring> SelectionPaths(bool includeArchiveEntries = false) const;
    // Ctrl+A: selects every row, skipping the ".." navigation row in browse mode.
    void SelectAllEntries();
    // Shift+Delete: permanently delete `SelectionPaths()` after a confirmation.
    void DeleteSelectedFiles();
    // Double-click target: shows the file in a preview pane right of the list instead of
    // opening a document tab (which would move the foreground away from the Explorer).
    void OpenPreview(const std::wstring& path);
    // Asks the pane to close (the user may have to settle unsaved edits first). onClosed
    // runs when the pane is actually gone, after the page layout was restored.
    void ClosePreview(std::function<void()> onClosed = nullptr);
    // Shows/hides the preview split and lays the page out again. Opening it also hides
    // every list column but the name; closing restores them and lets the list take the
    // full width.
    void ApplyPreviewLayout(bool open);
    // Hides every column but the name one (preview open) or restores all of them.
    void SetListNameOnly(bool nameOnly);
    // True when the page is wide enough for both the list and the preview minimum widths.
    bool HasRoomForPreview() const;
    // Copies a file that lives inside an archive to a temporary file, returning that path and
    // the folder that holds it. The editor needs a real file and the archive must never be
    // written: the preview of an entry is read-only. Fails when the entry cannot be extracted;
    // needPassword is set when the archive rejected `password` or needs one.
    bool ExtractPreviewCopy(const std::wstring& path, const std::wstring& password,
                            std::wstring& outPath, std::wstring& outDir, bool* needPassword);
    // Clipboard. Both may run shell UI, so callers defer them out of the click/key dispatch.
    void CopySelection(bool cut);
    void PasteSelection();
    // Folder a paste goes to: the single selected folder row, else the current folder.
    std::wstring PasteTargetFolder();
    // Folder a drop on list row `row` lands in (the folder row, or the folder the list is
    // showing). Empty when the current view cannot take a drop.
    std::wstring DropTargetFolder(int row);
    // Extracts one archive entry into `dir` (created when missing) as `dir\<leaf>`.
    bool ExtractEntryInto(const std::wstring& path, const std::wstring& password,
                          const std::wstring& dir, std::wstring& outPath, bool* needPassword);
    // Shows the archive password prompt. onAccepted runs with the entered password, never on
    // cancel. Only one prompt is on screen at a time.
    void AskArchivePassword(const std::wstring& archive, bool wrong,
                            std::function<void(const std::wstring&)> onAccepted);
    // Drops the file(s) ExtractPreviewCopy created. Best effort: a file still open by the
    // editor refuses to be deleted and stays in %TEMP%.
    void CleanupPreviewCopy();
    // Removes the folder GetDragPaths() extracted for the previous drag.
    void DropDragCopy();
    // Transient hint over the list (tooltip layer), auto-hidden after a short delay.
    void ShowToast(const std::string& text);
    // Repaints the list when FileIconCache produced (or dropped) an icon.
    void OnIconReady();
    // Adds/removes the path column for the current mode and restores that mode's
    // saved header widths. Returns true when the column set changed (the caller
    // repaints the header/list once, avoiding an extra full redraw).
    bool ApplyColumns();
    // Stable key of the column at `column` (empty when out of range).
    std::string ColumnKey(int column) const;
    // True when the cell text of `column` is fully visible at the current column width, so a
    // tooltip would only repeat what is on screen. The name column does not ask: its tip is
    // the full path and shows on every hover.
    bool CellTextFits(int column, const std::wstring& text);
    // Read-only path bar below the search box (selected item, or browse folder).
    void UpdateAddressBar();
    // Publishes the result/folder count to the main window status bar (info slot).
    void UpdateMainStatusText();
    // Rebuilds the list rows from the shared model entries.
    void RebuildList();
    // True when the search box text is a content query ("/...").
    static bool IsContentSearchText(const std::wstring& text);
    // Applies the search box text: a content query filters nothing and waits for Enter, a
    // plain text filters the browse list by name and queries the index in results mode.
    void ApplySearchText(const std::wstring& text);
    // Runs the shared FileContentSearchApp over the current folder (recursively). A running
    // search is stopped instead of being replaced, so its worker never races the result set.
    void StartContentSearch(const std::wstring& query);
    // Asks the running content search to stop (the rows already found stay).
    void StopContentSearch();
    // Applies the provider state to the tab tooltip (the tab title stays plain).
    void UpdateTitleSuffix();
    // Explorer-style context menu for the clicked row (whole selection).
    void ShowContextMenu(const event_para& p, element_ui::ListItemBase* item);
    // Enables "add to / remove from favorites" for the selected rows, like the tree.
    void ApplyFavoriteMenuOptions(const std::vector<std::wstring>& paths,
                                  ShellMenuOptions& options);
    // Applies the app command chosen in a shell context menu.
    void RunMenuCommand(const ShellMenuResult& result, const std::vector<std::wstring>& paths);
    // Search results: browse the item's folder in place and select the item. `path` may be a
    // folder; its parent is browsed so the folder itself becomes the selected row.
    void BrowseContainingFolderAndSelect(const std::wstring& path);
    // Selects the item queued by BrowseContainingFolderAndSelect once the rows of its folder
    // are the materialized ones.
    void ApplyPendingSelection();
    element*         _root = nullptr;
    ExplorerRoot* _rootEl = nullptr;
    // File preview (double-click). Both the pane and the drag box that sizes it are
    // children of the page layout.
    AppPreviewPlane* _preview      = nullptr;
    element*         _previewSplit = nullptr;
    // Preview width kept across previews; the drag box's own width is the source of truth
    // while it is on screen.
    float            _previewWidth = 420.f;
    // False until a preview has placed the splitter. The first open derives the width from
    // the name column, so the split lands on that column's right edge instead of the
    // default 420 (which would stretch the column to fill the rest of the page).
    bool             _previewWidthSet = false;
    // Temporary folder holding the extracted copy of the previewed archive entry.
    std::wstring     _previewTempDir;
    // Temporary folder holding the archive entries of the last drag. It must outlive the
    // drop (the target may still read the files), so it is replaced on the next drag and
    // removed with the tab.
    std::wstring     _dragCopyDir;
    // Paths put on the data object by the drag in flight, used by OnDragFinished to tell
    // whether the drop actually removed them from disk.
    std::vector<std::wstring> _dragOutPaths;
    // Archive whose password prompt is on screen (empty when none is).
    std::wstring     _archivePasswordPrompt;
    bool             _isForeground = false;   // owns the status bar info slot

    // DrawListRow is called once per column for the same row, so the row content
    // (texts, sizes, dates and their UTF-8 forms) is built once per row instead of
    // once per cell. Text drawing costs a DWrite layout per call, so keeping the
    // conversions out of the per-cell path matters while scrolling.
    struct RowCache {
        int          row = -1;
        bool         valid = false;
        std::wstring name, folder, size, time;
        std::wstring leaf;                     // leaf name (icon key)
        std::wstring path;                     // full path (a shortcut's icon needs the real item)
        bool         isDir = false;
        std::string  name8, folder8, size8, time8;
    };
    RowCache _rowCache;

    element_ui::ListData* _listData = nullptr;
    element_ui::ListView* _listView = nullptr;
    // Header + list container: refreshing it repaints columns/rows without touching
    // the sidebar tree (a full-window refresh used to redraw the tree twice).
    element*              _listCombo = nullptr;
    // FileIconCache listener id (UI thread callback, see OnIconReady).
    int64_t               _iconListener = 0;
    basic_input_box* _addressBar = nullptr;
    std::wstring          _addressText;
    // Folder the materialized list rows belong to (browse mode only).
    std::wstring          _listRowsFolder;
    // Search result waiting to be selected after its folder is browsed. It stays queued
    // until that folder's rows are the materialized ones, and expires so a request whose
    // folder never arrives cannot select a row long after the user moved on.
    std::wstring          _pendingSelectFolder;
    std::wstring          _pendingSelectPath;
    uint64_t              _pendingSelectTick = 0;

    // Content search ("/..." in the search box): the shared FileContentSearchApp does the
    // searching, this view only enumerates the current folder on a worker and hands it each
    // file, so no second result set is kept here.
    bool        _contentMode = false;
};

} // namespace editor_app
