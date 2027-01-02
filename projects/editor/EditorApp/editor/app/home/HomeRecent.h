#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace editor_app {

// What a recent entry points at. The tag is persisted, so the enum order is
// free but the JSON tags ("t"/"w"/"c") must not change.
enum class HomeRecentKind : uint8_t { tile = 0, web = 1, cmd = 2 };

// One thing the user opened, newest first in the store. Tiles and web apps are
// one entry each; a terminal is one entry per console session, so running
// different programs in the same folder leaves one entry each and the Home
// strip merges them back into a single shell tile with a scene drop-down.
struct HomeRecentItem {
    HomeRecentKind kind  = HomeRecentKind::tile;
    // "tile:<id>" | "web:<normalised url>" | "cmd:<index>|<cwd>[|<session>]"
    std::string    key;
    std::string    title;    // page title / shell name
    std::string    url;      // web only
    std::string    icon;     // web only: base64 of the favicon bytes
    std::string    shell;    // cmd only: the shell executable, for its icon
    std::string    cwd;      // cmd only: "" means "the editor's current folder"
    std::string    command;  // cmd only: long-running command to restore, if any
    bool           restorable = false; // cmd only: a scene snapshot was captured
    int64_t        captured_at = 0;    // cmd only: when the scene was captured, ms
    int            index = 0; // cmd only: console app index (EditorSetting::_cmd)
    int64_t        ts    = 0; // last use, ms since epoch
};

// Process-wide list of recently opened things. It is the single owner of the
// Home strip: tile launches, web apps and terminals all report here, and the
// Home app rebuilds its grid from Items() whenever the store changes. Leaked on
// purpose (like FileIconCache): a web app or a terminal can report after the
// Home tab is gone, and the store has no destruction order to get wrong.
class HomeRecentStore
{
public:
    static HomeRecentStore& Singleton();

    using ChangeHandler = std::function<void()>;
    // Maps a url to a Home catalog tile id, so an internal page opened as a web
    // app ("https://prettytext.localhost/reader") is recorded once, as that
    // tile, instead of twice under two keys. Returns "" when the url is a page
    // the Home catalog does not own.
    using UrlToTile = std::function<std::string(const std::string& url)>;

    void SetChangeHandler(ChangeHandler cb) { _on_change = std::move(cb); }
    void SetUrlToTile(UrlToTile fn) { _url_to_tile = std::move(fn); }

    const std::vector<HomeRecentItem>& Items();
    bool Empty();
    const HomeRecentItem* Find(const std::string& key);

    void AddTile(const std::string& tile_id, const std::string& title);
    void AddWeb(const std::string& url, const std::string& title);
    // `shell_exe` may be a bare name ("cmd.exe"); it is resolved to a full path
    // for the icon lookup, and kept as given when it cannot be found.
    // `session` is the console's WT_SESSION: two tabs in one directory keep
    // separate entries. An empty id falls back to the old one-entry-per-folder
    // key, which legacy records still use.
    void AddCmd(int index, const std::string& shell_name, const std::string& shell_exe,
                const std::string& cwd, const std::string& command = std::string(),
                int64_t captured_at = 0, const std::string& session = std::string());
    // Restore path: checks the scene for (index, cwd, command). The snapshot is
    // left in place so the same session can be restored again. Returns false
    // when the directory has no restorable scene with that command.
    bool TakeCmdRestore(int index, const std::string& cwd, const std::string& command);

    // Late metadata from the hosted page: the real title and its favicon. The
    // favicon arrives as the raw bytes the page reported; the store keeps it
    // base64 encoded so the JSON stays text-safe.
    void UpdateWebTitle(const std::string& url, const std::string& title);
    void UpdateWebIcon(const std::string& url, const std::string& raw_icon);

    // Exact key, or a whole shell group when the key has no directory part
    // ("cmd:1" removes every session recorded for that shell).
    void Remove(const std::string& key);
    void Clear();
    // Drag-reorder result: the exact item order the strip should show next.
    void SetOrder(std::vector<HomeRecentItem> items);

    static std::string TileKey(const std::string& tile_id);
    static std::string WebKey(const std::string& url);
    static std::string CmdKey(int index);
    static std::string CmdGroupKey(const std::string& item_key);
    static std::string NormalizeUrl(const std::string& url);

private:
    HomeRecentStore();
    void EnsureLoaded();
    void Notify();
    void Save() const;
    void CapShell(int index);
    void Touch(HomeRecentItem item);
    std::string ResolveWebKey(const std::string& url);

    std::vector<HomeRecentItem> _items;
    ChangeHandler               _on_change;
    UrlToTile                   _url_to_tile;
    bool                        _loaded   = false;
};

} // namespace editor_app
