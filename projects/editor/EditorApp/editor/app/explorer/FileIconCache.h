#pragma once
#include "PrettyUtils\base/common/ZwWeakPtr.h"

// ---------------------------------------------------------------------------
// FileIconCache.h - shell file-type icons for the result list.
//
// Same idea as Everything: look the icon up by *type* (extension / directory /
// drive) with SHGetFileInfoW + SHGFI_USEFILEATTRIBUTES, which never touches disk,
// then cache the rasterised pixmap. The one exception is shortcuts (.lnk): their icon
// lives in the target, so those are resolved from the real path instead (see KeyForRow).
//
// Threading: the cache is UI-thread only and needs no lock. A lookup runs on TaskManager's
// worker pool (backend parallel threads, which initialise their own COM apartment): Get()
// copies the key and the scale into a job, the job returns nothing but values, and the result
// is merged back with PostUITask. The maps are therefore only ever touched on the UI thread,
// and the list draws a glyph placeholder until the icon arrives.
// The singleton is deliberately never destroyed (see Singleton()): a lookup still in
// flight at shutdown can never outlive the cache, so a plain `this` is safe to capture.
// ---------------------------------------------------------------------------
namespace editor_app {

class FileIconCache {
public:
    static FileIconCache& Singleton();

    void  SetScale(float scale);          // view::get_scale(); rescales the cache

    using IconListener = std::function<void()>;
    // Callback (UI thread) fired as soon as an icon was merged, or SetScale() dropped the
    // rasterised ones, so a view can repaint immediately instead of adopting a counter from
    // its idle tick. `owner` guards the call: an entry whose owner is gone is never called
    // and is dropped on the next notification, so a view that forgets RemoveListener() can
    // not be called back after its destructor.
    int64_t AddListener(ZwWeakPtr& owner, IconListener cb);
    void    RemoveListener(int64_t id);

    // Icon for `key`, or nullptr while it is still being loaded (the request is
    // queued automatically).
    cycfi::elements::pixmap* Get(const std::wstring& key);

    // Cache key for one row: "<dir>", "<drive>", "<file>", or the lower-case
    // extension ("txt", "pdf", ...).
    static std::wstring KeyFor(const std::wstring& leafName, bool isDir);
    // Key that resolves the icon from the real path: used for tree roots so Desktop /
    // Downloads / Pictures show their shell icons instead of a plain folder, and for
    // shortcuts, whose icon can only be read from the link target. Slower (one lookup on
    // disk) but only a handful of rows need it.
    static std::wstring KeyForPath(const std::wstring& path);
    // Key for one listed row. A shortcut needs a real-path lookup to show its target's
    // icon; every other type uses the cheap extension key from KeyFor().
    static std::wstring KeyForRow(const std::wstring& fullPath, const std::wstring& leafName,
                                  bool isDir);

private:
    FileIconCache();
    FileIconCache(const FileIconCache&) = delete;
    FileIconCache& operator=(const FileIconCache&) = delete;

    // Stores a finished lookup (UI thread only). A null `pm` just ends the request so a
    // later Get() can retry.
    void MergeIcon(const std::wstring& key, float scale,
                   std::shared_ptr<cycfi::elements::pixmap> pm);
    // Runs the registered callbacks whose owner is still alive (UI thread only).
    void NotifyListeners();

    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace editor_app
