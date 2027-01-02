// ---------------------------------------------------------------------------
// ExplorerModel.cpp
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "ExplorerModel.h"

#include "LocalIndex.h"

#include "PrettyUtils/base/io/ArchivePath.h"
#include "PrettyUtils/base/io/ZipExtract.h"

#include <algorithm>
#include <cwctype>
#include <mutex>
#include <functional>
#include <thread>
#include <utility>

#include <ShlObj.h>
#include <shellapi.h>

namespace editor_app {

namespace {

// Upper bound for nodes of a single tree (matches stay capped at 2000).
constexpr size_t kMaxTreeItems = 20000;
// Keystroke delay for the search box: the query itself is cancelled and restarted on every
// change (see RunSearch), so this only coalesces one event burst. 0 means the Win32 timer
// minimum (~10 ms) - short enough to feel immediate, long enough to skip mid-burst work.
constexpr int kSearchDelayMs = 0;
// Upper bound of "has children?" probes for one folder listing.
constexpr int kMaxChildProbes = 400;

std::wstring LeafName(const std::wstring& path) {
    const size_t s = path.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? path : path.substr(s + 1);
}

// Caption of a favourite: its alias, otherwise the leaf name (a drive root has none and
// shows "C:" instead of an empty row).
std::wstring FavoriteLabel(const ExplorerModel::Favorite& fav) {
    return fav.alias.empty() ? ExplorerModel::DefaultFavoriteCaption(fav.path) : fav.alias;
}

// Case-insensitive key used to dedupe directory nodes and file hits.
std::wstring LowerPath(const std::wstring& path) {
    std::wstring key = path;
    if (!key.empty()) ::CharLowerBuffW(key.data(), (DWORD)key.size());
    return key;
}

// Trims an alias and drops one that only repeats the leaf name, so the caption keeps
// following the path (a renamed folder shows up without re-pinning).
std::wstring NormalizeFavoriteAlias(const std::wstring& path, const std::wstring& alias) {
    size_t begin = 0;
    size_t end   = alias.size();
    while (begin < end && std::iswspace(alias[begin])) ++begin;
    while (end > begin && std::iswspace(alias[end - 1])) --end;
    if (begin == end) return std::wstring();
    std::wstring trimmed = alias.substr(begin, end - begin);
    if (LowerPath(trimmed) == LowerPath(LeafName(path))) return std::wstring();
    return trimmed;
}

// Joins a folder and a child name with a single separator.
std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    if (dir.back() == L'\\') return dir + name;
    return dir + L'\\' + name;
}

// Containing folder of a full path ("C:\\a\\b.txt" -> "C:\\a", "C:\\a" -> "C:").
std::wstring ParentFolder(const std::wstring& path) {
    const size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return {};
    if (pos == 2 && path.size() >= 3 && path[1] == L':') return path.substr(0, 2);
    return path.substr(0, pos);
}

// Folder listing order: files first whatever the column and direction, then the column
// itself. Column: 0 name, 1 full path, 2 size, 3 mtime.
bool BrowseLess(const FileEntry& a, const FileEntry& b, int column, bool desc) {
    if (a.IsDir() != b.IsDir()) return !a.IsDir();
    int c = 0;
    switch (column) {
        case 0:  c = _wcsicmp(LeafName(a.path).c_str(), LeafName(b.path).c_str()); break;
        case 1:  c = _wcsicmp(a.path.c_str(), b.path.c_str()); break;
        case 2:  c = (a.size > b.size) ? 1 : (a.size < b.size ? -1 : 0); break;
        default: c = (a.mtime > b.mtime) ? 1 : (a.mtime < b.mtime ? -1 : 0); break;
    }
    return desc ? c > 0 : c < 0;
}

void SortForBrowse(std::vector<FileEntry>& entries, int column = 0, bool desc = false) {
    std::stable_sort(entries.begin(), entries.end(),
                     [column, desc](const FileEntry& a, const FileEntry& b) {
                         return BrowseLess(a, b, column, desc);
                     });
}

// Cheap "can this folder expand?" check. The tree only lists folders (like the
// Explorer navigation pane), so it stops at the first *sub-folder*.
bool HasAnyChild(const std::wstring& folder) {
    std::wstring pattern = folder;
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';

    WIN32_FIND_DATAW fd = {};
    HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
    if (INVALID_HANDLE_VALUE == h) return false;

    bool any = false;
    do {
        if (::wcscmp(fd.cFileName, L".") == 0 || ::wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            any = true;
            break;
        }
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return any;
}

// Explorer-style entry points above the drives: the shell's known folders, with
// the localised display name the shell itself uses ("Desktop", "下载", ...).
struct KnownRoot {
    std::wstring label;
    std::wstring path;
};

const std::vector<KnownRoot>& KnownRoots() {
    static std::vector<KnownRoot> roots;
    static bool                  loaded = false;
    if (loaded) return roots;
    loaded = true;

    const KNOWNFOLDERID* ids[] = { &FOLDERID_Desktop, &FOLDERID_Downloads, &FOLDERID_Documents,
                                   &FOLDERID_Pictures, &FOLDERID_Music,   &FOLDERID_Videos };
    for (const KNOWNFOLDERID* id : ids) {
        PWSTR raw = nullptr;
        if (FAILED(::SHGetKnownFolderPath(*id, KF_FLAG_DEFAULT, nullptr, &raw)) || nullptr == raw)
            continue;

        KnownRoot entry;
        entry.path = raw;
        ::CoTaskMemFree(raw);
        if (entry.path.empty()) continue;

        // Prefer the shell's own (localised) name, fall back to the leaf name.
        SHFILEINFOW sfi{};
        if (::SHGetFileInfoW(entry.path.c_str(), FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                             SHGFI_DISPLAYNAME | SHGFI_USEFILEATTRIBUTES) &&
            sfi.szDisplayName[0]) {
            entry.label = sfi.szDisplayName;
        } else {
            const size_t pos = entry.path.find_last_of(L'\\');
            entry.label = (std::wstring::npos == pos) ? entry.path : entry.path.substr(pos + 1);
        }
        if (!entry.label.empty()) roots.push_back(std::move(entry));
    }
    return roots;
}

// "Local Disk (C:)" style label, as in the Explorer tree.
std::wstring DriveLabel(wchar_t letter, UINT driveType) {
    std::wstring name;
    if (DRIVE_REMOTE != driveType) {          // volume query can block on a dead share
        std::wstring root;
        root += letter;
        root += L":\\";
        wchar_t volume[MAX_PATH + 1] = { 0 };
        if (::GetVolumeInformationW(root.c_str(), volume, MAX_PATH, nullptr, nullptr, nullptr,
                                    nullptr, 0) && volume[0]) {
            name = volume;
        }
    }
    if (name.empty()) {
        if (DRIVE_REMOVABLE == driveType) {
            name = ZW_UTF2W(PR_STR(PR_STR_DRIVE_REMOVABLE));
        } else if (DRIVE_REMOTE == driveType) {
            name = ZW_UTF2W(PR_STR(PR_STR_DRIVE_NETWORK));
        } else {
            name = ZW_UTF2W(PR_STR(PR_STR_DRIVE_LOCAL));
        }
    }
    std::wstring label = name;
    label += L" (";
    label += letter;
    label += L":)";
    return label;
}

// Splits an absolute path into its anchor ("C:" or "\\\\server\\share") and the
// remaining segments. Accepts `\\?\`, `\\?\UNC\` prefixes and `/` separators.
bool SplitPath(const std::wstring& raw, std::wstring& anchor,
               std::vector<std::wstring>& segments) {
    anchor.clear();
    segments.clear();
    if (raw.empty()) return false;

    std::wstring path = raw;
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        path = L"\\\\" + path.substr(8);
    } else if (path.rfind(L"\\\\?\\", 0) == 0) {
        path = path.substr(4);
    }
    for (auto& c : path) {
        if (c == L'/') c = L'\\';
    }

    // Collapse duplicated separators, keeping the leading UNC pair.
    const bool unc = (path.rfind(L"\\\\", 0) == 0);
    std::wstring normalized = unc ? L"\\\\" : std::wstring();
    for (size_t i = unc ? 2 : 0; i < path.size(); ++i) {
        if (path[i] == L'\\' && !normalized.empty() && normalized.back() == L'\\') continue;
        normalized += path[i];
    }
    while (normalized.size() > 3 && normalized.back() == L'\\') normalized.pop_back();

    std::wstring rest;
    const wchar_t first = normalized.empty() ? 0 : normalized[0];
    const bool driveLetter = (first >= L'a' && first <= L'z') || (first >= L'A' && first <= L'Z');
    if (normalized.size() >= 3 && driveLetter && normalized[1] == L':') {
        anchor = normalized.substr(0, 2);          // "C:"
        rest   = normalized.substr(3);
    } else if (unc) {
        // \\server\share is the anchor, the rest is relative to the share.
        const size_t slash = normalized.find(L'\\', 2);
        if (slash == std::wstring::npos) return false;
        const size_t second = normalized.find(L'\\', slash + 1);
        if (second == std::wstring::npos) {
            anchor = normalized;
        } else {
            anchor = normalized.substr(0, second);
            rest   = normalized.substr(second + 1);
        }
    } else {
        return false;                               // not an absolute path
    }

    size_t start = 0;
    while (start <= rest.size()) {
        const size_t end = rest.find(L'\\', start);
        const std::wstring seg = rest.substr(start, end == std::wstring::npos ? std::wstring::npos
                                                                             : end - start);
        if (!seg.empty()) segments.push_back(seg);
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return true;
}

} // namespace

ExplorerModel& ExplorerModel::Singleton() {
    // Intentionally leaked: workers post results through the UI task queue and
    // must never touch a destroyed model during shutdown.
    static ExplorerModel* instance = new ExplorerModel();
    return *instance;
}

ExplorerModel::ExplorerModel()
    : _treeClient(&_treeData), _treeData(&_treeClient) {
    _srvProvider = std::make_shared<PrettyTextSrvProvider>();
    _local  = std::make_shared<LocalProvider>();
    _index  = std::make_shared<LocalIndexProvider>();
    InstallIndexReadyHandler();
    InstallServiceCallbacks();
}

void ExplorerModel::InstallIndexReadyHandler() {
    // The service broadcasts MSG_INDEX_READY when a volume finished (re)building and its
    // generation is published. That is the moment the files may be mapped again, so it is what
    // drives the reload after a maintenance round instead of a reconnect timer.
    // Runs on the UI thread (the channel posts every frame there); the reload is still
    // deferred through the UI queue so it runs after the current event is unwound.
    std::shared_ptr<PrettyTextSrvProvider> srv = _srvProvider;
    if (!srv) return;
    srv->SetIndexReadyCallback([this] {
        TaskManager::Singleton().PostUITask([this] {
            LOG(INFO) << "[Explorer/index] service published a generation; reloading";
            _searchError.clear();
            EnsureIndexLoaded();
            // EnsureIndexLoaded() may bail out before publishing a state/list change
            // (service not ready yet, a load already in flight); the observers - and the
            // status bar they refresh - must still hear that the old error is gone.
            const auto observers = _observers;
            for (auto* observer : observers) observer->OnSearchStateChanged(_state.load());
        });
    });
}

void ExplorerModel::AddObserver(Observer* observer) {
    if (nullptr == observer) return;
    if (std::find(_observers.begin(), _observers.end(), observer) == _observers.end()) {
        _observers.push_back(observer);
    }
}

void ExplorerModel::RemoveObserver(Observer* observer) {
    if (nullptr == observer) return;
    _observers.erase(std::remove(_observers.begin(), _observers.end(), observer),
                     _observers.end());
}

void ExplorerModel::SetState(int state) {
    if (state == _state.load()) return;
    _state.store(state);
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchStateChanged(state);
}

void ExplorerModel::NotifyTree() {
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchTreeChanged();
}

void ExplorerModel::NotifyTreeItems() {
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchTreeRefreshed();
}

void ExplorerModel::NotifyList() {
    NotifyList(ListChange());
}

void ExplorerModel::NotifyList(const ListChange& change) {
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchListChanged(change);
}

void ExplorerModel::NotifySelectionChanged() {
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchSelectionChanged();
}

const std::wstring& ExplorerModel::ArchivePassword(const std::wstring& archive) const {
    static const std::wstring kEmpty;
    std::wstring key = archive;
    ::CharLowerBuffW(key.data(), (DWORD)key.size());
    auto it = _archivePasswords.find(key);
    return (it != _archivePasswords.end()) ? it->second : kEmpty;
}

void ExplorerModel::SetArchivePassword(const std::wstring& archive, const std::wstring& password) {
    if (archive.empty()) return;
    std::wstring key = archive;
    ::CharLowerBuffW(key.data(), (DWORD)key.size());
    _archivePasswordDismissed.erase(key);
    if (password.empty()) {
        _archivePasswords.erase(key);
    } else {
        _archivePasswords[key] = password;
    }
}

void ExplorerModel::CancelArchivePassword(const std::wstring& archive) {
    if (archive.empty()) return;
    std::wstring key = archive;
    ::CharLowerBuffW(key.data(), (DWORD)key.size());
    _archivePasswordDismissed.insert(key);
}

void ExplorerModel::NotifyPasswordRequired(const std::wstring& archive, bool wrong) {
    std::wstring key = archive;
    ::CharLowerBuffW(key.data(), (DWORD)key.size());
    if (_archivePasswordDismissed.count(key)) return;   // the user said no

    const auto observers = _observers;
    for (auto* observer : observers) observer->OnArchivePasswordRequired(archive, wrong);
}

void ExplorerModel::SetSelectedItem(const std::wstring& path) {
    if (path == _selectedItem) return;
    _selectedItem = path;
    NotifySelectionChanged();
}


bool ExplorerModel::IndexReady() const {
    return _index && _index->Ready();
}

bool ExplorerModel::IndexLoading() const {
    // The lazy load was requested (first switch to the results view) but has not published its
    // set yet. A failed load keeps reporting "loading" until the service pushes a state.
    return _indexRequested.load(std::memory_order_relaxed) && !IndexReady();
}

void ExplorerModel::EnsureServiceAsync() {
    if (_serviceReady.load()) return;
    if (_serviceStarting.load()) {
        // A launch attempt that never came back (e.g. an unanswered UAC dialog) is
        // dropped after 20 s so the next search tries again.
        if (::GetTickCount64() - _serviceStartingTick < 20000) return;
        LOG(WARNING) << "[Explorer/index] previous launch attempt stalled; retrying";
        _serviceStarting.store(false);
    }
    if (_serviceStarting.exchange(true)) return;
    _serviceStartingTick = ::GetTickCount64();
    LOG(INFO) << "[Explorer/index] starting the index service (first query of this run)";
    std::thread([this] {
        const uint64_t t0 = ::GetTickCount64();
        const bool     ok = EnsureService();
        LOG(INFO) << "[Explorer/index] index service connect -> " << (ok ? "ok" : "failed")
                  << " (" << (::GetTickCount64() - t0) << " ms)";
        TaskManager::Singleton().PostUITask([this, ok] {
            _serviceStarting.store(false);
            // Subscribe now that the service is reachable: this is what keeps the
            // local index live (replayed gap + every applied change).
            if (ok) {
                StartChangeStream();
                return;
            }
            // The launch/connect failed for a reason the user can act on (elevation declined,
            // a service of another build, no helper next to the exe): show it on the status bar
            // instead of only logging it (the next state push or search retries the connect).
            std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
            if (srv && !srv->lastError().empty()) SetSearchError(srv->lastError());
        });
    }).detach();
}

void ExplorerModel::ScheduleAfterChanges(bool fast) {
    // One refresh per burst of changes. Re-arming the delay on every batch would never fire
    // on a busy volume (a batch lands every ~300 ms), which is why new files used to appear
    // only after a manual search; a pending refresh is therefore left alone.
    // `fast` = requery soon (size/date order cannot be patched in place). A name-ordered
    // result set is extended by the deltas themselves, so it only needs the slow refresh.
    const uint64_t now = ::GetTickCount64();
    // A fast refresh re-runs the whole query (145-220 ms on a large index) and a busy volume can
    // land a batch every few hundred milliseconds (CLOSE/DATA_* reasons). Honour at most one per
    // kMinFastRefreshMs and let the rest ride the slow refresh, otherwise the list would rescan
    // almost continuously.
    constexpr uint64_t kMinFastRefreshMs = 2000;
    if (fast && now - _lastFastRefreshTick < kMinFastRefreshMs) fast = false;
    if (_refreshTaskId != 0) {
        if (!fast || _refreshFast) return;        // keep the pending refresh as it is
        // A slow refresh is pending but the index changed: bring it forward.
        TaskManager::Singleton().CancelDelayTask(_refreshTaskId);
        _refreshTaskId        = 0;
        _refreshScheduledTick = 0;
    }
    _refreshScheduledTick = now;
    _refreshFast          = fast;
    if (fast) _lastFastRefreshTick = now;
    _refreshTaskId = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _refreshTaskId, fast ? 600 : 5000, [this] {
            _refreshTaskId        = 0;             // the timer is gone: a later change re-arms
            _refreshScheduledTick = 0;
            _refreshFast          = false;
            if (Mode_Results == _mode) {
                if (_searchInFlight) return;          // a query is already running
                LOG(INFO) << "[Explorer/index] refreshing results after changes";
                _searchStartTick = 0;                 // not a keystroke-driven query
                StartQuery();
            }
            // Browsing is not re-listed here: the browse list has its own directory watch
            // (UpdateDirectoryWatches), and the USN stream only serves the results view.
        });
}

void ExplorerModel::StartChangeStream() {
    if (_streamStarted.load()) return;
    std::shared_ptr<LocalIndexProvider>    index = _index;
    std::shared_ptr<PrettyTextSrvProvider> srv   = _srvProvider;
    if (!index || !srv) return;

    std::vector<LocalIndexProvider::VolumePosition> vols;
    if (!index->VolumePositions(vols)) {
        if (_streamError != "no volume positions yet") {
            _streamError = "no volume positions yet";
            LOG(INFO) << "[Explorer/index] change stream waiting for the index";
        }
        return;
    }

    std::vector<PrettyTextSrvVolPos> positions;
    positions.reserve(vols.size());
    for (const auto& v : vols) positions.push_back({ v.index, v.journalId, v.lastUsn });

    std::string err;
    const bool ok = srv->StartChangeStream(
        positions,
        // Journal gap: the local copy cannot be caught up, reload the database.
        [this](uint32_t mask) {
            LOG(INFO) << "[Explorer/index] change stream asks for a resync, mask=" << mask;
            _streamStarted.store(false);
            _streamError.clear();
            TaskManager::Singleton().PostUITask([this] { EnsureIndexLoaded(); });
        },
        // Applied changes: patch the local database and rebuild the name index.
        [index, this](uint32_t volume, uint64_t updateVersion,
                      std::vector<pti::usn::Change> changes) {
            const size_t n = changes.size();
            // The service tells us which RecIds were created and which were
            // superseded, so the ordered index is patched directly.
            std::vector<uint32_t> added, dead;
            added.reserve(changes.size());
            dead.reserve(changes.size());
            for (const auto& c : changes) {
                // Same RecId on both sides: the record only changed metadata (size/mtime/
                // attributes), which RowAt() reads live from the mapping. Passing the id would
                // make the provider treat it as a new row and duplicate it in a sorted list.
                if (c.recId == c.prevRecId) continue;
                if (c.prevRecId != 0xFFFFFFFFu) dead.push_back(c.prevRecId);
                if (c.recId != 0xFFFFFFFFu)     added.push_back(c.recId);
            }
            if (!index->ApplyDelta(volume, updateVersion, added, dead)) return;
            LOG(INFO) << "[Explorer/index] applied " << n << " USN changes (volume "
                      << volume << ")";
            // The provider dropped the rows that just died from its cached result set, so
            // the list must shrink now instead of showing a stale cell until the requery.
            TaskManager::Singleton().PostUITask([this, index] {
                size_t count = 0;
                // Only when a result set exists: during a reload it is discarded, and
                // resetting the row count then would blank the list.
                if (Mode_Results == _mode && index->ResultCount(count) &&
                    (uint32_t)count != _totalHits) {
                    _totalHits = (uint32_t)count;
                    NotifyList();
                }
                // A name-ordered set was already patched by ApplyDelta (rows added/removed),
                // so this only needs the slow "catch up eventually" refresh. A field-sorted
                // view cannot be patched in order either, but re-ordering costs a full pass,
                // so it also rides the slow refresh (its new rows are appended meanwhile).
                ScheduleAfterChanges(!index->ResultsCanGrow() &&
                                     !index->ResultsSortedByField());
            });
        },
        // The service has to rebuild a volume: it can only replace the generation file once
        // nobody maps it. Release the mapping and the data connection, keep the message
        // connection (it carries MSG_INDEX_READY, which triggers the reload).
        [this](uint32_t holdSeconds) {
            TaskManager::Singleton().PostUITask([this, holdSeconds] {
                if (!_streamStarted.exchange(false)) return;      // already handled
                LOG(INFO) << "[Explorer/index] service asks for maintenance (" << holdSeconds
                          << " s): releasing the index";
                std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
                // Hold new connects back for the rebuild window; the message connection stays.
                if (srv) srv->StepAsideForMaintenance(holdSeconds);
                ReleaseIndex("index service is rebuilding");
            });
        },
        // The subscription is live: everything the service applies from now on arrives as a
        // delta, so the name-ordered index may be built from the mapped file.
        [this](uint32_t /*mask*/) {
            if (!_queryAfterSubscribe.exchange(false)) return;
            TaskManager::Singleton().PostUITask([this] {
                if (Mode_Results == _mode) RunSearchNow(_resultQuery, true);
            });
        },
        err);
    if (!ok) {
        _streamStarted.store(false);
        if (err != _streamError) {                            // log a reason once
            _streamError = err;
            LOG(WARNING) << "[Explorer/index] change stream unavailable: " << err;
        }
    } else {
        _streamStarted.store(true);
        _streamError.clear();
        LOG(INFO) << "[Explorer/index] change stream started (" << positions.size()
                  << " volume(s))";
    }
}

namespace {
// Last-write time of a file, 0 when it cannot be stat'ed.
} // namespace

// True when fewer generations are mapped than the service has published (one file per volume).
bool ExplorerModel::PartialIndex() const {
    if (!_index) return false;

    const std::wstring dir = DefaultIndexDir();
    WIN32_FIND_DATAW fd{};
    HANDLE           h = ::FindFirstFileW((dir + L"\\prettytext_srv.*.db").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t files = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++files;
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return files > _index->VolumeCount();
}

void ExplorerModel::EnsureIndexLoaded() {
    // During a rebuild the service replaces the generation: mapping the old file again would
    // block that replacement (and show a dead index). MSG_INDEX_STATE_ACK is the gate - map
    // only once the service says it has finished publishing. The rebuild window
    // (SuspendForMaintenance) only holds back *connects*, not mapping: MSG_INDEX_READY can
    // arrive while it is still open.
    {
        std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
        if (srv && !srv->ServiceReady()) {
            if (_indexWaitNote != "waiting for the service to finish publishing") {
                _indexWaitNote = "waiting for the service to finish publishing";
                LOG(INFO) << "[Explorer/index] " << _indexWaitNote;
            }
            return;
        }
    }
    _indexWaitNote.clear();
    if (_indexLoading.exchange(true)) return;

    std::shared_ptr<LocalIndexProvider> index = _index;
    if (!index) {
        _indexLoading.store(false);
        return;
    }

    const std::wstring indexDir = DefaultIndexDir();
    const uint64_t     epoch    = _maintenanceEpoch.load();
    std::thread([this, index, indexDir, epoch] {
        std::string err;
        const bool  ok = index->Reload(indexDir, err);
        TaskManager::Singleton().PostUITask([this, index, ok, err, indexDir, epoch] {
            _indexLoading.store(false);
            if (epoch != _maintenanceEpoch.load()) {
                // The service took the generation back while this mapping was being built:
                // release it so the rebuild can replace the file. The reload happens when
                // the service announces MSG_INDEX_READY (see the handler below).
                index->Unload();
                return;
            }
            if (!ok) {
                // The service may not have saved its database yet: the next state push
                // (or MSG_INDEX_READY) retries until it appears.
                LOG(WARNING) << "[Explorer/index] load failed: " << err;
                // A generation written by another build (kVersion / layout changed) can never be
                // mapped: say so instead of showing "loading index" forever. The client maps
                // read-only, so its error text is "index layout mismatch"; "version mismatch"
                // comes from the service-side verify().
                if (err.find("layout mismatch") != std::string::npos ||
                    err.find("version mismatch") != std::string::npos) {
                    _searchError = "index files were written by another PrettyText build "
                                   "(restart prettytext_srv.exe so it rebuilds them)";
                    SetState(State_Offline);
                }
                return;
            }
            _indexGeneration = index->Generation();
            _searchError.clear();
            SetState(State_Indexed);
            // Build the name-ordered index only after the delta stream is live: the query below
            // reads the currently mapped file, and only changes applied *after* the subscription
            // are guaranteed to arrive as deltas (see VolumePositions / kGapTolerance).
            _queryAfterSubscribe.store(Mode_Results == _mode);
            const bool alreadySubscribed = _streamStarted.load();
            StartChangeStream();
            if (alreadySubscribed || !_streamStarted.load()) {
                // Already subscribed, or no data channel could be started (service gone / no
                // volume positions yet): no fresh MSG_SUBSCRIBE_ACK will arrive for this load.
                if (_queryAfterSubscribe.exchange(false) && Mode_Results == _mode) {
                    RunSearchNow(_resultQuery, true);
                }
            }
        });
    }).detach();
}

std::shared_ptr<PrettyTextSrvProvider> ExplorerModel::srvProvider() const {
    return _srvProvider;
}

bool ExplorerModel::EnsureService() {
    if (_serviceReady.load()) return true;

    std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
    if (!srv) return false;

    // Only the very first attempt of this run may raise the UAC prompt: a declined
    // launch must not be repeated for every following keystroke.
    // Only the first caller may raise the UAC prompt at all.
    const bool mayStart = !_serviceStartAttempted.exchange(true);
    LOG(INFO) << "[Explorer/index] EnsureService: allowStart=" << (mayStart ? 1 : 0);
    if (srv->Connect(mayStart)) {
        _serviceReady.store(true);
        LOG(INFO) << "[Explorer] index service is up";
        return true;
    }
    LOG(WARNING) << "[Explorer] index service unavailable: " << srv->lastError();
    return false;
}

void ExplorerModel::OnServiceState(bool reachable, bool ready, uint64_t indexGeneration) {
    PublishServiceStatus(reachable, ready, indexGeneration);
    if (!ready) {
        // The service is gone, or it is replacing a generation file. Release whatever this
        // process still maps: the service waits until no client subscribes/maps before it can
        // rename the new generation into place. The message connection stays up when the
        // service is alive, so the next state broadcast (or MSG_INDEX_READY) brings us back.
        ReleaseIndex(reachable ? "index service is publishing a generation"
                               : "index service is not running");
        return;
    }

    // The mapped database is the only source of truth: reload when it is not loaded yet, or
    // when the service reports a different generation than the one the mapping was loaded
    // from.
    if (!IndexReady()) {
        // Load on demand only (see RunSearchNow): never map the index before the user asked
        // for it.
        if (_indexRequested.load()) EnsureIndexLoaded();
    } else if (PartialIndex()) {
        // The service publishes one generation per volume; a load that landed between two of
        // them keeps a half index that still looks "ready", so nothing retried and searches
        // only found the volumes that happened to be mapped. While a volume is being rebuilt
        // (or a stale generation file lingers) the count stays wrong, so reload at most once a
        // minute instead of re-mapping hundreds of megabytes on every broadcast.
        constexpr uint64_t kPartialReloadMs = 60000;
        const uint64_t     now              = ::GetTickCount64();
        if (now - _lastPartialReloadTick >= kPartialReloadMs) {
            _lastPartialReloadTick = now;
            LOG(INFO) << "[Explorer/index] partial index mapped; reloading";
            EnsureIndexLoaded();
        }
    } else if (indexGeneration != 0 && _indexGeneration != 0 &&
               indexGeneration != _indexGeneration) {
        LOG(INFO) << "[Explorer/index] generation " << indexGeneration << " != mapped "
                  << _indexGeneration << "; reloading";
        EnsureIndexLoaded();
    }
    // Keep the change stream alive: StartChangeStream() is idempotent and cheap while the
    // stream is up, and a stream that ended while the service stayed up is re-subscribed here
    // (a state broadcast is the event that tells us to look).
    if (_streamStarted.load()) {
        std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
        if (srv && !srv->ChangeStreamActive()) {
            LOG(WARNING) << "[Explorer/index] change stream ended; resubscribing";
            _streamStarted.store(false);
        }
    }
    StartChangeStream();
}

void ExplorerModel::EnsureServiceStatus() {
    std::shared_ptr<PrettyTextSrvProvider> srv = _srvProvider;
    if (!srv) {
        OnServiceState(false, false, 0);
        return;
    }
    if (_statusProbeRunning.exchange(true)) return;

    // One-shot query of the state the service pushes when a connection is accepted. It only
    // talks to a running service (the elevated launch stays reserved for an explicit search),
    // and the blocking wait has to stay off the UI thread.
    std::thread([this, srv] {
        uint64_t   indexGen  = 0;
        const bool reachable = srv->IndexState(indexGen);
        // False while the service is still building or replacing a generation: mapping the
        // database then would block its publish rename (ERROR_ACCESS_DENIED) and the volume
        // would never become ready.
        const bool ready = reachable && srv->ServiceReady();
        TaskManager::Singleton().PostUITask([this, reachable, ready, indexGen] {
            _statusProbeRunning.store(false);
            OnServiceState(reachable, ready, indexGen);
        });
    }).detach();
}

void ExplorerModel::InstallServiceCallbacks() {
    std::shared_ptr<PrettyTextSrvProvider> srv = _srvProvider;
    if (!srv) return;
    // Both callbacks run on the UI thread (the message channel posts its frame and close hooks
    // there), so they may touch the model and the views directly.
    srv->SetIndexStateCallback([this](uint64_t generation, bool ready) {
        OnServiceState(true, ready, generation);
    });
    srv->SetDisconnectedCallback([this] { OnServiceState(false, false, 0); });
}

void ExplorerModel::ReleaseIndex(const char* why) {
    _streamStarted.store(false);
    // A load that is still in flight must not publish a mapping into the "not ready" window
    // either: its completion compares this epoch and drops the mapping (see EnsureIndexLoaded).
    ++_maintenanceEpoch;

    const bool hadMapping = _index && IndexReady();
    if (hadMapping) {
        // Unmap *before* closing the data connection: the service uses "no subscribed client"
        // as proof that nobody maps the generation and then renames over it.
        _index->Unload();
        _indexGeneration = 0;
    }
    // Close the data connection even when nothing is mapped: leaving it open looks like a
    // client that still maps something, which makes a rebuild wait for it in vain.
    std::shared_ptr<PrettyTextSrvProvider> srv = srvProvider();
    if (srv) srv->StopChangeStream();
    if (!hadMapping) return;                   // nothing more to release or report

    LOG(INFO) << "[Explorer/index] releasing the mapped index: " << why;
    _searchError = why;                        // the results view explains the empty list
    SetState(State_Connecting);
}

void ExplorerModel::PublishServiceStatus(bool reachable, bool ready,
                                            uint64_t indexGeneration) {
    // `reachable` is the service itself (it gates the launch), `ready` the index: a service
    // that is still building is up but must not be mapped yet.
    _serviceReady.store(reachable);

    const std::string text =
        ready ? PrettyRes_Format(PR_STR_EXPLORER_INDEX_READY,
                                 { std::to_string(indexGeneration) })
              : (reachable ? PR_STR(PR_STR_EXPLORER_INDEX_LOADING)
                           : PR_STR(PR_STR_EXPLORER_INDEX_STOPPED));

    if (text == _serviceStatusText) return;
    _serviceStatusText = text;
    UpdateServiceStatusItem();
}

void ExplorerModel::UpdateServiceStatusItem() {
    // The status bar is shared by all tabs: the index state belongs to the Explorer body, so
    // only publish it while that body is in front (an editor tab must not keep showing it).
    element_ui::StatusBar::CheckUpdateItemDisplayText(
        int_log2(EditorAppStatusBar_IndexService),
        BodyForeground() ? _serviceStatusText : std::string());
}

const std::wstring& ExplorerModel::DefaultStartFolder() {
    // Resolved once: the desktop path cannot change while the process is running,
    // and the app asks for it on every entry.
    static const std::wstring path = [] {
        PWSTR raw = nullptr;
        if (FAILED(::SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &raw)) ||
            nullptr == raw) {
            LOG(WARNING) << "Explorer: cannot resolve the desktop folder";
            return std::wstring();
        }
        std::wstring result(raw);
        ::CoTaskMemFree(raw);
        return result;
    }();
    return path;
}

void ExplorerModel::EnsureLoaded() {
    if (_loaded) return;
    _loaded = true;
    LoadFavorites();
    _mode = Mode_Browse;

    // Nothing is selected at startup: the tree shows the roots collapsed and the
    // list stays empty until the user picks a folder. Auto-selecting a drive here
    // would leave the tree without a selection while the list showed its contents.
    LoadDrives();

    // The index itself (one mmap per volume + the name-ordered index built from it) is not
    // touched here: see RunSearchNow, which loads it the first time the results view is
    // entered. The tree above only enumerates directories, so it needs none of it.
}

void ExplorerModel::RefreshAfterShellAction() {
    if (Mode_Results == _mode) {
        RunSearchNow(_resultQuery, true);
        // The local index learns about the change from the next USN batch, so the
        // deleted entry is still in the result set right now: refresh again as soon
        // as that batch has been applied (coalesced with any other change).
        ScheduleAfterChanges(true);
        return;
    }
    // Rebuild the browse tree: ResetTree() also drops the node/path indexes, so
    // removed or renamed entries cannot leave dangling items behind.
    LoadDrives();
    if (!_currentFolder.empty()) {
        FillList(_currentFolder);
        RequestReveal(_currentFolder);
    }
}

bool ExplorerModel::RemoveNode(const std::wstring& path) {
    auto* item = FindItemByPath(path);
    if (nullptr == item) return false;

    // The indexes are keyed by node pointer (and by lowered path), so the whole subtree has to
    // be purged before the nodes go: a recycled pointer would otherwise resolve to a dead path.
    std::vector<element_ui::TreeBaseItem*> pending{item};
    while (!pending.empty()) {
        auto* node = pending.back();
        pending.pop_back();

        const std::wstring nodePath = PathOfItem(node);
        if (!nodePath.empty()) {
            const std::wstring key = LowerPath(nodePath);
            _pathItems.erase(key);
            _dirHasChildren.erase(key);
            _expandedPaths.erase(key);
            _loadedDirs.erase(key);
            _treeWatchPaths.erase(key);
        }
        _itemPaths.erase(node->GetRealItem());

        auto* children = node->GetChildList();
        if (nullptr == children) continue;
        for (auto* child = children->GetFirstItem(); nullptr != child;
             child = children->GetNextItem(child)) {
            pending.push_back(child);
        }
    }

    _treeData.DeleteItem(item);
    UpdateDirectoryWatches();
    return true;
}

void ExplorerModel::RemoveMovedNodes(const std::vector<std::wstring>& gonePaths) {
    if (gonePaths.empty()) return;

    const std::wstring current = _currentFolder;
    bool               currentGone = false;

    bool changed = false;
    for (const auto& path : gonePaths) {
        if (!current.empty() && 0 == ::_wcsicmp(path.c_str(), current.c_str())) currentGone = true;
        changed = RemoveNode(path) || changed;
    }

    // A light notify: NotifyTree() re-binds the TreeData, which throws the selection away.
    if (changed) NotifyTreeItems();

    // The list was showing a folder that is gone now: go up instead of leaving an empty pane.
    if (currentGone) {
        NavigateTo(ParentFolderOf(current));
    } else {
        RefreshBrowseList();
    }
}

void ExplorerModel::AddDroppedEntries(const std::wstring& targetDir,
                                      const std::vector<std::wstring>& newPaths) {
    if (targetDir.empty() || newPaths.empty()) return;

    bool  changed = false;
    auto* node    = FindItemByPath(targetDir);
    if (nullptr != node) {
        auto* real = node->GetRealItem();
        // A folder that was never expanded needs nothing here: its first expand reads the disk.
        // An expanded folder that is still empty has its marker from that read.
        const bool loaded =
            _loadedDirs.count(LowerPath(targetDir)) != 0 ||
            (nullptr != real->GetChildList() && real->GetChildList()->Size() > 0);
        if (loaded) {
            _loadedDirs.insert(LowerPath(targetDir));
            for (const auto& path : newPaths) {
                // Files live in the list only, and a name that is already in the tree came from
                // the copy half of the same drop.
                if (!PathIsDirectory(path.c_str()) || nullptr != FindItemByPath(path)) continue;

                // Keep the alphabetical order the folder was read in: NewEntryNode appends, so
                // the first child that sorts after the new name is used as the insert point.
                const std::wstring leaf = LeafName(path);
                auto*              children = real->GetChildList();
                element_ui::TreeBaseItem* before = nullptr;
                for (auto* child = children->GetFirstItem(); nullptr != child;
                     child = children->GetNextItem(child)) {
                    if (0 < ::_wcsicmp(LeafName(PathOfItem(child)).c_str(), leaf.c_str())) {
                        before = child;
                        break;
                    }
                }

                FileEntry entry;
                entry.path  = path;
                entry.attrs = FILE_ATTRIBUTE_DIRECTORY;
                if (nullptr != NewEntryNode(real, entry, before)) changed = true;
            }
            if (changed) _dirHasChildren[LowerPath(targetDir)] = true;
        }
    }

    if (LowerPath(targetDir) == LowerPath(_currentFolder)) RefreshBrowseList();
    if (changed) NotifyTreeItems();
}

void ExplorerModel::ApplyDropResult(const std::wstring& targetDir,
                                    const std::vector<std::wstring>& paths) {
    if (targetDir.empty() || paths.empty()) return;

    std::vector<std::wstring> gone;
    std::vector<std::wstring> arrived;
    gone.reserve(paths.size());
    arrived.reserve(paths.size());

    bool anything = false;
    for (const auto& path : paths) {
        const std::wstring landed = JoinPath(targetDir, LeafName(path));
        const bool         stayed = PathFileExists(path.c_str());
        // Dropped into the folder it already lives in: MoveOrCopyFiles skipped it, so there is
        // nothing to reflect. Without this the panes would re-list for a no-op.
        if (stayed && 0 == ::_wcsicmp(landed.c_str(), path.c_str())) continue;

        anything = true;
        // A move took the source away; a copy left it where it was.
        if (!stayed) gone.push_back(path);
        if (PathFileExists(landed.c_str())) arrived.push_back(landed);
    }
    if (!anything) return;

    // Sources first: a move back into the same parent must not leave a stale row behind, and
    // inserting before removing would make the new name look like a duplicate.
    if (!gone.empty()) RemoveMovedNodes(gone);
    AddDroppedEntries(targetDir, arrived);
}

void ExplorerModel::SetSearchError(const std::string& error) {
    if (error == _searchError) return;
    _searchError = error;
    if (!error.empty()) {
        LOG(WARNING) << "Explorer: search unavailable: " << error;
        SetState(State_Offline);
    }
    // The status bar text is owned by the body app: let it refresh.
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchStateChanged(_state.load());
}

void ExplorerModel::ResetTree() {
    _treeData.Reset();
    _itemPaths.clear();
    _pathItems.clear();
    _loadingDirs.clear();
    _dirHasChildren.clear();
    _revealTried.clear();
    _loadedDirs.clear();
    _treeWatchPaths.clear();
    _resultQuery.clear();
    _favoriteRoot = nullptr;
    UpdateDirectoryWatches();   // keeps the browsed folder's watch
}

void ExplorerModel::AddTreeChild(element_ui::TreeBaseItem* parent, const FileEntry& e) {
    // The navigation tree mirrors Explorer: folders only, files live in the list.
    if (!e.IsDir()) return;
    auto* item = NewEntryNode(parent, e);
    if (nullptr == item) return;
    // Restore the expansion state the user left behind; otherwise keep folders
    // collapsed so browsing stays lazy.
    if (_expandedPaths.count(LowerPath(e.path))) {
        EnsureChildrenLoaded(item);
        return;
    }
    element_ui::TreeBaseItem::SetExpanded(item, FALSE);
}

// A root node without a filesystem path: selecting it only toggles its expansion.
element_ui::TreeBaseItem* ExplorerModel::NewSyntheticRoot(const std::wstring& label) {
    if (_itemPaths.size() >= kMaxTreeItems) return nullptr;

    const std::string label8 = ZW_W2UTF(label);
    auto* item = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
        (int)(sizeof(element_ui::FileDirTreeItem) + label8.size()));
    if (!item) return nullptr;
    item->Init(label8.c_str(), _treeData.GetItemHeight());
    item->SetType(element_ui::FileDirTreeItemType_Disk);
    _treeData.InsertRootItemAfter(_treeData.GetLastRootItem(), item);
    return item;
}

bool ExplorerModel::IsFavoriteNode(element_ui::TreeBaseItem* item) const {
    if (nullptr == item || nullptr == _favoriteRoot) return false;
    return item->GetRealItem()->_ppParentItem == _favoriteRoot;
}

std::wstring ExplorerModel::DefaultFavoriteCaption(const std::wstring& path) {
    std::wstring leaf = LeafName(path);
    if (!leaf.empty()) return leaf;
    std::wstring caption = path;              // "C:\\" has no leaf: show "C:"
    while (caption.size() > 2 && (caption.back() == L'\\' || caption.back() == L'/'))
        caption.pop_back();
    return caption;
}

void ExplorerModel::AddFavoriteNode(const Favorite& favorite) {
    if (nullptr == _favoriteRoot) return;

    // A favourite shows the name the user gave it (the leaf name by default), not the whole
    // path: captions stay short and the row is still bound to the real path in _itemPaths.
    // Directory favourites are expandable like a normal folder; file favourites stay leaves.
    // Favourites are deliberately NOT registered in _pathItems so reveal/find keep resolving
    // the real tree nodes.
    const std::wstring label  = FavoriteLabel(favorite);
    const std::string  label8 = ZW_W2UTF(label);
    auto* item = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
        (int)(sizeof(element_ui::FileDirTreeItem) + label8.size()));
    if (!item) return;
    item->Init(label8.c_str(), _treeData.GetItemHeight());
    item->SetType(favorite.isDir ? element_ui::FileDirTreeItemType_Dir
                                 : element_ui::FileDirTreeItemType_File);
    element_ui::TreeBaseItem::InsertChildItemAfter(_favoriteRoot, nullptr, item, TRUE);
    _itemPaths[item] = favorite.path;

    // Keep an expanded favourite expanded across tree rebuilds (e.g. returning from
    // the results view); its children are loaded again asynchronously below.
    if (favorite.isDir && _expandedPaths.count(LowerPath(favorite.path))) {
        element_ui::TreeBaseItem::SetExpanded(item, TRUE);
        EnsureChildrenLoaded(item);
    }
}

std::wstring ExplorerModel::FavoritesFilePath() {
    wchar_t base[MAX_PATH] = { 0 };
    const DWORD n = ::GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    const std::wstring root = (n && n < MAX_PATH) ? base : std::wstring();
    return root + L"\\PrettyText\\explorer.favorites";
}

void ExplorerModel::LoadFavorites() {
    _favorites.clear();

    const std::wstring path = FavoritesFilePath();
    if (path.empty()) return;
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (INVALID_HANDLE_VALUE == h) return;

    std::string text;
    char        buf[4096];
    DWORD       got = 0;
    while (::ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) text.append(buf, got);
    ::CloseHandle(h);

    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (std::string::npos == end) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (line.size() < 3) continue;
        if (line[0] != 'D' && line[0] != 'F') continue;
        if (line[1] != '\t') continue;

        Favorite fav;
        fav.isDir = ('D' == line[0]);
        std::string rest = line.substr(2);
        const size_t tab = rest.find('\t');          // optional display name
        if (std::string::npos != tab) {
            fav.alias = ZW_UTF2W(rest.c_str() + tab + 1);
            rest.resize(tab);
        }
        fav.path = ZW_UTF2W(rest.c_str());
        if (!fav.path.empty()) _favorites.push_back(std::move(fav));
    }
}

void ExplorerModel::SaveFavorites() const {
    const std::wstring path = FavoritesFilePath();
    if (path.empty()) return;

    std::string text;
    for (const auto& fav : _favorites) {
        text += fav.isDir ? "D\t" : "F\t";
        text += ZW_W2UTF(fav.path);
        if (!fav.alias.empty()) {
            text += '\t';                            // display name (older files have none)
            text += ZW_W2UTF(fav.alias);
        }
        text += '\n';
    }

    // Write through a temp file so a crash never leaves half a list behind.
    const std::wstring tmp = path + L".tmp";
    HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (INVALID_HANDLE_VALUE == h) {
        LOG(ERROR) << "Explorer: cannot write favourites (" << ::GetLastError() << "): "
                   << ZW_W2UTF(path);
        return;
    }
    DWORD written = 0;
    const bool ok = text.empty() || (::WriteFile(h, text.data(), (DWORD)text.size(), &written,
                                                 nullptr) && written == text.size());
    ::CloseHandle(h);
    if (!ok || !::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        LOG(ERROR) << "Explorer: cannot save favourites (" << ::GetLastError() << ")";
        ::DeleteFileW(tmp.c_str());
    }
}

bool ExplorerModel::IsFavorite(const std::wstring& path) const {
    const std::wstring key = LowerPath(path);
    for (const auto& fav : _favorites)
        if (LowerPath(fav.path) == key) return true;
    return false;
}

std::wstring ExplorerModel::FavoriteCaption(const std::wstring& path) const {
    const std::wstring key = LowerPath(path);
    for (const auto& fav : _favorites)
        if (LowerPath(fav.path) == key) return FavoriteLabel(fav);
    return std::wstring();
}

void ExplorerModel::AddToFavorites(const std::vector<std::wstring>& paths,
                                      const std::wstring& alias) {
    bool changed = false;
    for (const auto& path : paths) {
        if (path.empty() || IsFavorite(path)) continue;
        const DWORD attr = ::GetFileAttributesW(path.c_str());
        if (INVALID_FILE_ATTRIBUTES == attr) {
            LOG(WARNING) << "Explorer: favourite target missing (" << ::GetLastError()
                         << "): " << ZW_W2UTF(path);
            continue;
        }
        Favorite fav;
        fav.path = path;
        // The menu can only ask for one name, so a multi-selection keeps the leaf names.
        if (1 == paths.size()) fav.alias = NormalizeFavoriteAlias(path, alias);
        fav.isDir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
        _favorites.push_back(std::move(fav));
        changed = true;
    }
    if (!changed) return;

    SaveFavorites();
    LoadDrives();                 // rebuilds the favourites group in one step
}

bool ExplorerModel::SetFavoriteAlias(const std::wstring& path, const std::wstring& alias) {
    const std::wstring key = LowerPath(path);
    for (auto& fav : _favorites) {
        if (LowerPath(fav.path) != key) continue;
        std::wstring next = NormalizeFavoriteAlias(fav.path, alias);
        if (next == fav.alias) return true;       // nothing changed
        fav.alias = std::move(next);
        SaveFavorites();
        LoadDrives();                             // caption lives in the tree items
        return true;
    }
    return false;
}

void ExplorerModel::RemoveFromFavorites(const std::vector<std::wstring>& paths) {
    bool changed = false;
    for (const auto& path : paths) {
        const std::wstring key = LowerPath(path);
        for (auto it = _favorites.begin(); it != _favorites.end();) {
            if (LowerPath(it->path) == key) {
                it = _favorites.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    if (!changed) return;

    SaveFavorites();
    LoadDrives();
}

element_ui::TreeBaseItem* ExplorerModel::NewEntryNode(element_ui::TreeBaseItem* parent,
                                                         const FileEntry& entry,
                                                         element_ui::TreeBaseItem* insertBefore) {
    if (_itemPaths.size() >= kMaxTreeItems) return nullptr;

    const std::wstring name  = LeafName(entry.path);
    const std::string  name8 = ZW_W2UTF(name);
    auto* item = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
        (int)(sizeof(element_ui::FileDirTreeItem) + name8.size()));
    if (!item) return nullptr;
    item->Init(name8.c_str(), _treeData.GetItemHeight());
    item->SetType(entry.IsDir() ? element_ui::FileDirTreeItemType_Dir
                                : element_ui::FileDirTreeItemType_File);
    if (parent) {
        if (nullptr != insertBefore) {
            element_ui::TreeBaseItem::InsertChildItemBefore(parent, insertBefore, item, TRUE);
        } else {
            element_ui::TreeBaseItem::InsertChildItemAfter(parent, nullptr, item, TRUE);
        }
    } else {
        _treeData.InsertRootItemAfter(_treeData.GetLastRootItem(), item);
    }
    _itemPaths[item] = entry.path;
    _pathItems.emplace(LowerPath(entry.path), item);
    return item;
}

element_ui::TreeBaseItem* ExplorerModel::NewDirNode(element_ui::TreeBaseItem* parent,
                                                       const std::wstring& label,
                                                       const std::wstring& path) {
    if (_itemPaths.size() >= kMaxTreeItems) return nullptr;

    const std::string label8 = ZW_W2UTF(label);
    auto* item = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
        (int)(sizeof(element_ui::FileDirTreeItem) + label8.size()));
    if (!item) return nullptr;
    item->Init(label8.c_str(), _treeData.GetItemHeight());
    item->SetType(parent ? element_ui::FileDirTreeItemType_Dir
                         : element_ui::FileDirTreeItemType_Disk);
    // Result nodes stay expanded; the folder hierarchy should be visible.
    if (parent) {
        element_ui::TreeBaseItem::InsertChildItemAfter(parent, nullptr, item, TRUE);
    } else {
        _treeData.InsertRootItemAfter(_treeData.GetLastRootItem(), item);
    }
    _itemPaths[item] = path;
    _pathItems.emplace(LowerPath(path), item);
    return item;
}

void ExplorerModel::EnsureChildrenLoaded(element_ui::TreeBaseItem* item) {
    if (nullptr == item) return;
    auto* real = item->GetRealItem();
    if (nullptr == real) return;

    const std::wstring path = PathOfItem(item);
    if (path.empty()) return;
    // A folder that was already read is never read again, even when it was empty: the watch
    // on it inserts later children. Nodes built by a drop have children but no marker yet.
    const std::wstring key = LowerPath(path);
    if (_loadedDirs.count(key)) return;
    if (real->GetChildList() && real->GetChildList()->Size() > 0) {
        _loadedDirs.insert(key);
        return;
    }

    const DWORD attr = ::GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return;

    LoadFolderIntoTree(real, path, _treeGen);
}

void ExplorerModel::ExpandAll(bool expand) {
    std::function<void(element_ui::TreeBaseItem*)> walk =
        [&](element_ui::TreeBaseItem* item) {
            if (nullptr == item) return;
            if (item->GetChildList() && item->GetChildList()->Size() > 0) {
                element_ui::TreeBaseItem::SetExpanded(item, expand ? TRUE : FALSE);
                const std::wstring path = PathOfItem(item);
                if (!path.empty()) {
                    const std::wstring key = LowerPath(path);
                    if (expand) {
                        _expandedPaths.insert(key);
                        if (_loadedDirs.count(key)) _treeWatchPaths[key] = path;
                    } else {
                        _expandedPaths.erase(key);
                        _treeWatchPaths.erase(key);
                    }
                }
            }
            for (auto* child = item->GetFirstChildItem(); child;
                 child = element_ui::TreeBaseItem::GetNextChildItem(child)) {
                walk(child);
            }
        };

    for (auto* root = _treeData.GetFirstRootItem(); root;
         root = element_ui::TreeBaseItem::GetNextItem(root)) {
        walk(root);
    }
    UpdateDirectoryWatches();
    NotifyTreeItems();
}

void ExplorerModel::LoadDrives() {
    ++_treeGen;                 // invalidates in-flight directory loads
    ResetTree();

    // Quick access first (Desktop / Downloads / Documents / ...), then the drives.
    for (const auto& root : KnownRoots()) {
        auto* item = NewDirNode(nullptr, root.label, root.path);
        if (nullptr == item) continue;
        element_ui::TreeBaseItem::SetExpanded(item, FALSE);
    }

    // Favourites group (synthetic root, expanded so newly added items are visible).
    _favoriteRoot = NewSyntheticRoot(ZW_UTF2W(PR_STR(PR_STR_EXPLORER_FAVORITES)));
    if (nullptr != _favoriteRoot) {
        for (const auto& fav : _favorites) AddFavoriteNode(fav);
        element_ui::TreeBaseItem::SetExpanded(_favoriteRoot, TRUE);
    }

    const DWORD mask = ::GetLogicalDrives();
    int startedLoads = 0;
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        const wchar_t letter = (wchar_t)(L'A' + i);
        std::wstring root;
        root += letter;
        root += L":\\";
        const UINT dt = ::GetDriveTypeW(root.c_str());
        if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE && dt != DRIVE_REMOTE) continue;

        std::wstring path;
        path += letter;
        path += L":";
        auto* item = NewDirNode(nullptr, DriveLabel(letter, dt), path);
        if (!item) continue;

        // Like Explorer: a drive node starts collapsed; its folders are loaded
        // lazily when the user expands it.
        element_ui::TreeBaseItem::SetExpanded(item, FALSE);
        ++startedLoads;
    }
    _treeData._itemIter.Init(_treeData.GetFirstRootItem(), 0);
    NotifyTree();
    ContinueReveal();

    // A rebuilt tree starts fully visible: re-apply the active filter.
    if (!_treeFilter.empty()) ApplyTreeFilter();
}

void ExplorerModel::LoadFolderIntoTree(element_ui::TreeBaseItem* dirItem,
                                          const std::wstring& path, uint64_t gen) {
    // The tree never searches: it enumerates the folder's direct children on the
    // file system (fresher than any index and unaffected by its exclusions).
    const std::wstring key = LowerPath(path);
    // One enumeration per folder at a time: a second expand click before the worker
    // returns would add the same children twice (nodes are not deduplicated).
    if (_loadingDirs.count(key)) return;
    _loadingDirs.insert(key);
    std::thread([this, dirItem, path, key, gen, source = folderEnumerator()] {
        std::vector<FileEntry> entries;
        const bool listed = source->ListDir(path, entries);
        if (!listed) {
            LOG(WARNING) << "Explorer: list dir failed (" << source->lastError()
                         << "): " << ZW_W2UTF(path);
        }
        SortForBrowse(entries);

        // Resolve "can expand?" for this folder and its subfolders while we are
        // already on a worker thread, so empty folders never show a triangle.
        std::unordered_map<std::wstring, bool> probed;
        bool hasSubDir = false;
        for (const auto& entry : entries)
            if (entry.IsDir()) { hasSubDir = true; break; }
        probed[key] = hasSubDir;
        int probes = 0;
        for (const auto& entry : entries) {
            if (!entry.IsDir()) continue;
            if (++probes > kMaxChildProbes) break;         // bounded for huge folders
            probed[LowerPath(entry.path)] = HasAnyChild(entry.path);
        }

        TaskManager::Singleton().PostUITask([this, dirItem, entries, path, key, gen, listed,
                                           probed = std::move(probed)] {
            _loadingDirs.erase(key);
            if (gen != _treeGen) return;          // tree was reset meanwhile
            for (const auto& it : probed) _dirHasChildren[it.first] = it.second;
            for (const auto& e : entries) AddTreeChild(dirItem, e);
            // A failed listing (offline share, no rights) stays unmarked so expanding the
            // node retries instead of showing it empty forever.
            if (listed) _loadedDirs.insert(key);
            // First click on the expander/icon happens before the children exist;
            // apply the expanded state once they are here (favourites and the
            // normal tree behave the same way).
            if (listed && _expandedPaths.count(key)) {
                element_ui::TreeBaseItem::SetExpanded(dirItem, TRUE);
                _treeWatchPaths[key] = path;
            }
            UpdateDirectoryWatches();
            NotifyTreeItems();
            ContinueReveal();
        });
    }).detach();
}

ExplorerModel::DirChildState ExplorerModel::ChildrenState(
    element_ui::TreeBaseItem* item) const {
    const std::wstring path = PathOfItem(item);
    if (path.empty()) return DirChildren_Unknown;
    auto it = _dirHasChildren.find(LowerPath(path));
    if (it == _dirHasChildren.end()) return DirChildren_Unknown;
    return it->second ? DirChildren_Some : DirChildren_None;
}

namespace {

// Archive a path belongs to: the archive itself, or the one a folder inside it belongs to.
// Empty when the path is not inside an archive.
std::wstring ArchiveOfPath(const std::wstring& path) {
    if (path.empty()) return std::wstring();
    ArchivePath ap;
    if (ParseArchivePath(path, ap)) return ap.archive;
    return IsArchivePath(path) ? path : std::wstring();
}

// Lists every entry of an archive: zip and zstd are read in-process, everything else through
// the bundled 7z.exe. The result is cached per archive identity, because 7z.exe is a child
// process and the browse list is re-listed on every change-stream burst.
bool ListArchiveEntriesCached(const std::wstring& archive, const std::wstring& password,
                              std::vector<PrettyUtil::ArchiveEntryInfo>& out,
                              std::string& error, bool* need_password) {
    if (need_password) *need_password = false;

    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!::GetFileAttributesExW(archive.c_str(), GetFileExInfoStandard, &info)) {
        error = "cannot read archive attributes";
        return false;
    }
    const uint64_t size =
        (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    const int64_t modified =
        (static_cast<int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) |
        info.ftLastWriteTime.dwLowDateTime;

    std::wstring key = archive;
    ::CharLowerBuffW(key.data(), (DWORD)key.size());

    struct Cache {
        std::mutex mutex;
        struct Item {
            std::wstring archive;
            uint64_t     size = 0;
            int64_t      modified = 0;
            std::vector<PrettyUtil::ArchiveEntryInfo> entries;
        };
        std::vector<Item> items;      // most recently used first
    };
    static Cache cache;

    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        for (auto& item : cache.items) {
            if (item.archive == key && item.size == size && item.modified == modified) {
                out = item.entries;
                return true;
            }
        }
    }

    std::vector<PrettyUtil::ArchiveEntryInfo> entries;
    const bool ok = IsZipArchivePath(archive)
                        ? PrettyUtil::ListZipEntries(archive, entries, &error)
                        : PrettyUtil::ListArchiveEntries(archive, entries, &error, password,
                                                         need_password);
    if (!ok) {
        out.clear();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        cache.items.insert(cache.items.begin(),
                           Cache::Item{ key, size, modified, entries });
        if (cache.items.size() > 8) cache.items.pop_back();
    }

    out = std::move(entries);
    return true;
}

// Direct children of a folder inside an archive (or of the archive root). Nothing is
// extracted and the archive is never written.
bool ListArchiveFolder(const std::wstring& folder, std::vector<FileEntry>& out,
                        const std::wstring& password, bool* need_password) {
    ArchivePath ap;
    if (!ParseArchivePath(folder, ap)) {
        ap.archive = folder;          // the archive itself
        ap.entry.clear();
    }

    std::vector<PrettyUtil::ArchiveEntryInfo> entries;
    std::string error;
    if (!ListArchiveEntriesCached(ap.archive, password, entries, error, need_password)) {
        LOG(WARNING) << "Explorer: list archive failed (" << error << "): "
                     << ZW_W2UTF(ap.archive);
        return false;
    }

    // Entries are '/'-separated UTF-8 names, the list works with backslash separated wide paths.
    std::wstring prefix = ap.entry;
    for (wchar_t& c : prefix) {
        if (c == L'\\') c = L'/';
    }
    if (!prefix.empty() && prefix.back() != L'/') prefix += L'/';

    std::set<std::wstring> seen;
    for (const auto& e : entries) {
        std::wstring name = ZW_UTF2W(e.name);
        for (wchar_t& c : name) {
            if (c == L'\\') c = L'/';
        }
        if (name.size() <= prefix.size() || 0 != name.compare(0, prefix.size(), prefix)) continue;

        const std::wstring rest  = name.substr(prefix.size());
        const size_t       slash = rest.find(L'/');

        FileEntry fe;
        if (slash == std::wstring::npos) {
            fe.path  = folder + L'\\' + rest;
            fe.size  = e.size;
            fe.mtime = e.modified;
            // A directory with no entry below it still ends here: without this it would
            // be listed as a file and could not be opened.
            if (e.isDir) fe.attrs = FILE_ATTRIBUTE_DIRECTORY;
        } else {
            if (0 == slash) continue;
            fe.path  = folder + L'\\' + rest.substr(0, slash);
            fe.attrs = FILE_ATTRIBUTE_DIRECTORY;
        }

        std::wstring key = fe.path;
        ::CharLowerBuffW(key.data(), (DWORD)key.size());
        if (seen.insert(std::move(key)).second) out.push_back(std::move(fe));
    }
    return true;
}

} // namespace

void ExplorerModel::FillList(const std::wstring& folder) {
    const uint64_t gen = ++_listGen;
    // Snapshot the order the user picked: the worker sorts on its own thread, and a re-list
    // (the change stream re-lists the current folder on every USN burst) must keep it.
    const int  sortColumn = _browseSortColumn;
    const bool sortDesc   = _browseSortDesc;

    // An encrypted archive needs its password even for the first listing; take the one the
    // user already gave us (UI thread) so the worker does not have to touch the maps.
    const std::wstring archive = ArchiveOfPath(folder);
    const std::wstring password = archive.empty() ? std::wstring() : ArchivePassword(archive);

    std::thread([this, folder, gen, sortColumn, sortDesc, source = folderEnumerator(), archive,
                 password] {
        std::vector<FileEntry> entries;
        bool need_password = false;
        if (IsArchiveFolderPath(folder)) {
            // A folder of an archive: enumerate the container instead of the file system.
            if (!ListArchiveFolder(folder, entries, password, &need_password)) entries.clear();
        } else if (!source->ListDir(folder, entries)) {
            LOG(WARNING) << "Explorer: list dir failed (" << source->lastError()
                         << "): " << ZW_W2UTF(folder);
        }
        // Explorer ordering: folders before files, each group by the current column. The
        // ".." row is prepended below, so it still ends up on top.
        SortForBrowse(entries, sortColumn, sortDesc);
        TaskManager::Singleton().PostUITask([this, folder, entries, gen, archive, need_password,
                                             had_password = !password.empty()] {
            if (gen != _listGen) return;          // a newer list request won
            // The change stream re-lists the current folder on every USN burst (the index
            // directory, a download folder, ...): when nothing actually changed, keep the rows
            // as they are so the selection, hover and icons do not flicker.
            const bool same = (folder == _listFolder) && entries.size() == _listAllEntries.size() &&
                              std::equal(entries.begin(), entries.end(), _listAllEntries.begin(),
                                         [](const FileEntry& a, const FileEntry& b) {
                                             return a.path == b.path && a.size == b.size &&
                                                    a.mtime == b.mtime && a.attrs == b.attrs &&
                                                    a.parentLink == b.parentLink;
                                         });
            _listFolder     = folder;
            _listAllEntries = std::move(entries);
            if (!same) RefilterList();
            if (need_password && !archive.empty()) {
                NotifyPasswordRequired(archive, had_password);
            }
        });
    }).detach();
}

void ExplorerModel::SetListFilter(const std::wstring& text) {
    std::wstring lowered = text;
    if (!lowered.empty()) ::CharLowerBuffW(lowered.data(), (DWORD)lowered.size());
    if (lowered == _listFilter) return;
    _listFilter = std::move(lowered);
    // Results mode has its own query: the filter shows up again with the next listing.
    if (Mode_Results == _mode) return;
    RefilterList();
}

// Rebuilds the browse rows from the full listing: ".." stays on top as a control, the rest
// is filtered by the search box text (leaf name, case-insensitive). No notification: callers
// that already know what changed publish a patch instead of a full rebuild.
void ExplorerModel::RebuildListEntries() {
    _listEntries.clear();
    _listEntries.reserve(_listAllEntries.size() + 1);

    // ".." on top, like Explorer: a folder listing always offers the way back up.
    const std::wstring parent = ParentFolderOf(_listFolder);
    if (!parent.empty()) {
        FileEntry up;
        up.path = _listFolder;
        if (!up.path.empty() && up.path.back() != L'\\') up.path += L'\\';
        up.path += L"..";
        up.attrs      = FILE_ATTRIBUTE_DIRECTORY;
        up.parentLink = true;
        _listEntries.push_back(std::move(up));
    }

    for (const auto& e : _listAllEntries) {
        if (!_listFilter.empty() &&
            LowerPath(LeafName(e.path)).find(_listFilter) == std::wstring::npos) {
            continue;
        }
        _listEntries.push_back(e);
    }
}

void ExplorerModel::RefilterList() {
    RebuildListEntries();
    NotifyList();
}

// C: -> C:, C: -> C:  (empty at a drive root, so no ".." row is offered there)
std::wstring ExplorerModel::ParentFolderOf(const std::wstring& folder) {
    std::wstring f = folder;
    while (f.size() > 3 && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
    // "C:" / "C:\" is a volume root: nothing above it, so no ".." row.
    if (f.size() <= 3 && (f.size() < 2 || f[1] == L':')) return std::wstring();
    const size_t pos = f.find_last_of(L"\\/");
    if (pos == std::wstring::npos || pos < 2) return std::wstring();
    if (pos == 2 && f.size() >= 3 && f[1] == L':') return f.substr(0, 2);   // C:\\a -> C:
    return f.substr(0, pos);
}

void ExplorerModel::SortList(int column, bool desc) {
    // Remembered even for an empty listing: a folder change re-lists the entries and must
    // apply this order again instead of falling back to name ascending (see FillList).
    _browseSortColumn = column;
    _browseSortDesc   = desc;
    if (_listAllEntries.empty()) return;
    // The ".." row is a control, not an entry: it is added by RefilterList() and stays on
    // top in both directions.
    SortForBrowse(_listAllEntries, column, desc);
    RefilterList();
}

void ExplorerModel::RunSearch(const std::wstring& text, bool immediate) {
    // Two notifications for the same text (a text-change event followed by Enter)
    // must not queue the same query twice; an explicit request still goes through.
    if (text == _searchRequested && !immediate) {
        LOG(INFO) << "[Explorer/timing] skip duplicate text='" << ZW_W2UTF(text).c_str() << "'";
        return;
    }
    _searchRequested = text;
    // Keep the last non-empty query: the view button uses it to return to the
    // search view after browsing around.
    if (!text.empty()) _lastSearch = text;
    _searchStartTick = ::GetTickCount64();
    if (_searchInFlight) {
        // Stop the superseded pass now: letting it run to completion would make the newest
        // keystroke wait for the whole previous scan, and let the timer coalesce this
        // keystroke with the next ones (its ~16 ms granularity hides behind that query).
        if (_index) _index->CancelQuery();
        _searchDelayTaskId = TaskManager::Singleton().UpdateOrCreateDelayUITask(
            _searchDelayTaskId, kSearchDelayMs,
            [this, text] { RunSearchNow(text, Mode_Results == _mode); });
        return;
    }
    // Nothing running: start now. Going through SetTimer would only add its ~15.6 ms tick to
    // every keystroke for nothing (a cached query finishes in well under 1 ms).
    if (_searchDelayTaskId) {
        TaskManager::Singleton().CancelDelayTask(_searchDelayTaskId);   // drop a stale one
        _searchDelayTaskId = 0;
    }
    RunSearchNow(text, Mode_Results == _mode);
}

void ExplorerModel::RunSearchNow(const std::wstring& text, bool allowEmptyQuery,
                                    bool revealInTree) {
    const uint64_t reqTick = _searchStartTick ? _searchStartTick : ::GetTickCount64();
    if (!text.empty()) {
        LOG(INFO) << "[Explorer/timing] start text='" << ZW_W2UTF(text).c_str()
                  << "' elapsed=" << (::GetTickCount64() - reqTick) << "ms";
    }

    if (text.empty() && !allowEmptyQuery) {
        _pendingSearchValid = false;                  // browse supersedes queued text
        _pendingSearch.clear();
        // Leaving results mode cancels the in-flight query: its completion is
        // dropped by the generation check, so the slot is released here.
        _searchInFlight = false;
        ++_resultGen;
        _totalHits = 0;
        if (Mode_Browse == _mode && _loaded) return;   // already browsing
        _mode = Mode_Browse;
        // Address bar falls back to the folder; notify even when no row was selected
        // so a mode switch updates it immediately.
        _selectedItem.clear();
        NotifySelectionChanged();
        // The tree survives a search: rebuilding it here redrew the whole sidebar and
        // reset its scroll position on every switch back to browse.
        if (!_loaded) LoadDrives();
        if (!_currentFolder.empty()) {
            FillList(_currentFolder);
            if (revealInTree) RequestReveal(_currentFolder);
        } else {
            // No folder to list, but the mode changed: let the view rebuild (and apply
            // the browse/results column set) without waiting for a list load.
            NotifyList();
        }
        return;
    }

    // One query at a time: the index service client serializes anyway, so a new request
    // while one is running would only wait behind it. Keep the latest instead.
    if (_searchInFlight) {
        _pendingSearch = text;
        _pendingSearchValid = true;
        LOG(INFO) << "[Explorer/timing] queue text='" << ZW_W2UTF(text).c_str()
                  << "' (search still running)";
        return;
    }

    _pendingSearchValid = false;
    _pendingSearch.clear();
    _sortPending        = false;
    // The elevated launch is a one-shot per run (see PrettyTextSrvClient::StartService):
    // a second prompt would be another UAC dialog, not a retry.
    _mode = Mode_Results;
    // Address bar is empty in results mode until a row is selected.
    _selectedItem.clear();
    NotifySelectionChanged();
    // The service is started lazily by the first query: it keeps the index current,
    // while the query itself runs against the in-process copy (see LocalIndex.h).
    EnsureServiceAsync();
    // Lazy index load: mapping every volume and rebuilding the name index costs ~300 MB and a
    // full sort, so it happens on the first switch to the results view instead of at startup.
    // A query issued before it finishes reports "index not loaded" and is re-run once the load
    // publishes the new set (see EnsureIndexLoaded); failures are retried on the next push.
    if (!_indexRequested.exchange(true) && !IndexReady()) {
        EnsureIndexLoaded();
        // Let the views switch the status slot to "loading index" right away: the query
        // below fails fast while the mapping is still being built.
        NotifyList();
    }
    _resultQuery = text;
    StartQuery();
}

std::wstring ExplorerModel::PathOfItem(element_ui::TreeBaseItem* item) const {
    if (!item) return {};
    auto it = _itemPaths.find(item->GetRealItem());
    if (it != _itemPaths.end()) return it->second;
    return {};
}

// ---------------------------------------------------------------------------
// Virtual result rows (body list)
// ---------------------------------------------------------------------------
int ExplorerModel::RowCount() const {
    return (Mode_Results == _mode) ? (int)_totalHits : -1;
}

bool ExplorerModel::GetRow(int index, ResultRow& row) {
    if (index < 0 || index >= (int)_totalHits) return false;

    std::shared_ptr<LocalIndexProvider> index_ = _index;
    if (!index_) return false;

    // The row is built from the in-process index (parent chain + name arena), so
    // scrolling never waits for anything.
    FileEntry e;
    if (!index_->RowAt((size_t)index, e)) {
        // The set is a few seconds old and this row died since (deleted or renamed). Drop the
        // stale sets and refresh soon, so the list closes the gap instead of leaving a blank
        // line; one-shot per published set.
        if (!_rowMissHandled.exchange(true)) {
            index_->DropStaleResults();
            ScheduleAfterChanges(true);
        }
        return false;
    }
    row.name   = LeafName(e.path);
    row.folder = ParentFolder(e.path);
    row.size   = e.size;
    row.mtime  = e.mtime;
    row.isDir  = e.IsDir();
    return true;
}
std::wstring ExplorerModel::RowPath(int index) const {
    if (index < 0 || index >= (int)_totalHits) return {};

    std::shared_ptr<LocalIndexProvider> index_ = _index;
    if (!index_) return {};
    FileEntry e;
    return index_->RowAt((size_t)index, e) ? e.path : std::wstring();
}


void ExplorerModel::SetSort(uint32_t sort) {
    if (Mode_Results != _mode) return;
    if (sort == _sort) return;
    _sort = sort;
    // The rows are re-ordered in place by the provider (no scan): a header click is a sort of
    // the current set, not a new query. Coalesce with a running query the same way.
    _searchStartTick = ::GetTickCount64();
    if (_searchInFlight) {
        _sortPending = true;            // the completion re-runs with the new order
        return;
    }
    StartSort();
}

void ExplorerModel::EnterSearchView(const std::wstring& text) {
    if (Mode_Results == _mode && text == _resultQuery) return;   // already showing this
    if (text.empty()) {
        // No keyword yet: show every indexed row (Everything opens on its full list too).
        RunSearchNow(std::wstring(), true);
        return;
    }
    RunSearch(text, true);
}

void ExplorerModel::ToggleView() {
    if (Mode_Results == _mode) {
        // Back to browsing the current folder. Do not reveal/expand it in the tree:
        // switching views must not move the tree's scroll position (visible flash).
        RunSearchNow(std::wstring(), false, false);
        return;
    }
    // Enter the search view with the last query. With no previous query this still
    // switches to results and shows the whole index (allowEmptyQuery), instead of
    // leaving the button dead on first use.
    EnterSearchView(_lastSearch);
}

void ExplorerModel::BrowseTo(const std::wstring& folder) {
    RunSearchNow(std::wstring());        // leave the search view
    if (folder.empty()) return;
    SetFolder(folder);
    RequestReveal(folder);
}

void ExplorerModel::StartQuery() {
    // One query at a time: a new request while one is running is queued as the
    // latest (see RunSearchNow), so the worker never piles up.
    ++_resultGen;
    const uint64_t      gen  = _resultGen;
    const std::wstring  text = _resultQuery;
    const uint32_t      sort = _sort;
    const uint64_t      reqTick = _searchStartTick ? _searchStartTick : ::GetTickCount64();

    std::shared_ptr<LocalIndexProvider> index = _index;
    if (!index) {
        _searchInFlight = false;
        return;
    }

    _searchInFlight = true;
    std::thread([this, index, gen, text, sort, reqTick] {
        uint32_t    total = 0;
        std::string error;
        // Rows published early (first page of a scan, top rows of a sort): repaint now, the
        // count is read back from the provider because a sort does not change it.
        auto onRowsChanged = [this, gen, index] {
            TaskManager::Singleton().PostUITask([this, gen, index] {
                if (gen != _resultGen || Mode_Results != _mode) return;
                size_t live = 0;
                if (index->ResultCount(live)) _totalHits = (uint32_t)live;
                NotifyList();
            });
        };
        const bool ok = index->Query(text, std::wstring(), sort, total, error, onRowsChanged);
        const uint64_t t1 = ::GetTickCount64();
        if (!ok && error == kQueryAborted)
            LOG(INFO) << "[Explorer/timing] query '" << ZW_W2UTF(text).c_str()
                      << "' cancelled after " << (t1 - reqTick) << "ms";
        else if (!ok)
            LOG(WARNING) << "Explorer: query failed: " << error;
        LOG(INFO) << "[Explorer/timing] query text='" << ZW_W2UTF(text).c_str()
                  << "' sort=" << sort << " total=" << total
                  << " query=" << (t1 - reqTick) << "ms ok=" << (ok ? 1 : 0);
        TaskManager::Singleton().PostUITask([this, index, gen, sort, ok, total, reqTick,
                                             error = std::move(error)] {
            if (gen != _resultGen) {          // superseded by a newer request
                _searchInFlight = false;
                DispatchPendingSearch();
                return;
            }
            _searchInFlight = false;
            if (!ok && error == kQueryAborted) {
                // Superseded by a newer keystroke: the queued text is the answer.
                DispatchPendingSearch();
                return;
            }
            if (_sortPending) {
                // A header click arrived while this query ran: the new order wins. Re-order the
                // set that just landed instead of scanning again (a text change is handled by
                // the pending search below and re-queries anyway).
                _sortPending = false;
                if (_pendingSearchValid) {
                    DispatchPendingSearch();
                    return;
                }
                StartSort();
                return;
            }
            if (!ok) {
                if (!IndexReady()) {
                    // The database is still being loaded (startup): keep the status
                    // bar clean, the load completion re-runs the query.
                    LOG(INFO) << "[Explorer/index] query before the index is ready: "
                              << error;
                    if (Mode_Results == _mode) EnsureIndexLoaded();
                    return;
                }
                _totalHits = 0;
                SetSearchError(error);
                NotifyList();
                DispatchPendingSearch();
                return;
            }
            // The provider is authoritative for the row count: a USN batch may have pruned
            // rows after the query published its set, and a stale (larger) total would make
            // the list draw rows that no longer exist (a blank band at the end).
            uint32_t shown = total;
            {
                size_t live = 0;
                if (index->ResultCount(live)) shown = (uint32_t)live;
            }
            _totalHits       = shown;
            _rowMissHandled  = false;      // the new set gets its own one-shot
            _searchError.clear();
            SetState(State_Indexed);
            NotifyList();
            LOG(INFO) << "[Explorer/timing] first page total=" << _totalHits
                      << " endToEnd=" << (::GetTickCount64() - reqTick) << "ms";
            _searchStartTick = 0;
            DispatchPendingSearch();
        });
    }).detach();
}
void ExplorerModel::StartSort() {
    ++_resultGen;
    const uint64_t gen     = _resultGen;
    const uint32_t sort    = _sort;
    const uint64_t reqTick = _searchStartTick ? _searchStartTick : ::GetTickCount64();

    std::shared_ptr<LocalIndexProvider> index = _index;
    if (!index) {
        _searchInFlight = false;
        return;
    }
    if (!index->HasResults()) {
        // Nothing on screen yet (startup, or right after a reload): a normal query applies the
        // order while it scans.
        StartQuery();
        return;
    }

    _searchInFlight = true;
    std::thread([this, index, gen, sort, reqTick] {
        uint32_t    total = 0;
        std::string error;
        auto        onRowsChanged = [this, gen, index] {
            TaskManager::Singleton().PostUITask([this, gen, index] {
                if (gen != _resultGen || Mode_Results != _mode) return;
                size_t live = 0;
                if (index->ResultCount(live)) _totalHits = (uint32_t)live;
                NotifyList();
            });
        };
        const bool     ok = index->SortCurrent(sort, total, error, onRowsChanged);
        const uint64_t t1 = ::GetTickCount64();
        if (ok)
            LOG(INFO) << "[Explorer/timing] sort=" << sort << " total=" << total
                      << " elapsed=" << (t1 - reqTick) << "ms";
        else if (error != kQueryAborted)
            LOG(WARNING) << "Explorer: sort failed: " << error;
        TaskManager::Singleton().PostUITask([this, index, gen, ok, total, error = std::move(error)] {
            _searchInFlight = false;
            if (gen != _resultGen) {              // superseded by a newer request
                DispatchPendingSearch();
                return;
            }
            if (!ok && error == kQueryAborted) {
                DispatchPendingSearch();
                return;
            }
            if (!ok) {
                SetSearchError(error);
                NotifyList();
                DispatchPendingSearch();
                return;
            }
            size_t live = 0;
            if (index->ResultCount(live)) _totalHits = (uint32_t)live;
            _searchError.clear();
            SetState(State_Indexed);
            NotifyList();
            DispatchPendingSearch();
        });
    }).detach();
}

void ExplorerModel::DispatchPendingSearch() {
    if (!_pendingSearchValid) return;
    const std::wstring next = _pendingSearch;
    _pendingSearchValid = false;
    _pendingSearch.clear();
    // Compare against the text that was actually executed (`_resultQuery`), not
    // the latest keystroke (`_lastSearch`), which already points at `next`.
    if (next != _resultQuery) RunSearchNow(next, Mode_Results == _mode);
}


void ExplorerModel::SetFolder(const std::wstring& folder) {
    if (folder.empty()) return;

    // Entering an archive again gives its password prompt another chance.
    const std::wstring archive = ArchiveOfPath(folder);
    if (!archive.empty()) {
        std::wstring key = archive;
        ::CharLowerBuffW(key.data(), (DWORD)key.size());
        _archivePasswordDismissed.erase(key);
    }

    _currentFolder = folder;
    _selectedItem.clear();
    NotifySelectionChanged();
    WatchBrowseFolder(folder);
    FillList(folder);
}

void ExplorerModel::RefreshBrowseList() {
    if (!_currentFolder.empty()) FillList(_currentFolder);
}

void ExplorerModel::NavigateTo(const std::wstring& folder) {
    if (folder.empty()) return;
    SetFolder(folder);
    RequestReveal(folder);
}

void ExplorerModel::SetItemExpanded(element_ui::TreeBaseItem* item, bool expanded) {
    const std::wstring path = PathOfItem(item);
    if (path.empty()) return;
    const std::wstring key = LowerPath(path);
    if (expanded) _expandedPaths.insert(key);
    else _expandedPaths.erase(key);
    // Only an expanded folder's direct children are watched; a folder that is still loading
    // is added by LoadFolderIntoTree when the listing arrives.
    if (expanded && _loadedDirs.count(key)) _treeWatchPaths[key] = path;
    else if (!expanded) _treeWatchPaths.erase(key);
    UpdateDirectoryWatches();
}

element_ui::TreeBaseItem* ExplorerModel::FindItemByPath(const std::wstring& path) const {
    if (path.empty()) return nullptr;
    auto it = _pathItems.find(LowerPath(path));
    return (it != _pathItems.end()) ? it->second : nullptr;
}

void ExplorerModel::RequestReveal(const std::wstring& folder) {
    if (folder.empty() || Mode_Browse != _mode) return;
    _revealPath = folder;
    _revealTried.clear();
    ContinueReveal();
}

void ExplorerModel::ContinueReveal() {
    if (_revealPath.empty() || Mode_Browse != _mode) {
        _revealPath.clear();
        return;
    }

    std::wstring anchor;
    std::vector<std::wstring> segments;
    if (!SplitPath(_revealPath, anchor, segments) || segments.empty()) {
        _revealPath.clear();
        return;
    }

    auto* node = FindItemByPath(anchor);
    if (nullptr == node) {
        _revealPath.clear();
        return;
    }

    std::wstring path = anchor;
    for (size_t i = 0; i < segments.size(); ++i) {
        path = JoinPath(path, segments[i]);
        if (auto* child = FindItemByPath(path)) {
            // Keep the ancestor expanded so the row is actually visible.
            const std::wstring nodePath = PathOfItem(node);
            if (!nodePath.empty()) {
                element_ui::TreeBaseItem::SetExpanded(node, TRUE);
                _expandedPaths.insert(LowerPath(nodePath));
            }
            node = child;
            continue;
        }

        // Missing level: the current node's children are either loaded (so the
        // folder really is absent) or still unknown - load them once and retry.
        if (node->GetChildList() && node->GetChildList()->Size() > 0) {
            _revealPath.clear();
            return;
        }
        const std::wstring nodePath = PathOfItem(node);
        if (nodePath.empty() || _revealTried.count(LowerPath(nodePath))) {
            _revealPath.clear();
            return;
        }
        _revealTried.insert(LowerPath(nodePath));
        LoadFolderIntoTree(node, nodePath, _treeGen);
        return;                                    // resumed on load completion
    }

    _revealPath.clear();
    NotifyReveal(node);
}

void ExplorerModel::NotifyReveal(element_ui::TreeBaseItem* item) {
    const auto observers = _observers;
    for (auto* observer : observers) observer->OnSearchRevealItem(item);
}

namespace {

// Case-insensitive substring test against a tree caption (UTF-8 in, needle already
// lower-cased). Empty needle matches everything.
bool CaptionMatchesFilter(const char* caption, const std::wstring& lowered) {
    if (lowered.empty()) return true;
    if (nullptr == caption) return false;
    std::wstring text = ZW_UTF2W(caption);
    ::CharLowerBuffW(text.data(), (DWORD)text.size());
    return text.find(lowered) != std::wstring::npos;
}

} // namespace

void ExplorerModel::SetTreeFilter(const std::wstring& text) {
    std::wstring lowered = text;
    ::CharLowerBuffW(lowered.data(), (DWORD)lowered.size());
    if (lowered == _treeFilter) return;
    _treeFilter = lowered;
    ApplyTreeFilter();
}

// A node stays visible when its caption matches, or when any descendant matches; a
// hidden node hides its whole subtree, so no orphans are left behind.
void ExplorerModel::ApplyTreeFilter() {
    std::vector<element_ui::TreeBaseItem*> roots;
    for (auto* root = _treeData.GetFirstRootItem(); root;
         root = element_ui::TreeBaseItem::GetNextItem(root)) {
        roots.push_back(root);
    }
    if (roots.empty()) return;

    auto caption = [](element_ui::TreeBaseItem* item) -> const char* {
        auto* node = item ? (element_ui::FileDirTreeItem*)item->GetRealItem() : nullptr;
        return node ? node->_text : nullptr;
    };

    // Pass 1 (bottom-up): does this node or any descendant match?
    std::unordered_map<element_ui::TreeBaseItem*, bool> matched;
    std::function<bool(element_ui::TreeBaseItem*)> compute = [&](element_ui::TreeBaseItem* item) {
        bool any = CaptionMatchesFilter(caption(item), _treeFilter);
        for (auto* child = item->GetFirstChildItem(); child;
             child = element_ui::TreeBaseItem::GetNextChildItem(child)) {
            if (compute(child)) any = true;
        }
        matched[item] = any;
        return any;
    };
    for (auto* root : roots) compute(root);

    // Pass 2 (top-down): a node is shown only when it and all its ancestors match.
    std::function<void(element_ui::TreeBaseItem*, bool)> apply =
        [&](element_ui::TreeBaseItem* item, bool ancestorVisible) {
            const bool visible = ancestorVisible && matched[item];
            element_ui::TreeBaseItem::SetItemVisbale(item, visible ? TRUE : FALSE);
            for (auto* child = item->GetFirstChildItem(); child;
                 child = element_ui::TreeBaseItem::GetNextChildItem(child)) {
                apply(child, visible);
            }
        };
    for (auto* root : roots) apply(root, true);

    NotifyTree();                 // single repaint for the whole pass
}

bool ExplorerModel::IsFavoritesGroup(element_ui::TreeBaseItem* item) const {
    if (nullptr == item || nullptr == _favoriteRoot) return false;
    return item->GetRealItem() == _favoriteRoot;
}

void ExplorerModel::SelectTreeItem(element_ui::TreeBaseItem* item) {
    // The favourites group has no path; the sidebar decides whether a click on it
    // toggles the group (label) or does nothing (icon).
    if (IsFavoritesGroup(item)) return;

    const std::wstring path = PathOfItem(item);
    if (path.empty()) return;

    const DWORD attr = ::GetFileAttributesW(path.c_str());
    const bool isDir = (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);

    if (Mode_Results == _mode) {
        // Picking a folder leaves the search view and browses it (the result list is
        // never narrowed by the tree). RunSearchNow rebuilds the tree, so the switch
        // is deferred until this click notification has unwound - otherwise the tree
        // item the caller still holds would dangle.
        const size_t pos = path.find_last_of(L'\\');
        const std::wstring target =
            isDir ? path
                  : ((pos == std::wstring::npos || pos == 0) ? std::wstring()
                                                             : path.substr(0, pos));
        TaskManager::Singleton().PostUITask([this, target] {
            if (!target.empty()) {
                // Point the browse view at the clicked favourite before leaving results
                // mode, but do not expand the normal tree: only the favourite node is
                // expanded when the user clicks its icon.
                _currentFolder = target;
                WatchBrowseFolder(target);   // this path bypasses SetFolder()
                RunSearchNow(std::wstring(), false, false);
            } else {
                RunSearchNow(std::wstring());
            }
        });
        return;
    }

    if (isDir) {
        // Selecting the folder that is already shown must not re-list it.
        if (LowerPath(path) != LowerPath(_currentFolder)) {
            SetFolder(path);
        }
        // A favourite navigates the list only. Its own subtree expands on an icon
        // click; the normal tree must stay untouched.
        return;
    }

    // A file node (only favourites create those): show its folder in the list.
    const size_t pos = path.find_last_of(L'\\');
    if (pos != std::wstring::npos && pos > 0) {
        const std::wstring folder = path.substr(0, pos);
        if (LowerPath(folder) != LowerPath(_currentFolder)) SetFolder(folder);
    }
}

// ---------------------------------------------------------------------------
// Directory watches
// ---------------------------------------------------------------------------
namespace {

// One watch costs a directory handle plus a 64 KiB pending read. The browsed folder is
// always worth it; expanded tree folders fill the rest and fall back to "read on expand".
constexpr size_t kMaxDirectoryWatches = 100;

// Folder path from the watcher's root plus the relative entry path it reports.
std::wstring WatchedEntryPath(const wchar_t* root, const std::wstring& relative)
{
    std::wstring full = root ? root : L"";
    while (full.size() > 3 && (full.back() == L'\\' || full.back() == L'/')) full.pop_back();
    if (!full.empty() && full.back() != L'\\' && full.back() != L'/') full += L'\\';
    full += relative;
    return full;
}

// True when `path` is `folder` or lies below it. Both sides are normalised: the watcher
// reports roots with and without the trailing separator.
bool IsSamePathOrUnder(const std::wstring& path, const std::wstring& folder)
{
    if (path.empty() || folder.empty()) return false;
    std::wstring p = LowerPath(path);
    std::wstring f = LowerPath(folder);
    while (f.size() > 3 && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
    if (p == f) return true;
    if (p.size() <= f.size() || 0 != p.compare(0, f.size(), f)) return false;
    return p[f.size()] == L'\\' || p[f.size()] == L'/';
}

bool SameFolder(const std::wstring& a, const std::wstring& b)
{
    if (a.empty() || b.empty()) return false;
    return IsSamePathOrUnder(a, b) && IsSamePathOrUnder(b, a);
}

// ParentFolderOf() reports a volume root as "C:"; a folder key needs the trailing separator.
std::wstring ParentFolderForWatch(const std::wstring& path)
{
    std::wstring parent = ExplorerModel::ParentFolderOf(path);
    if (parent.size() == 2 && parent[1] == L':') parent += L'\\';
    return parent;
}

// A bare drive letter ("D:") is that drive's current directory, not its root: CreateFile and
// ReadDirectoryChangesW need the trailing separator to reach the volume itself.
std::wstring NormalizeWatchFolder(const std::wstring& folder)
{
    std::wstring f = folder;
    while (f.size() > 3 && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
    if (f.size() == 2 && f[1] == L':') f += L'\\';
    return f;
}

// A node inserted into a filtered tree: hidden unless it matches. A match also shows the
// ancestors, which the filter pass would have hidden while nothing below them matched.
void ApplyFilterToNewNode(element_ui::TreeBaseItem* item, const std::wstring& filter)
{
    if (nullptr == item || filter.empty()) return;
    auto* real = item->GetRealItem();
    auto* node = real ? (element_ui::FileDirTreeItem*)real : nullptr;
    const bool matches = CaptionMatchesFilter(node ? node->_text : nullptr, filter);
    element_ui::TreeBaseItem::SetItemVisbale(item, matches ? TRUE : FALSE);
    if (!matches) return;
    for (auto* parent = item->_ppParentItem; nullptr != parent; parent = parent->_ppParentItem) {
        element_ui::TreeBaseItem::SetItemVisbale(parent, TRUE);
    }
}

} // namespace

void ExplorerModel::UpdateDirectoryWatches()
{
    // Effective set: the browsed folder first (that is the list's live view), then the
    // expanded tree folders up to the handle budget. Two keys can normalise to the same folder
    // ("D:" is the drive's current directory, the tree may also hold "D:\"), so the watcher
    // path is deduped: a second handle on one folder doubles the events for it.
    std::map<std::wstring, std::wstring> wanted;
    std::unordered_set<std::wstring> watchedPaths;
    const std::wstring browse = NormalizeWatchFolder(_currentFolder);
    if (!_browseWatchPath.empty() && PathIsDirectory(browse.c_str())) {
        wanted.emplace(_browseWatchPath, browse);
        watchedPaths.insert(LowerPath(browse));
    }
    for (const auto& kv : _treeWatchPaths) {
        if (wanted.size() >= kMaxDirectoryWatches) {
            if (!_watchCapLogged) {
                _watchCapLogged = true;
                LOG(INFO) << "[Explorer/watch] watching " << kMaxDirectoryWatches
                          << " folders; further expanded folders are read on expand only";
            }
            break;
        }
        if (0 != wanted.count(kv.first)) continue;
        const std::wstring path = NormalizeWatchFolder(kv.second);
        if (!watchedPaths.insert(LowerPath(path)).second) continue;
        wanted.emplace(kv.first, path);
    }

    // Drop what is no longer wanted. A folder that disappeared on disk is harmless here:
    // its pending read completes with 0 and the handle closes with the item.
    for (auto it = _watchedFolders.begin(); it != _watchedFolders.end();) {
        if (0 == wanted.count(it->first)) {
            _dirWatch.Remove(ZwStringW(it->second));
            it = _watchedFolders.erase(it);
        } else {
            ++it;
        }
    }

    // Add the new ones. A folder Create() cannot open stays out of _watchedFolders and the
    // next update retries; such a folder simply has no live refresh.
    for (const auto& kv : wanted) {
        if (0 != _watchedFolders.count(kv.first)) continue;
        if (_dirWatch.Create(this, ZwStringW(kv.second), /*recursive=*/false)) {
            _watchedFolders.emplace(kv.first, kv.second);
        }
    }
}

void ExplorerModel::WatchBrowseFolder(const std::wstring& folder)
{
    // An archive folder is not a file-system directory: there is nothing to watch.
    const std::wstring key =
        (!folder.empty() && !IsArchiveFolderPath(folder)) ? LowerPath(folder) : std::wstring();
    if (key == _browseWatchPath) return;
    _browseWatchPath = key;
    UpdateDirectoryWatches();
    if (!_browseWatchPath.empty() && 0 == _watchedFolders.count(_browseWatchPath)) {
        LOG(WARNING) << "[Explorer/watch] cannot watch the browsed folder: " << ZW_W2UTF(folder);
    }
}

bool ExplorerModel::EntryFromPath(const std::wstring& path, FileEntry& out) const
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;

    out.path  = path;
    out.attrs = data.dwFileAttributes;
    ULARGE_INTEGER size = {};
    size.HighPart = data.nFileSizeHigh;
    size.LowPart  = data.nFileSizeLow;
    out.size = size.QuadPart;
    ULARGE_INTEGER mtime = {};
    mtime.HighPart = data.ftLastWriteTime.dwHighDateTime;
    mtime.LowPart  = data.ftLastWriteTime.dwLowDateTime;
    out.mtime = (int64_t)mtime.QuadPart;
    out.parentLink = false;
    return true;
}

void ExplorerModel::ApplyListPatch(const ListChange& change)
{
    // Only a materialized browse listing can be patched. While another folder's listing is
    // in flight the rows do not belong to CurrentFolder, so wait for FillList to land.
    if (Mode_Browse != _mode || _currentFolder.empty() || IsArchiveFolderPath(_currentFolder) ||
        _listFolder.empty() ||
        0 != ::_wcsicmp(_listFolder.c_str(), _currentFolder.c_str())) {
        return;
    }

    auto less = [this](const FileEntry& a, const FileEntry& b) {
        return BrowseLess(a, b, _browseSortColumn, _browseSortDesc);
    };
    auto insertSorted = [this, &less](const FileEntry& entry) {
        auto pos = std::lower_bound(_listAllEntries.begin(), _listAllEntries.end(), entry, less);
        _listAllEntries.insert(pos, entry);
    };
    auto findPath = [](const std::wstring& path) {
        return [&path](const FileEntry& e) {
            return 0 == ::_wcsicmp(e.path.c_str(), path.c_str());
        };
    };

    switch (change.kind) {
    case ListChange::Added:
        // A burst can report the same entry twice; a second row would be a duplicate.
        if (_listAllEntries.end() != std::find_if(_listAllEntries.begin(), _listAllEntries.end(),
                                                  findPath(change.entry.path))) {
            return;
        }
        insertSorted(change.entry);
        RebuildListEntries();
        NotifyList(change);
        break;
    case ListChange::Removed: {
        auto it = std::find_if(_listAllEntries.begin(), _listAllEntries.end(),
                               findPath(change.entry.path));
        if (it == _listAllEntries.end()) return;
        _listAllEntries.erase(it);
        RebuildListEntries();
        NotifyList(change);
        break;
    }
    case ListChange::Updated: {
        auto it = std::find_if(_listAllEntries.begin(), _listAllEntries.end(),
                               findPath(change.entry.path));
        if (it == _listAllEntries.end()) {
            // A write to an entry we never listed (created between watcher batches): insert it.
            insertSorted(change.entry);
            ListChange added = change;
            added.kind = ListChange::Added;
            RebuildListEntries();
            NotifyList(added);
            return;
        }
        it->size  = change.entry.size;
        it->mtime = change.entry.mtime;
        it->attrs = change.entry.attrs;
        // With size/date order the changed value also changes the row's position.
        if (2 == _browseSortColumn || 3 == _browseSortColumn) {
            RefilterList();
            return;
        }
        RebuildListEntries();
        NotifyList(change);
        break;
    }
    case ListChange::Renamed: {
        auto it = std::find_if(_listAllEntries.begin(), _listAllEntries.end(),
                               findPath(change.oldPath));
        if (it != _listAllEntries.end()) _listAllEntries.erase(it);
        insertSorted(change.entry);
        RebuildListEntries();
        NotifyList(change);
        break;
    }
    case ListChange::Full:
    default:
        RefilterList();
        break;
    }
}

void ExplorerModel::OnFileDirectoryChange(DirectoryChangeEventType type, const wchar_t* root,
                                          const std::wstring& path)
{
    if (DirectoryChange_Renamed == type) return;   // handled by OnFileDirectoryRename

    const std::wstring full = WatchedEntryPath(root, path);
    const bool inBrowseFolder = SameFolder(ParentFolderForWatch(full), _currentFolder);
    if (DirectoryChange_Created == type) {
        OnDirectoryCreated(full);
    } else if (DirectoryChange_Deleted == type) {
        OnDirectoryDeleted(full);
    } else if (DirectoryChange_Modified != type) {
        return;
    }

    // The entry's parent decides which folder changed, not the watch root. No debounce: the
    // event is already on the UI thread and only the affected row is patched.
    if (!inBrowseFolder) return;

    ListChange change;
    if (DirectoryChange_Created == type) {
        change.kind = ListChange::Added;
    } else if (DirectoryChange_Deleted == type) {
        change.kind = ListChange::Removed;
        change.entry.path = full;
    } else {
        change.kind = ListChange::Updated;
    }
    if (ListChange::Removed != change.kind && !EntryFromPath(full, change.entry)) {
        return;   // a Created event racing with a delete: the following Deleted patches it
    }
    ApplyListPatch(change);
}

void ExplorerModel::OnDirectoryCreated(const std::wstring& path)
{
    if (path.empty() || !PathIsDirectory(path.c_str())) return;

    const std::wstring parent = ParentFolderForWatch(path);
    if (parent.empty()) return;
    const std::wstring parentKey = LowerPath(parent);
    // Not enumerated yet: the first expand reads the folder, so there is nothing to insert.
    if (0 == _loadedDirs.count(parentKey)) return;
    if (nullptr != FindItemByPath(path)) return;

    auto* parentItem = FindItemByPath(parent);
    if (nullptr == parentItem) return;
    auto* real = parentItem->GetRealItem();
    if (nullptr == real) return;

    // Keep the alphabetical order the folder was read in; NewEntryNode appends otherwise.
    const std::wstring leaf = LeafName(path);
    element_ui::TreeBaseItem* before = nullptr;
    if (auto* children = real->GetChildList()) {
        for (auto* child = children->GetFirstItem(); nullptr != child;
             child = element_ui::TreeBaseItem::GetNextItem(child)) {
            if (0 < ::_wcsicmp(LeafName(PathOfItem(child)).c_str(), leaf.c_str())) {
                before = child;
                break;
            }
        }
    }

    FileEntry entry;
    entry.path  = path;
    entry.attrs = FILE_ATTRIBUTE_DIRECTORY;
    auto* node = NewEntryNode(real, entry, before);
    if (nullptr == node) return;

    _dirHasChildren[parentKey] = true;
    ApplyFilterToNewNode(node, _treeFilter);
    // The user had this folder expanded before it disappeared: restore that now that it is
    // back, so its children appear without another click.
    if (_expandedPaths.count(LowerPath(path))) {
        element_ui::TreeBaseItem::SetExpanded(node, TRUE);
        EnsureChildrenLoaded(node);
    }
    NotifyTreeItems();
}

void ExplorerModel::OnDirectoryDeleted(const std::wstring& path)
{
    if (path.empty()) return;

    if (nullptr != FindItemByPath(path)) {
        const std::wstring parent = ParentFolderForWatch(path);
        RemoveNode(path);
        if (!parent.empty()) {
            auto* parentItem = FindItemByPath(parent);
            auto* real = parentItem ? parentItem->GetRealItem() : nullptr;
            auto* children = real ? real->GetChildList() : nullptr;
            _dirHasChildren[LowerPath(parent)] = (nullptr != children && children->Size() > 0);
        }
        if (!_treeFilter.empty()) ApplyTreeFilter();
        NotifyTreeItems();
    }

    // The list was showing the deleted folder or a folder below it: go up instead of
    // leaving an empty pane. Added/removed files inside it are covered by the refresh.
    if (IsSamePathOrUnder(_currentFolder, path)) {
        const std::wstring up = ParentFolderForWatch(_currentFolder);
        if (!up.empty()) NavigateTo(up);
    }
}

void ExplorerModel::OnFileDirectoryRename(const wchar_t* root, const std::wstring& oldPath,
                                          const std::wstring& newPath)
{
    const std::wstring oldFull = WatchedEntryPath(root, oldPath);
    const std::wstring newFull = WatchedEntryPath(root, newPath);
    if (oldFull.empty() || newFull.empty()) return;

    // Tree: drop the old node (its subtree and watches go with it) and insert the new one.
    // A renamed folder's subtree is re-read on the next expand instead of being re-keyed
    // recursively; that keeps the path indexes and the watch set consistent.
    const bool tracked = nullptr != FindItemByPath(oldFull);
    if (tracked) RemoveNode(oldFull);
    OnDirectoryCreated(newFull);
    if (tracked) {
        if (!_treeFilter.empty()) ApplyTreeFilter();
        NotifyTreeItems();
    }

    // The list follows a folder renamed while it was open; a rename of one of its children
    // just re-lists it.
    if (IsSamePathOrUnder(_currentFolder, oldFull)) {
        const std::wstring suffix = _currentFolder.substr(oldFull.size());
        NavigateTo(newFull + suffix);
        return;
    }
    if (SameFolder(ParentFolderForWatch(newFull), _currentFolder)) {
        ListChange change;
        change.kind    = ListChange::Renamed;
        change.oldPath = oldFull;
        if (!EntryFromPath(newFull, change.entry)) return;
        ApplyListPatch(change);
    }
}

} // namespace editor_app
