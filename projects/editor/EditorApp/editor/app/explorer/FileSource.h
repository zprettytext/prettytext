#pragma once
// ---------------------------------------------------------------------------
// FileSource.h - data sources used by ExplorerApp.
//
// Two roles, kept apart:
//   IFolderEnumerator - the folder tree (and the browse list): plain enumeration
//                       of a folder's direct children. No search involved.
//   PrettyTextSrvProvider    - the index service connection: lazy start, status probe and
//                       the USN change stream. It does not answer queries: the
//                       result list queries the in-process index (LocalIndex.h).
//
// Implementations:
//   LocalProvider   : file system enumeration for the tree / browse list.
//
// Sources are called from several worker threads, so state is synchronized.
// ---------------------------------------------------------------------------
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "PrettyTextSrvClient.h"

namespace editor_app {

inline bool HasWildcard(const std::wstring& text) {
    return text.find_first_of(L"*?") != std::wstring::npos;
}

// A query containing a path separator (or a drive prefix) is matched against the
// full path, like Everything does; a bare name query stays a name search.
inline bool LooksLikePathQuery(const std::wstring& text) {
    if (text.find_first_of(L"\\/") != std::wstring::npos) return true;
    return text.size() >= 2 && text[1] == L':';
}

// Everything accepts both separators; the index stores Windows paths.
inline std::wstring NormalizeQuerySeparators(const std::wstring& text) {
    std::wstring out = text;
    for (wchar_t& c : out)
        if (c == L'/') c = L'\\';
    return out;
}

struct FileEntry {
    std::wstring path;
    uint64_t     size = 0;
    int64_t      mtime = 0;
    uint32_t     attrs = 0;
    // Synthetic first row of a folder listing: "..", jumps to the parent folder. It is not a
    // file on disk, so the shell context menu does not apply and the count skips it.
    bool parentLink = false;
    bool IsDir() const { return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0; }
};

// One page of a paged search. `total` is the exact number of matches and
// `resultSetId` is the handle for the following pages.

// Error state shared by the providers. Inherited virtually below: LocalProvider
// implements both interfaces and must keep a single error slot.
class ProviderError {
public:
    // Reason the last call failed (empty on success). Safe to call from any thread.
    std::string lastError() const {
        std::lock_guard<std::mutex> lk(errMtx_);
        return lastError_;
    }

protected:
    void setError(const std::string& e) {
        std::lock_guard<std::mutex> lk(errMtx_);
        lastError_ = e;
    }

private:
    mutable std::mutex errMtx_;
    std::string        lastError_;
};

// Enumeration of one folder's direct children. This is all the tree ever uses.
class IFolderEnumerator : public virtual ProviderError {
public:
    virtual ~IFolderEnumerator() {}
    virtual bool ListDir(const std::wstring& folder, std::vector<FileEntry>& out) = 0;
};



// service-backed searcher: talks to the search service.
class PrettyTextSrvProvider : public ProviderError {
public:
    // Connects once, launching the elevated service when `allowStart` is set, and
    // always leaves the launch permission off again. Blocking: call from a worker.
    bool Connect(bool allowStart) {
        client_.SetAllowStart(allowStart);
        // The first launch scans the MFT (~20 s) before it serves: wait for it.
        const bool ok = client_.EnsureConnected(60000);
        client_.SetAllowStart(false);
        if (!ok) setError(client_.lastError());      // reason for the status bar
        return ok;
    }
    // USN change stream (the GUI owns its index copy, see LocalIndex.h).
    // `onSubscribed` runs on the stream thread when the service accepted the subscription.
    bool StartChangeStream(const std::vector<PrettyTextSrvVolPos>& volumes,
                           std::function<void(uint32_t)> onResync,
                           std::function<void(uint32_t, uint64_t,
                                              std::vector<pti::usn::Change>)> onChanges,
                           std::function<void(uint32_t holdSeconds)> onMaintenance,
                           std::function<void(uint32_t)> onSubscribed,
                           std::string& err) {
        return client_.StartChangeStream(volumes, std::move(onResync), std::move(onChanges),
                                        std::move(onMaintenance), std::move(onSubscribed), err);
    }
    // False once the stream thread exited (service gone): the model re-subscribes.
    bool ChangeStreamActive() const { return client_.ChangeStreamActive(); }
    // Stops the change stream only (the request/response connection stays up).
    void StopChangeStream() { client_.StopChangeStream(); }
    // True when the service reported that it is not replacing a generation file, i.e. when the
    // database files may be mapped. Mapped files cannot be renamed over by the service.
    bool ServiceReady() const { return client_.ServiceReady(); }

    // The service asked for the generation back (MSG_MAINTENANCE): the model unmaps the index
    // and stops the data stream (that is what the service waits for); the message connection
    // stays up so MSG_INDEX_READY can trigger the reload. `seconds` only holds back new
    // connects for the rebuild window.
    void StepAsideForMaintenance(uint32_t seconds) { client_.SuspendForMaintenance(seconds); }
    // True during a rebuild window: new connects are held back (see SuspendForMaintenance).
    // Note this does not gate mapping - MSG_INDEX_READY may arrive while the window is open.
    bool ServiceSuspended() const { return client_.suspended(); }
    // Fired when the service announces MSG_INDEX_READY (generation published, files mappable).
    void SetIndexReadyCallback(std::function<void()> fn) {
        client_.SetIndexReadyCallback(std::move(fn));
    }
    // The service pushes its state (generation + ready) on accept and on every change; the
    // callback runs on the UI thread. The model reacts to it instead of probing on a timer.
    void SetIndexStateCallback(std::function<void(uint64_t, bool)> fn) {
        client_.SetIndexStateCallback(std::move(fn));
    }
    // Fired on the UI thread when the message connection was lost (service stopped).
    void SetDisconnectedCallback(std::function<void()> fn) {
        client_.SetDisconnectedCallback(std::move(fn));
    }

    // One-shot status query (never launches the service, blocking: call from a worker): the
    // service's index generation and whether it may be mapped. Kept for the initial state when
    // the Explorer body opens - afterwards the pushes above keep the model current.
    bool IndexState(uint64_t& indexGeneration) {
        return client_.IndexState(indexGeneration);
    }

private:
    PrettyTextSrvClient client_;
};

// Local file system: folder enumeration for the tree and the browse list. It never
// searches - a search without an index has no answer, which is reported instead.
class LocalProvider : public IFolderEnumerator {
public:
    bool ListDir(const std::wstring& folder, std::vector<FileEntry>& out) override;
};

} // namespace editor_app
