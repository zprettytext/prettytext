#pragma once
// ---------------------------------------------------------------------------
// ExplorerModel - shared state of the Explorer feature.
//
// The search box and the tree live in the sidebar view (ExplorerSideBarApp);
// the address bar and the list live in the body app (ExplorerApp). Both views
// talk to this process-wide model.
//
// Two tree modes:
//   * Browse  - empty search box: drive roots that expand like the Explorer
//               folder tree (local enumeration, lazy loading, sorted folders).
//   * Results - active search: hits are shown in the body list; the tree stays
//               as the browse tree and clicking a folder filters the list.
//
// Invariant of the two data sources (see FileSource.h):
//   * The tree only ever enumerates folders through IFolderEnumerator::ListDir.
//     It never searches, so a search can neither feed nor narrow the tree.
//   * The body list queries the in-process copy of the index (LocalIndex.h); the
//     service only feeds it (MFT/USN), it never answers a query itself.
//
// All state is mutated on the UI thread. Provider calls run on worker threads
// and post their results back through TaskManager::PostUITask; observers are
// therefore always notified on the UI thread.
// ---------------------------------------------------------------------------
#include "FileSource.h"
#include "PrettyUtils/base/io/ZwIocpDirectoryChanges.h"

namespace editor_app {

class LocalIndexProvider;

// Watches the folders the tree shows (non-recursive, one watch per expanded folder) and the
// folder the browse list shows, so entries created or removed by other programs show up
// without waiting for the volume's USN stream.
class ExplorerModel : public ZwIocpDirectoryChangeClient
{
public:
    // State_Indexed: a search answered from the service. State_Offline: the service
    // is not available - searching cannot fall back to the file system, the reason
    // is reported on the status bar.
    enum State { State_Connecting = 0, State_Indexed = 1, State_Offline = 2 };
    enum Mode { Mode_Browse, Mode_Results };

    // What changed in the materialized browse list. Full means "rebuild everything"; the
    // other kinds carry only the affected entry so the view can patch one row instead of
    // re-enumerating the folder and rebuilding all rows.
    struct ListChange {
        enum Kind { Full, Added, Removed, Updated, Renamed };
        Kind         kind = Full;
        FileEntry    entry;       // new entry for Added/Updated/Renamed
        std::wstring oldPath;     // Renamed only
    };

    // Whether the Explorer body tab currently owns the status bar info slot. The body
    // app (ExplorerApp) updates it on tab/activation switches; content-search progress
    // and completions only publish while this is true, so a background tab never
    // overwrites the slot of the view in front.
    void SetBodyForeground(bool foreground) { _bodyForeground = foreground; }
    bool BodyForeground() const             { return _bodyForeground; }

    class Observer
    {
    public:
        virtual ~Observer() {}
        // Search capability changed (connecting / indexed / offline).
        virtual void OnSearchStateChanged(int /*state*/) {}
        // Tree content was reset (drives reloaded or search results).
        virtual void OnSearchTreeChanged() {}
        // Items were appended to an existing tree node (folder expansion).
        virtual void OnSearchTreeRefreshed() {}
        // Entries of the current folder are available. The default keeps existing
        // observers working when a patch arrives; the body view patches single rows.
        virtual void OnSearchListChanged(const ListChange& /*change*/) { OnSearchListChanged(); }
        virtual void OnSearchListChanged() {}
        // The selected path (address bar) changed.
        virtual void OnSearchSelectionChanged() {}
        // A node should be selected and scrolled into view.
        virtual void OnSearchRevealItem(element_ui::TreeBaseItem* /*item*/) {}
        // An archive needs a password before its entries can be listed. `wrong` is set when
        // the password already known for it was rejected, so the prompt can say so.
        virtual void OnArchivePasswordRequired(const std::wstring& /*archive*/, bool /*wrong*/) {}
    };

    static ExplorerModel& Singleton();

    // ZwIocpDirectoryChangeClient. Entry events are delivered on the UI thread and update the
    // tree (folders) and the browse list; the watch set is maintained by the model.
    void OnFileDirectoryChange(DirectoryChangeEventType type, const wchar_t* root,
                               const std::wstring& path) override;
    void OnFileDirectoryRename(const wchar_t* root, const std::wstring& oldPath,
                               const std::wstring& newPath) override;

    void AddObserver(Observer* observer);
    void RemoveObserver(Observer* observer);

    element_ui::TreeData& TreeData() { return _treeData; }
    std::wstring PathOfItem(element_ui::TreeBaseItem* item) const;
    element_ui::TreeBaseItem* FindItemByPath(const std::wstring& path) const;

    const std::vector<FileEntry>& ListEntries() const { return _listEntries; }
    // Folder the materialized browse rows belong to. It lags CurrentFolder while a newly
    // selected folder is still being listed.
    const std::wstring& ListFolder() const { return _listFolder; }
    // Browse-mode name filter (the search box while browsing): keeps the entries whose
    // leaf name contains `text`, case-insensitive. An empty text shows the whole folder.
    // Ignored while results are shown; the next folder listing re-applies it.
    // Password of a zip/7z/rar archive, remembered for this session only (empty when unknown).
    const std::wstring& ArchivePassword(const std::wstring& archive) const;
    void SetArchivePassword(const std::wstring& archive, const std::wstring& password);
    // The user dismissed the prompt: stay quiet until the archive is entered again
    // (SetFolder clears this).
    void CancelArchivePassword(const std::wstring& archive);
    void SetListFilter(const std::wstring& text);
    // Browse-mode column sort: re-orders the folder listing and keeps the ".." row on top.
    void SortList(int column, bool desc);
    // C:\a\b -> C:\a, C:\a -> C: ("" at a drive root).
    static std::wstring ParentFolderOf(const std::wstring& folder);
    int                           State() const { return _state.load(); }
    // Query of the currently displayed results (empty while browsing).
    const std::wstring&           ResultQuery() const { return _resultQuery; }
    // Reason the last search failed (empty on success), shown on the status bar.
    const std::string& SearchError() const { return _searchError; }
    // Result order (0 = name asc, 1 = size desc, 2 = size asc, 3 = modified desc,
    // 4 = modified asc, 5 = name desc). Sorting happens in the index service, so a
    // change re-runs the query instead of reordering the loaded rows.
    void                          SetSort(uint32_t sort);
    // Publishes the index service state to the main window status bar.
    // `reachable` = the service answered on the message channel, `ready` = it is not replacing
    // a generation file, `indexGeneration` = the generation it published.
    // Two sources feed it, both events: the client's MSG_INDEX_STATE_ACK callback and the
    // message channel's close callback (service stopped). There is no status timer.
    void                          OnServiceState(bool reachable, bool ready,
                                                 uint64_t indexGeneration);
    // Asks the service for its state once: worker thread + UI post, never launches the
    // service. Called when the Explorer body opens or comes back to the foreground; afterwards
    // the pushes keep the status current.
    void                          EnsureServiceStatus();
    // Installs the client's push callbacks (state broadcast + dropped message connection).
    void                          InstallServiceCallbacks();
    // Writes (or clears) the index-state item: it is shown only while the Explorer body owns
    // the foreground, so the body calls this when it takes or hands back the foreground.
    void                          UpdateServiceStatusItem();
    // Installs the client's MSG_INDEX_READY callback: the service finished (re)building a
    // volume, so the generation files may be mapped again. Runs on the completion-port
    // thread, the handler posts to the UI.
    void                          InstallIndexReadyHandler();
    // Loads the service's database into this process and keeps it in sync: the
    // queries themselves then run locally (see LocalIndex.h).
    void                          EnsureIndexLoaded();
    // Drops the mapped index (and the change stream) so the service can replace a generation
    // file. Called while the service is gone or not ready.
    void                          ReleaseIndex(const char* why);
    // Subscribes to the service's USN change stream so the local index stays live
    // (one reload when the service asks for a resync, then every applied change).
    void                          StartChangeStream();
    // Brings the service up on a worker (lazy start: the first search of this run).
    void                          EnsureServiceAsync();
    // Coalesces the requery after USN batches: the results view only, because the browse
    // list is refreshed by its own directory watch.
    // `fast` = the index changed and the result set cannot be patched in place (size/date
    // order), so a requery is needed soon; otherwise the refresh is only there to catch up
    // eventually (sizes, missed rows).
    void                          ScheduleAfterChanges(bool fast = true);
    // `allowEmptyQuery`: an empty search text means "match everything" (Everything-style)
    // when the results view is already shown; otherwise it switches back to browsing.
    // `revealInTree`: whether that switch should also expand/select the folder in the
    // normal tree (favourite clicks keep the normal tree untouched).
    void                          RunSearchNow(const std::wstring& text, bool allowEmptyQuery = false,
                                                bool revealInTree = true);
    // True once the mapping is loaded and the change stream is running.
    bool                          IndexReady() const;
    // True between the first switch to the results view and that mapping being published:
    // the views use it to show "loading index" instead of an empty result set.
    bool                          IndexLoading() const;
    // Favourites: a synthetic tree root holding paths the user pinned. Kept in
    // %APPDATA%\PrettyText\explorer.favorites (one "D<TAB>path" / "F<TAB>path"
    // line each, so no disk probe is needed when the tree is built).
    struct Favorite {
        std::wstring path;
        // Caption in the tree. Empty means "use the leaf name of `path`", so the label
        // follows the folder unless the user asked for a different name.
        std::wstring alias;
        bool         isDir = false;
    };
    // True for a node that lives directly under the favourites group (those are
    // flat path records, not navigation nodes).
    bool IsFavoriteNode(element_ui::TreeBaseItem* item) const;
    // The synthetic "favourites" group root (has no path).
    bool IsFavoritesGroup(element_ui::TreeBaseItem* item) const;

    // `alias` (optional) is the name shown in the tree instead of the leaf name; the menu
    // only asks for one when a single path is added, so several paths ignore it.
    void AddToFavorites(const std::vector<std::wstring>& paths,
                        const std::wstring& alias = std::wstring());
    // Renames an existing favourite (empty `alias` restores the leaf name).
    bool SetFavoriteAlias(const std::wstring& path, const std::wstring& alias);
    // Caption a favourite uses when no alias is set: the leaf name of `path` (a drive root
    // keeps "C:"). Also the default the "name" prompt starts with.
    static std::wstring DefaultFavoriteCaption(const std::wstring& path);
    // Caption the favourite for `path` currently shows (empty when it is not a favourite).
    std::wstring FavoriteCaption(const std::wstring& path) const;
    void RemoveFromFavorites(const std::vector<std::wstring>& paths);
    bool IsFavorite(const std::wstring& path) const;

    // Sidebar tree filter: matches the nodes already loaded in the tree (caption
    // substrings only), so the sidebar box never touches the index.
    void SetTreeFilter(const std::wstring& text);
    const std::wstring& TreeFilter() const { return _treeFilter; }

    // Whether a folder node is known to have children. Used to hide the expand
    // glyph of empty folders (the state is resolved while listing the parent).
    enum DirChildState { DirChildren_Unknown = 0, DirChildren_None, DirChildren_Some };
    DirChildState ChildrenState(element_ui::TreeBaseItem* item) const;

    // Loads the drives and selects the first one. Safe to call repeatedly.
    void EnsureLoaded();    // Debounced search; empty text returns to the browse tree.
    void RunSearch(const std::wstring& text, bool immediate = false);
    // --- virtual result rows (body list) --------------------------------
    // `index` is the row position in the flat result list; the tree keeps only
    // the browse folder tree in results mode.
    struct ResultRow {
        std::wstring name;
        std::wstring folder;
        uint64_t     size = 0;
        int64_t      mtime = 0;
        bool         isDir = false;
    };
    // -1 when the list shows folder contents (browse mode).
    int  RowCount() const;
    // false while the row's page is still being fetched.
    bool GetRow(int index, ResultRow& row);
    std::wstring RowPath(int index) const;

    // Folder currently shown by the browse list (empty when none).
    const std::wstring& CurrentFolder() const { return _currentFolder; }
    // Folder a fresh explorer opens on (the user's desktop); empty when the shell
    // cannot resolve it.
    static const std::wstring& DefaultStartFolder();
    // Full path of the selected list item (empty when nothing is selected).
    const std::wstring& SelectedItem() const { return _selectedItem; }
    void SetSelectedItem(const std::wstring& path);
    // View switching: the tree/browse side and the search side are independent.
    // The tree never filters the result list; a button left of the search box
    // moves between "browse the selected folder" and "search results".
    bool IsSearchView() const { return Mode_Results == _mode; }
    // Last non-empty keyword executed in the search view. The view restores it into the search
    // box when it switches back to results (the box is cleared while browsing so the folder
    // listing is never filtered by a leftover keyword).
    const std::wstring& LastSearch() const { return _lastSearch; }
    void ToggleView();
    // The view button switches to results without a keyword: the box text when there is
    // one, otherwise everything. Focusing the search box does not switch modes.
    void EnterSearchView(const std::wstring& text);
    // Leaves the search view and browses `folder` (drill-in from the result list).
    void BrowseTo(const std::wstring& folder);
    // Re-lists the current browse folder (the browse rows come from the file system, not from
    // the index, so a delete/rename done here has to re-read it).
    void RefreshBrowseList();
    // Navigates the list to `folder` and syncs the address bar (no reveal).
    void SetFolder(const std::wstring& folder);
    // Address bar / list navigation: also reveals the folder in the tree.
    void NavigateTo(const std::wstring& folder);
    // Tree selection: folders navigate, files only update the address bar.
    void SelectTreeItem(element_ui::TreeBaseItem* item);
    // Loads the children of a node when it is expanded for the first time.
    void EnsureChildrenLoaded(element_ui::TreeBaseItem* item);
    // Remembers the user's expand/collapse so it survives a tree rebuild.
    void SetItemExpanded(element_ui::TreeBaseItem* item, bool expanded);
    // Expands or collapses every node of the current tree (no lazy loading).
    void ExpandAll(bool expand);
    // Reloads whatever is shown after a shell action changed files on disk.
    void RefreshAfterShellAction();
    // Drops the tree nodes of `gonePaths` (paths a drop has moved away) and re-lists the
    // current folder. Targeted on purpose: RefreshAfterShellAction() rebuilds the whole tree,
    // which throws away the scroll position, the expansion state and the selection.
    void RemoveMovedNodes(const std::vector<std::wstring>& gonePaths);
    // Reflects a finished drop of `paths` into `targetDir` in the tree and the list, without
    // rebuilding either: the rows a move took away go, the dropped folders are inserted in
    // place. Paths are the ones that were dragged (their old location).
    void ApplyDropResult(const std::wstring& targetDir, const std::vector<std::wstring>& paths);

private:
    ExplorerModel();

    // Ensures the search service is reachable before a query runs. The first call
    // may launch it (lazy start, UAC); afterwards a failed attempt is remembered so
    // the prompt is never repeated per keystroke. Blocking: call from a worker.
    bool EnsureService();
    std::shared_ptr<PrettyTextSrvProvider> srvProvider() const;
    // Folder enumeration for the tree and the browse list (never searches).
    std::shared_ptr<IFolderEnumerator> folderEnumerator() const { return _local; }

    // Result caps: a quick set while typing, the complete set after a pause.
    // Delay between the quick result set and the full refinement.

    // Runs the query on a worker and swaps in its id set; rows are then built on
    // demand by GetRow/RowPath (local index, ~2 us per row).
    void StartQuery();
    bool PartialIndex() const;      // fewer volumes mapped than generations on disk
    // Re-orders the rows already on screen (a column click): no scan, no requery.
    void StartSort();
    // Records a failed query for the status bar (UI thread).
    void SetSearchError(const std::string& error);
    void DispatchPendingSearch();
    void LoadDrives();
    // Applies the tree filter to every loaded node (empty filter shows everything).
    void ApplyTreeFilter();
    void LoadFolderIntoTree(element_ui::TreeBaseItem* dirItem, const std::wstring& path,
                            uint64_t gen);
    void AddTreeChild(element_ui::TreeBaseItem* parent, const FileEntry& entry);
    void FillList(const std::wstring& folder);
    // Rebuilds `_listEntries` (".." row + filtered folder listing) without notifying.
    void RebuildListEntries();
    // Rebuilds `_listEntries` and notifies the view that the whole list changed.
    void RefilterList();

    // Search results: hits keep their provider order but are placed into their
    // real folder hierarchy, with single-child chains compressed.
    element_ui::TreeBaseItem* NewDirNode(element_ui::TreeBaseItem* parent,
                                         const std::wstring& label,
                                         const std::wstring& path);
    // A root node with no filesystem path (e.g. the favourites group): selecting it
    // only toggles its expansion.
    element_ui::TreeBaseItem* NewSyntheticRoot(const std::wstring& label);
    void AddFavoriteNode(const Favorite& favorite);
    void LoadFavorites();
    void SaveFavorites() const;
    static std::wstring FavoritesFilePath();
    // Tree node for one enumerated entry (the tree holds folders only). `insertBefore` keeps
    // the alphabetical order when a single entry is inserted into a folder that is already
    // laid out; nullptr appends.
    element_ui::TreeBaseItem* NewEntryNode(element_ui::TreeBaseItem* parent,
                                           const FileEntry& entry,
                                           element_ui::TreeBaseItem* insertBefore = nullptr);
    void ResetTree();
    // Removes one node and its subtree, purging the path indexes it owned. Does not notify.
    bool RemoveNode(const std::wstring& path);
    // Inserts a node for each folder in `newPaths` under `targetDir`, keeping the alphabetical
    // order the folder was read in. Files are not in the tree.
    void AddDroppedEntries(const std::wstring& targetDir,
                           const std::vector<std::wstring>& newPaths);

    // --- directory watch ---------------------------------------------------
    // Applies one watcher event to the tree (folders) and the browse list.
    void OnDirectoryCreated(const std::wstring& path);
    void OnDirectoryDeleted(const std::wstring& path);
    // Recomputes the watch handles: the browsed folder first, then the expanded tree folders.
    void UpdateDirectoryWatches();
    // Follows the folder the browse list shows; archive folders are not watched.
    void WatchBrowseFolder(const std::wstring& folder);
    // Applies one watcher event to the materialized folder listing and publishes a patch.
    void ApplyListPatch(const ListChange& change);
    // Builds an entry from the file system for a watcher event (no directory enumeration).
    bool EntryFromPath(const std::wstring& path, FileEntry& out) const;

    // Reveal: walks the path, loading missing levels one at a time.
    void RequestReveal(const std::wstring& folder);
    void ContinueReveal();
    void NotifyReveal(element_ui::TreeBaseItem* item);
    // Applies a pushed service state to the status bar item (UI thread).
    void PublishServiceStatus(bool reachable, bool ready, uint64_t indexGeneration);

    void SetState(int state);
    void NotifyTree();
    void NotifyTreeItems();
    void NotifyList();
    void NotifyList(const ListChange& change);
    void NotifySelectionChanged();
    // Asks the owner for a password, unless the user already dismissed that prompt.
    void NotifyPasswordRequired(const std::wstring& archive, bool wrong);

    // Created once by the constructor and never replaced, so no locking is needed:
    // workers capture a copy of the shared_ptr they use.
    std::shared_ptr<PrettyTextSrvProvider>   _srvProvider;
    std::shared_ptr<LocalProvider>    _local;   // folder enumeration only
    std::shared_ptr<LocalIndexProvider> _index; // service database, queried locally
    std::atomic<bool>                 _indexLoading{ false };
    // Bumped when the service takes the generation back (MSG_MAINTENANCE): a mapping that was
    // being built in parallel is released instead of published.
    std::atomic<uint64_t>             _maintenanceEpoch{ 0 };
    // Set by the first switch to the results view: the index is not mapped before that
    // (startup stays free of a ~300 MB mapping the user may never ask for).
    std::atomic<bool>                 _indexRequested{ false };
    // True while the Explorer body view has the foreground (UI thread only). Kept here
    // because the status bar slot is shared: background updates must not publish to it.
    bool                              _bodyForeground = false;

    element_ui::DefaultFileDirTreeClient _treeClient;
    element_ui::TreeData                 _treeData;
    std::vector<Favorite>                _favorites;
    element_ui::TreeBaseItem*            _favoriteRoot = nullptr;
    std::wstring                         _treeFilter;      // lower-cased tree filter
    // Node -> full path, and lowercase path -> node (used by reveal).
    std::unordered_map<element_ui::TreeBaseItem*, std::wstring> _itemPaths;
    std::unordered_map<std::wstring, element_ui::TreeBaseItem*> _pathItems;

    // Full folder listing (no ".." row) and the rows currently shown by the browse list.
    std::vector<FileEntry> _listAllEntries;
    // Order chosen in the header (column + direction), kept across re-listings and folders.
    int                    _browseSortColumn = 0;
    bool                   _browseSortDesc   = false;
    std::vector<FileEntry> _listEntries;
    std::wstring           _listFolder;      // folder the listing belongs to (for "..")
    std::wstring           _listFilter;      // lower-cased browse filter
    std::wstring           _selectedItem;   // full path shown by the address bar
    std::vector<Observer*> _observers;
    // Directories whose children are being loaded; cleared with the tree.
    std::unordered_set<std::wstring> _loadingDirs;
    // Lowercase folder path -> has at least one child (probed while listing).
    std::unordered_map<std::wstring, bool> _dirHasChildren;
    // Directories the user expanded explicitly, restored after a rebuild.
    std::unordered_set<std::wstring> _expandedPaths;
    // Folders whose children were enumerated (also when the folder was empty), so a later
    // child can be inserted without re-expanding.
    std::unordered_set<std::wstring> _loadedDirs;

    // Directory watches (UI thread). One non-recursive watch per folder; the browsed folder
    // is watched first, the expanded tree folders fill the remaining handle budget.
    ZwIocpDirectoryChanges              _dirWatch;
    std::map<std::wstring, std::wstring> _treeWatchPaths;   // lower path -> watcher path
    std::map<std::wstring, std::wstring> _watchedFolders;   // lower path -> watcher path
    std::wstring                         _browseWatchPath;  // lower path, empty when none
    bool                                 _watchCapLogged = false;

    std::wstring _currentFolder;
    std::wstring _lastSearch;
    std::wstring _resultQuery;                   // query of the displayed results
    uint32_t     _sort = 0;                      // server-side result order
    // Client-side query coalescing: only one search runs at a time and the
    // latest request is kept while it is in flight.
    std::wstring _searchRequested;               // text of the last accepted request
    std::wstring _pendingSearch;
    // One-shot: a row that could not be built already asked for a refresh.
    std::atomic<bool> _rowMissHandled{ false };
    bool         _searchInFlight = false;
    bool         _pendingSearchValid = false;
    bool         _sortPending = false;             // header click while a query ran
    // Lazy start: the first query of this run may launch the service once, and
    // `_serviceReady` caches whether the service is currently reachable. Searches
    // require it: there is no in-process index copy any more.
    std::atomic<bool>         _serviceStartAttempted{ false };
    std::atomic<bool>         _serviceReady{ false };
    std::atomic<bool>         _serviceStarting{ false };
    std::atomic<bool>         _streamStarted{ false };
    // Set right after a load: the first query has to wait for the delta subscription
    // (MSG_SUBSCRIBE_ACK) so the name-ordered index is built from a file whose later changes
    // are guaranteed to arrive as deltas.
    std::atomic<bool>         _queryAfterSubscribe{ false };
    // Change-stream retry bookkeeping (UI thread): back off on failure and log the
    // reason only once, instead of one warning per stream start.
    // Time the current "start the service" attempt began (0 = none in flight); a
    // blocked worker (e.g. a UAC dialog nobody answers) must not latch it forever.
    uint64_t                  _serviceStartingTick = 0;
    std::string               _streamError;
    int64_t                   _refreshTaskId = 0;   // coalesced post-change refresh
    uint64_t                  _refreshScheduledTick = 0;   // when that refresh was armed
    bool                      _refreshFast = false;        // armed with the short delay
    // Rate limits for the two refresh paths that used to repeat on a busy volume: a fast
    // requery and a full reload triggered by the "partial index" check.
    uint64_t                  _lastFastRefreshTick = 0;
    uint64_t                  _lastPartialReloadTick = 0;
    // Last reason logged while the index load waited for the service (see EnsureIndexLoaded).
    std::string               _indexWaitNote;
    // Generation the mapped index was loaded from; a changing push triggers a reload.
    uint64_t                  _indexGeneration = 0;
    // Reason the last query failed (status bar); empty while searching works.
    std::string               _searchError;
    // Index service indicator (status bar): last text the model applied.
    std::string               _serviceStatusText;
    // Guards the one-shot status query (EnsureServiceStatus).
    std::atomic<bool>         _statusProbeRunning{ false };
    uint32_t                  _totalHits = 0;
    uint64_t                  _resultGen = 0;
    std::wstring _revealPath;                    // pending reveal target
    std::unordered_set<std::wstring> _revealTried;

    // Bumped on every tree/list reset. Async results carrying an older value
    // are dropped, so late workers never touch freed tree items.
    uint64_t _treeGen = 0;
    uint64_t _listGen = 0;

    // Archive passwords and the archives whose prompt the user dismissed, keyed by lower-case
    // path. Session only: nothing is written to disk.
    std::map<std::wstring, std::wstring> _archivePasswords;
    std::set<std::wstring>               _archivePasswordDismissed;
    int64_t  _searchDelayTaskId = 0;
    // Timestamp of the last keystroke, used by the timing logs.
    uint64_t _searchStartTick = 0;

    std::atomic<int> _state{ State_Connecting };
    Mode             _mode = Mode_Browse;
    bool             _loaded = false;
};

} // namespace editor_app
