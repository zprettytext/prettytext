// ---------------------------------------------------------------------------
// FileIconCache.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "FileIconCache.h"




namespace editor_app {
namespace {

constexpr float kIconLogicalSize = 16.f;

// Lower-case extension of a leaf name, or empty when there is none / it is odd.
std::wstring ExtensionOf(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    if (std::wstring::npos == dot || dot == 0 || dot + 1 >= name.size()) return {};
    std::wstring ext = name.substr(dot + 1);
    if (ext.size() > 16) return {};
    for (wchar_t& c : ext) c = (wchar_t)::CharLowerW((LPWSTR)(uintptr_t)c);
    return ext;
}

// Turns the cache key into the probe path + attributes SHGetFileInfoW expects.
// Returns true when the icon must be read from the real path (i.e. no fake
// attributes: that is how special folders and volumes get their own icon).
bool KeyToProbe(const std::wstring& key, std::wstring& probePath, DWORD& attrs) {
    // The favourites group has no path; use the shell's Favorites folder icon.
    if (key == L"<favorites>") {
        PWSTR raw = nullptr;
        if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Favorites, KF_FLAG_DEFAULT, nullptr, &raw)) &&
            nullptr != raw) {
            probePath = raw;
            ::CoTaskMemFree(raw);
            attrs = FILE_ATTRIBUTE_DIRECTORY;
            return true;
        }
        probePath = L"folder";
        attrs     = FILE_ATTRIBUTE_DIRECTORY;
        return false;
    }

    static const std::wstring kPathPrefix = L"path:";
    if (key.size() > kPathPrefix.size() &&
        0 == key.compare(0, kPathPrefix.size(), kPathPrefix)) {
        probePath = key.substr(kPathPrefix.size());
        if (probePath.size() == 2 && probePath[1] == L':') probePath += L'\\';
        // Shortcuts are files; the rest are special folders / volumes. The attributes are
        // ignored on a real-path lookup, but keep them accurate for clarity.
        attrs = (ExtensionOf(probePath) == L"lnk") ? FILE_ATTRIBUTE_NORMAL
                                                   : FILE_ATTRIBUTE_DIRECTORY;
        return true;
    }
    if (key == L"<dir>") {
        probePath = L"folder";
        attrs     = FILE_ATTRIBUTE_DIRECTORY;
        return false;
    }
    if (key == L"<drive>") {
        probePath = L"C:\\";
        attrs     = FILE_ATTRIBUTE_DIRECTORY;
        return false;
    }
    if (key == L"<file>") {
        probePath = L"file";
        attrs     = FILE_ATTRIBUTE_NORMAL;
        return false;
    }
    // "x.txt" + FILE_ATTRIBUTE_NORMAL: the classic "icon for this type" trick,
    // usable without the file existing.
    probePath = L"x." + key;
    attrs     = FILE_ATTRIBUTE_NORMAL;
    return false;
}

// Rasterises the icon for `key`; nullptr when the shell has none. Runs on a TaskManager worker
// thread, where every call is allowed to block, and where BackendTaskPool has already
// initialised a COM apartment. Touches no cache state: the caller merges the result on the UI
// thread.
std::shared_ptr<cycfi::elements::pixmap> LoadIcon(const std::wstring& key, float scale) {
    std::wstring probe;
    DWORD        attrs  = FILE_ATTRIBUTE_NORMAL;
    const bool   byPath = KeyToProbe(key, probe, attrs);

    SHFILEINFOW sfi{};
    const UINT flags = SHGFI_ICON | SHGFI_USEFILEATTRIBUTES |
                       (scale >= 1.25f ? SHGFI_LARGEICON : SHGFI_SMALLICON);
    // Real paths (special folders, volumes) read their actual icon; everything
    // else is a pure table lookup by file type and never touches disk.
    const UINT realFlags = (byPath || key == L"<drive>")
                               ? (SHGFI_ICON | (scale >= 1.25f ? SHGFI_LARGEICON
                                                               : SHGFI_SMALLICON))
                               : flags;

    std::shared_ptr<cycfi::elements::pixmap> pm;
    if (!::SHGetFileInfoW(probe.c_str(), attrs, &sfi, sizeof(sfi), realFlags) ||
        nullptr == sfi.hIcon) {
        LOG(WARNING) << "[Explorer/icon] no icon for key=" << ZW_W2UTF(key).c_str();
    } else {
        try {
            pm = std::make_shared<cycfi::elements::pixmap>((void*)sfi.hIcon, scale);
        } catch (...) {
            pm.reset();
        }
        ::DestroyIcon(sfi.hIcon);
        if (!pm) LOG(WARNING) << "[Explorer/icon] rasterize failed for key="
                              << ZW_W2UTF(key).c_str();
    }

    return pm;
}

} // namespace

// UI-thread only from here on: nothing in Impl is touched by a worker task, which is why
// there is no lock (see the header). `queued` doubles as the "a lookup is in flight" marker
// so one key never spawns two shell lookups.
struct FileIconCache::Impl {
    struct Listener {
        int64_t               id = 0;
        base::WeakPtr<bool>   owner;
        IconListener          cb;
    };

    std::set<std::wstring>                                           queued;
    std::map<std::wstring, std::shared_ptr<cycfi::elements::pixmap>> icons;
    std::vector<Listener>                                            listeners;
    int64_t                                                          nextListenerId = 1;
    float                                                            scale          = 1.f;
};

FileIconCache::FileIconCache() : _impl(new Impl) {}

FileIconCache& FileIconCache::Singleton() {
    // Leaked on purpose: the cache lives on the UI thread for the whole process, so it has
    // no destruction order to get wrong and a lookup still in flight at shutdown cannot
    // touch a destroyed object - every task may capture a plain `this`.
    static FileIconCache* cache = new FileIconCache();
    return *cache;
}

void FileIconCache::SetScale(float scale) {
    if (std::abs(scale - _impl->scale) < 0.01f) return;
    // Icons were rasterised for the old DPI: drop them and rebuild on demand.
    _impl->scale = scale;
    _impl->icons.clear();
    _impl->queued.clear();      // lookups still in flight are dropped by MergeIcon
    // The placeholders are back: let the views repaint and re-request them.
    NotifyListeners();
}

int64_t FileIconCache::AddListener(ZwWeakPtr& owner, IconListener cb) {
    Impl::Listener entry;
    entry.id    = _impl->nextListenerId++;
    entry.owner = owner.GetWeakPtr();
    entry.cb    = std::move(cb);
    const int64_t id = entry.id;
    _impl->listeners.push_back(std::move(entry));
    return id;
}

void FileIconCache::RemoveListener(int64_t id) {
    if (0 == id) return;
    for (auto it = _impl->listeners.begin(); it != _impl->listeners.end(); ++it) {
        if (it->id == id) {
            _impl->listeners.erase(it);
            return;
        }
    }
}

void FileIconCache::NotifyListeners() {
    // Snapshot: a callback may add or remove listeners (SetScale() from inside one would
    // notify again), and the container must not be iterated while it shrinks.
    const std::vector<Impl::Listener> pending = _impl->listeners;
    for (const auto& entry : pending) {
        if (entry.owner.WasInvalidated()) continue;   // the view is gone: never call into it
        if (entry.cb) entry.cb();
    }
    // Drop the entries whose owner died without calling RemoveListener().
    for (auto it = _impl->listeners.begin(); it != _impl->listeners.end();) {
        if (it->owner.WasInvalidated()) it = _impl->listeners.erase(it);
        else ++it;
    }
}

std::wstring FileIconCache::KeyForPath(const std::wstring& path) {
    return L"path:" + path;
}

std::wstring FileIconCache::KeyFor(const std::wstring& leafName, bool isDir) {
    if (isDir) {
        const bool driveRoot = (leafName.size() == 2 && leafName[1] == L':');
        return driveRoot ? L"<drive>" : L"<dir>";
    }
    const std::wstring ext = ExtensionOf(leafName);
    return ext.empty() ? L"<file>" : ext;
}

std::wstring FileIconCache::KeyForRow(const std::wstring& fullPath,
                                      const std::wstring& leafName, bool isDir) {
    // SHGFI_USEFILEATTRIBUTES only looks at the ".lnk" extension and returns the blank
    // link-type icon. The target's icon needs a real-path lookup, which KeyForPath() gets.
    if (!isDir && !fullPath.empty() && ExtensionOf(leafName) == L"lnk") {
        return KeyForPath(fullPath);
    }
    return KeyFor(leafName, isDir);
}

cycfi::elements::pixmap* FileIconCache::Get(const std::wstring& key) {
    auto it = _impl->icons.find(key);
    if (it != _impl->icons.end()) return it->second.get();
    if (!_impl->queued.insert(key).second) return nullptr;      // lookup already in flight

    // Everything the job needs is copied into it: it never reads the cache.
    const float scale = _impl->scale;
    TaskManager::Singleton().PostWorkerTask([this, key, scale] {
        std::shared_ptr<cycfi::elements::pixmap> pm = LoadIcon(key, scale);
        // Merge on the UI thread, where the maps live; the job only hands over values.
        TaskManager::Singleton().PostUITask([this, key, scale, pm] {
            MergeIcon(key, scale, pm);
        });
    });
    return nullptr;
}

void FileIconCache::MergeIcon(const std::wstring& key, float scale,
                             std::shared_ptr<cycfi::elements::pixmap> pm) {
    // The DPI changed while this icon was being rasterised: drop it, SetScale() already
    // re-queued the keys the views ask for.
    if (std::abs(scale - _impl->scale) >= 0.01f) return;
    if (0 == _impl->queued.erase(key)) return;      // request was dropped meanwhile
    if (!pm) return;                                // no icon: a later Get() may retry
    _impl->icons[key] = pm;
    // Repaint right away: the callbacks run on this thread, so a view touches only its own
    // widgets and a cache entry that is still loading never shows a stale glyph for long.
    NotifyListeners();
}

} // namespace editor_app
