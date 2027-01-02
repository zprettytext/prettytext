#include "stdafx.h"
#define JSON_USE_IMPLICIT_CONVERSIONS 0
#include <algorithm>
#include <cctype>
#include <chrono>
#include "nlohmann/json.hpp"
#include <infra/base64.hpp>
#include "PrettyUtils/base/io/PrettyUtilsDb.h"
#include "HomeRecent.h"

namespace editor_app {
namespace {

using json = nlohmann::json;

const char   kStoreKey[]  = "home.recent.items";
const size_t kMaxIconSize = 48 * 1024; // one favicon, base64
const size_t kMaxShellDirs = 10;       // directories/sessions kept per shell

int64_t NowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

bool HasPrefix(const std::string& text, const char* prefix)
{
    const size_t n = std::char_traits<char>::length(prefix);
    return text.size() >= n && 0 == text.compare(0, n, prefix);
}

char const* KindTag(HomeRecentKind kind)
{
    switch (kind) {
    case HomeRecentKind::web: return "w";
    case HomeRecentKind::cmd: return "c";
    case HomeRecentKind::tile:
    default: return "t";
    }
}

HomeRecentKind KindFromTag(const std::string& tag)
{
    if (tag == "w") return HomeRecentKind::web;
    if (tag == "c") return HomeRecentKind::cmd;
    return HomeRecentKind::tile;
}

// "cmd.exe" is how the settings store most shells; the shell icon lookup and
// CreateProcess both want a full path.
std::string ResolveShellExe(const std::string& exe)
{
    if (exe.empty()) {
        return exe;
    }
    const std::wstring wexe = ZW_UTF2W(exe);
    if (wexe.find_first_of(L"\\/") != std::wstring::npos) {
        return exe;
    }
    wchar_t found[MAX_PATH] = {};
    if (::SearchPathW(nullptr, wexe.c_str(), L".exe", MAX_PATH, found, nullptr) > 0) {
        return ZW_W2UTF(found);
    }
    return exe;
}

} // namespace

// ---- keys -----------------------------------------------------------------

std::string HomeRecentStore::TileKey(const std::string& tile_id)
{
    return "tile:" + tile_id;
}

std::string HomeRecentStore::NormalizeUrl(const std::string& url)
{
    std::string result = url;
    const size_t hash = result.find('#');
    if (std::string::npos != hash) {
        result.resize(hash);
    }
    // Lower-case scheme and host only: a path is case sensitive.
    const size_t scheme = result.find("://");
    if (std::string::npos != scheme) {
        const size_t host_begin = scheme + 3;
        const size_t slash      = result.find('/', host_begin);
        const size_t host_end   = (std::string::npos == slash) ? result.size() : slash;
        for (size_t i = 0; i < host_end && i < result.size(); ++i) {
            result[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(result[i])));
        }
    }
    while (!result.empty() && result.back() == '/') {
        result.pop_back();
    }
    return result;
}

std::string HomeRecentStore::WebKey(const std::string& url)
{
    return "web:" + NormalizeUrl(url);
}

std::string HomeRecentStore::CmdKey(int index)
{
    return "cmd:" + std::to_string(index);
}

std::string HomeRecentStore::CmdGroupKey(const std::string& item_key)
{
    if (!HasPrefix(item_key, "cmd:")) {
        return item_key;
    }
    const size_t bar = item_key.find('|');
    return (std::string::npos == bar) ? item_key : item_key.substr(0, bar);
}

// ---- lifetime -------------------------------------------------------------

HomeRecentStore& HomeRecentStore::Singleton()
{
    // Deliberately leaked: everything else in the process keeps calling into it
    // while the app tears down, so there is no safe destruction point.
    static HomeRecentStore* store = new HomeRecentStore();
    return *store;
}

HomeRecentStore::HomeRecentStore() = default;

void HomeRecentStore::EnsureLoaded()
{
    if (_loaded) {
        return;
    }
    _loaded = true;

    std::string raw;
    if (!PrettyUtilsDb::Singleton().GetProperty(kStoreKey, raw) || raw.empty()) {
        return;
    }
    json doc = json::parse(raw, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        LOG(WARNING) << "[HomeRecent] invalid saved list, starting empty";
        return;
    }
    const json& arr = doc["items"];
    if (!arr.is_array()) {
        return;
    }
    for (const auto& node : arr) {
        if (!node.is_object()) {
            continue;
        }
        HomeRecentItem item;
        item.kind  = KindFromTag(node.value("k", std::string()));
        item.key   = node.value("key", std::string());
        item.title = node.value("title", std::string());
        item.url   = node.value("url", std::string());
        item.icon  = node.value("icon", std::string());
        item.shell = node.value("shell", std::string());
        item.cwd   = node.value("cwd", std::string());
        item.command = node.value("command", std::string());
        item.restorable = node.value("restorable", false);
        item.captured_at = node.value("captured_at", int64_t(0));
        item.index = node.value("index", 0);
        item.ts    = node.value("ts", int64_t(0));
        if (item.key.empty()) {
            continue;
        }
        _items.push_back(std::move(item));
    }
}

void HomeRecentStore::Save() const
{
    json doc;
    doc["v"] = 1;
    json arr = json::array();
    for (const auto& item : _items) {
        json node;
        node["k"]   = KindTag(item.kind);
        node["key"] = item.key;
        if (!item.title.empty()) node["title"] = item.title;
        if (!item.url.empty())   node["url"]   = item.url;
        if (!item.icon.empty())  node["icon"]  = item.icon;
        if (!item.shell.empty()) node["shell"] = item.shell;
        if (!item.cwd.empty())   node["cwd"]   = item.cwd;
        if (HomeRecentKind::cmd == item.kind) {
            node["index"] = item.index;
            if (!item.command.empty()) node["command"] = item.command;
            if (item.restorable) node["restorable"] = true;
            if (item.captured_at != 0) node["captured_at"] = item.captured_at;
        }
        node["ts"] = item.ts;
        arr.push_back(std::move(node));
    }
    doc["items"] = std::move(arr);
    try {
        PrettyUtilsDb::Singleton().SetProperty(kStoreKey, doc.dump());
    } catch (const std::exception& e) {
        LOG(ERROR) << "[HomeRecent] failed to persist: " << e.what();
    }
}

void HomeRecentStore::Notify()
{
    if (_on_change) {
        _on_change();
    }
}

// ---- queries --------------------------------------------------------------

const std::vector<HomeRecentItem>& HomeRecentStore::Items()
{
    EnsureLoaded();
    return _items;
}

bool HomeRecentStore::Empty()
{
    EnsureLoaded();
    return _items.empty();
}

const HomeRecentItem* HomeRecentStore::Find(const std::string& key)
{
    EnsureLoaded();
    for (const auto& item : _items) {
        if (item.key == key) {
            return &item;
        }
    }
    return nullptr;
}

// ---- writes ---------------------------------------------------------------

void HomeRecentStore::Touch(HomeRecentItem item)
{
    EnsureLoaded();
    item.ts = NowMs();

    for (auto it = _items.begin(); it != _items.end(); ++it) {
        if (it->key != item.key) {
            continue;
        }
        // Keep what the previous record had already learned. A normal open
        // (no command) must not erase a saved scene snapshot.
        if (item.icon.empty())  item.icon  = it->icon;
        if (item.shell.empty()) item.shell = it->shell;
        if (HomeRecentKind::cmd == item.kind && item.command.empty()) {
            item.command     = it->command;
            item.restorable  = it->restorable;
            item.captured_at = it->captured_at;
        } else if (HomeRecentKind::cmd == item.kind && !item.command.empty()) {
            item.restorable = true;
        }
        _items.erase(it);
        break;
    }
    _items.insert(_items.begin(), std::move(item));

    if (HomeRecentKind::cmd == _items.front().kind) {
        CapShell(_items.front().index);
    }
    Save();
    Notify();
}

void HomeRecentStore::CapShell(int index)
{
    size_t seen = 0;
    for (auto it = _items.begin(); it != _items.end();) {
        if (HomeRecentKind::cmd == it->kind && it->index == index) {
            if (++seen > kMaxShellDirs) {
                it = _items.erase(it);
                continue;
            }
        }
        ++it;
    }
}

// A url the Home catalog owns is recorded as that catalog tile, so the same
// thing never shows up twice with two different keys.
std::string HomeRecentStore::ResolveWebKey(const std::string& url)
{
    const std::string normalized = NormalizeUrl(url);
    if (normalized.empty()) {
        return {};
    }
    if (_url_to_tile) {
        std::string tile = _url_to_tile(url);
        if (tile.empty()) {
            tile = _url_to_tile(normalized);
        }
        if (!tile.empty()) {
            return TileKey(tile);
        }
    }
    return WebKey(normalized);
}

void HomeRecentStore::AddTile(const std::string& tile_id, const std::string& title)
{
    if (tile_id.empty()) {
        return;
    }
    HomeRecentItem item;
    item.kind  = HomeRecentKind::tile;
    item.key   = TileKey(tile_id);
    item.title = title;
    Touch(std::move(item));
}

void HomeRecentStore::AddWeb(const std::string& url, const std::string& title)
{
    const std::string key = ResolveWebKey(url);
    if (key.empty()) {
        return;
    }
    HomeRecentItem item;
    item.kind  = HasPrefix(key, "tile:") ? HomeRecentKind::tile : HomeRecentKind::web;
    item.key   = key;
    item.title = title;
    if (HomeRecentKind::web == item.kind) {
        item.url = NormalizeUrl(url);
        if (const HomeRecentItem* old = Find(key)) {
            item.icon = old->icon;
            if (item.title.empty()) item.title = old->title;
        }
    }
    Touch(std::move(item));
}

void HomeRecentStore::AddCmd(int index, const std::string& shell_name,
                             const std::string& shell_exe, const std::string& cwd,
                             const std::string& command, int64_t captured_at,
                             const std::string& session)
{
    HomeRecentItem item;
    item.kind  = HomeRecentKind::cmd;
    item.index = index;
    item.key   = CmdKey(index) + "|" + cwd;
    // A console tab is its own record: two sessions in one directory must not
    // overwrite each other. An empty id keeps the folder-only key used by
    // callers without a terminal session and by records saved before this.
    if (!session.empty()) {
        item.key += "|" + session;
    }
    item.title = shell_name.empty() ? ("shell " + std::to_string(index)) : shell_name;
    item.shell = ResolveShellExe(shell_exe);
    item.cwd   = cwd;
    item.command = command;
    item.captured_at = captured_at;
    item.restorable = !command.empty();
    Touch(std::move(item));
}

bool HomeRecentStore::TakeCmdRestore(int index, const std::string& cwd,
                                     const std::string& command)
{
    EnsureLoaded();
    for (auto& item : _items) {
        if (HomeRecentKind::cmd != item.kind || item.index != index || item.cwd != cwd) {
            continue;
        }
        // The scene is identified by its command: several sessions can share a
        // directory, but a row always carries the exact text captured for it.
        if (!item.restorable || item.command.empty() || item.command != command) {
            continue;
        }
        LOG(INFO) << "[SessionRestore] take: " << item.key
                  << " cmd='" << item.command << "'";
        return true;
    }
    LOG(INFO) << "[SessionRestore] take: no snapshot for cmd:" << index
              << "|" << cwd << " cmd='" << command << "'";
    return false;
}

void HomeRecentStore::UpdateWebTitle(const std::string& url, const std::string& title)
{
    if (title.empty()) {
        return;
    }
    EnsureLoaded();
    const std::string key = ResolveWebKey(url);
    if (key.empty()) {
        return;
    }
    for (auto& item : _items) {
        if (item.key != key || item.title == title) {
            continue;
        }
        item.title = title;
        Save();
        Notify();
        return;
    }
}

void HomeRecentStore::UpdateWebIcon(const std::string& url, const std::string& raw_icon)
{
    if (raw_icon.empty() || raw_icon.size() > kMaxIconSize) {
        return;
    }
    EnsureLoaded();
    const std::string key = ResolveWebKey(url);
    if (key.empty()) {
        return;
    }
    std::string encoded;
    try {
        encoded = cycfi::base64_encode(std::basic_string_view<std::byte>(
            reinterpret_cast<const std::byte*>(raw_icon.data()), raw_icon.size()));
    } catch (...) {
        return;
    }
    for (auto& item : _items) {
        if (item.key != key || item.icon == encoded) {
            continue;
        }
        item.icon = encoded;
        Save();
        Notify();
        return;
    }
}

void HomeRecentStore::Remove(const std::string& key)
{
    if (key.empty()) {
        return;
    }
    EnsureLoaded();
    const bool group = HasPrefix(key, "cmd:") && std::string::npos == key.find('|');

    const size_t before = _items.size();
    _items.erase(std::remove_if(_items.begin(), _items.end(),
                                [&key, group](const HomeRecentItem& item) {
                                    return group ? CmdGroupKey(item.key) == key
                                                 : item.key == key;
                                }),
                 _items.end());
    if (_items.size() == before) {
        return;
    }
    Save();
    Notify();
}

void HomeRecentStore::Clear()
{
    EnsureLoaded();
    if (_items.empty()) {
        return;
    }
    _items.clear();
    Save();
    Notify();
}

void HomeRecentStore::SetOrder(std::vector<HomeRecentItem> items)
{
    EnsureLoaded();
    for (auto& item : items) {
        if (item.ts <= 0) {
            item.ts = NowMs();
        }
    }
    _items = std::move(items);
    Save();
    Notify();
}

} // namespace editor_app
