#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "PrettyUtils/base/common/ZwWeakPtr.h"
#include <memory>

namespace editor_app {

// Nearly every tile takes its mark from the bundled icon font
// (PrettyRes/font/elements_basic.ttf) through `glyph`. The Windows Task Manager
// tile still has no code point there, so it is painted from canvas primitives.
enum class HomeIconKind { none = 0, pulse };

struct HomeTileDef {
    std::string              id;
    std::string              name;
    std::string              category;
    std::string              url;
    std::string              setting;
    std::vector<std::string> keywords;
    uint32_t                 glyph = 0;
    color                    accent;
    HomeIconKind             icon = HomeIconKind::none;
    std::string              exe;     // native tool launched from the app grid
    // --- recent-row extras; a catalog entry leaves all of these empty ---
    // A shell's sessions collapse into one tile whose drop-down lists these,
    // newest first. The same folder may appear more than once when it held
    // different programs, since every console session is its own record.
    std::vector<std::string> dirs;
    // Parallel to dirs: the long command captured when that session exited.
    // Empty means the row only reopens the folder (the tab closed at a prompt).
    std::vector<std::string> dir_restore_commands;
    std::string              icon_png;    // web entry: base64 favicon
    std::string              icon_path;   // terminal entry: shell exe for its icon
    int                      shell_index = -1; // terminal entry: console app index
    int                      app_type = -1;    // catalog entry: EditorAppType to open
};

struct HomeState {
    std::vector<std::string> appOrder;
    std::set<std::string>    pinned;
    // Hidden apps are deliberately session-only: the menu has no way to bring
    // them back, so persisting them would be a one-way door (same as web Home).
    std::set<std::string>    hidden;
};

class EDITOR_APP_CLASS HomeApp : public BaseApp
{
public:
  explicit HomeApp(view* view_);
  ~HomeApp() override;

  std::string GetName() override { return "HomeApp"; }
  bool Create(const EditorAppInitParas& paras) override;
  element* GetEditorView() override;
  std::any GetCmd(EditorAppGetCmd cmd) override;
  void OnThemeChanged() override;
  void OnViewReady() override;

private:
  void LoadState();
  void SaveState() const;
  void RebuildGrids();
  // Re-runs the layout of the whole Home tree; the scroll viewport needs it
  // because it scrolls by shifting the content with a negative top margin.
  void Relayout();

  void LaunchTile(const HomeTileDef& def);
  void LaunchCatalogTile(const HomeTileDef& def);
  void LaunchRecentWeb(const HomeTileDef& def);
  void LaunchRecentCmd(const HomeTileDef& def, const std::string& cwd); // cwd only, no restore
  void RestoreCmdSession(const HomeTileDef& def, const std::string& cwd,
                         const std::string& command); // restore a saved scene
  void LaunchConsoleNew(const HomeTileDef& def); // default open, no scene restore
  void ShowCmdSessions(const HomeTileDef& def, const point& pos);
  void ShowDirMenu(const HomeTileDef& def, const point& pos);
  void OnTileContextMenu(const HomeTileDef& def, const point& pos);

  void TogglePin(const std::string& id);
  void HideApp(const std::string& id);
  // The recent strip is built from HomeRecentStore: tiles, web apps and
  // terminals report there, and the store notifies us to rebuild.
  std::vector<HomeTileDef> BuildRecentDefs();
  void ReorderRecent(const std::string& src, const std::string& dst);
  void RemoveRecent(const std::string& key);

  void OnSearchTextChange(const std::string& text);
  void ShowSearchResults();
  void HideSearchResults();
  void OnSearchKey(const event_para& p, event_out_para& o);
  void ChooseSearchResult(int index);
  void FocusSearch();

  // Tile drag reorder. The recent grid rewrites HomeRecentStore's order (a
  // terminal group moves as a whole), the app grid rewrites HomeState::appOrder.
  void OnTileDragStart(const std::string& id);
  void OnTileDragMove(const point& pos);
  void OnTileDragEnd(const point& pos);
  int  DragHitIndex(element* grid, const point& pos) const;
  void ReorderList(std::vector<std::string>& list, const std::string& src,
                   const std::string& dst);
  void ClearDrag();

  // Step 3: transient toast.
  void ShowToast(const std::string& text);
  void HideToast();

  // Opens the AI page in the right-hand pane; a non-empty question is handed to it
  // (the page pulls it from the host when it is ready).
  void AskAIPane();
  void AskAIPane(const std::string& question);

  const HomeTileDef* FindTile(const std::string& id) const;
  HomeTileDef*       FindAppByName(const std::string& text);
  std::vector<HomeTileDef> OrderedApps() const;
  std::vector<HomeTileDef> SearchApps(const std::string& text) const;

  element* _root       = nullptr;
  element* _recentGrid = nullptr;
  element* _appsGrid   = nullptr;
  // Scroll container holding the three grids below the header.
  element* _viewport   = nullptr;

  std::vector<HomeTileDef> _catalog;
  HomeState                _state;
  std::vector<HomeTileDef> _searchResults;

  // Drag-reorder state (session only).
  std::string _dragId;
  element*    _dragGrid = nullptr;
  bool        _dragging = false;

  // Shell icons arrive asynchronously from FileIconCache; this listener repaints
  // the recent row once one is ready. _iconWeak keeps a stale notification from
  // reaching a destroyed Home app.
  int64_t   _iconListener = 0;
  ZwWeakPtr _iconWeak;

  // Toast layer.
  element* _toastLayer = nullptr;
  int64_t  _toastTask  = -1;

  // Control ids: local to Home, past the editor-app control id range.
  static constexpr int64_t kSearchBoxId  = 0x00402000;
  static constexpr int64_t kSearchMenuId = 0x00402001;
  static constexpr int64_t kTileMenuId   = 0x00402002;
  element* _searchBox = nullptr;
};

// The home grid's app catalog, shared with the AI page's `open_app` tool: the assistant
// may open exactly what the home page shows, and nothing else. The catalog does not need
// a Home tab to exist — it is the same static list the home page renders.
const std::vector<HomeTileDef>& HomeAppCatalog();

// Resolve an app by id or by a spoken/typed name (same matching as the home search).
const HomeTileDef* FindHomeApp(const std::string& name);

// Open a catalog entry: a web page, a Windows tool, a settings page or a built-in app.
// `hostView` is the main view; the web/app-type entries go through its notify handlers.
bool LaunchHomeApp(const HomeTileDef& def, view* hostView);

} // namespace editor_app
