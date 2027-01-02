#include "stdafx.h"
#include <cstddef>
#include "ZwIocpDirectoryChanges.h"

static const int kDirectoryChangeBufferSize = 64 * 1024;

namespace {

// Header of one batch in the stream: the watch id followed by the notification bytes.
// A plain uint32_t keeps the record 4-byte aligned, which is what ZwBlockBuffer hands back.
struct DirectoryChangeItem {
    uint32_t watchId;
};

// Only names, size and last-write time are needed by the tree and the browse list. Flags
// such as SECURITY/ATTRIBUTES/CREATION need more than FILE_LIST_DIRECTORY access on some
// systems and can make the read appear armed while never delivering anything.
constexpr DWORD kNotifyMask = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                              FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
} // namespace

ZwIocpDirectoryChanges::ZwIocpDirectoryChanges() :_ioStream(512 * 1024), _weak(GetWeakPtr())
{
    _iocpPort = &ZwCompletionPort::SingleInstance();
}

ZwIocpDirectoryChanges::~ZwIocpDirectoryChanges()
{
    Close();
    // No posted drain may run against a destroyed object once Close() has drained the reads.
    Cancel();
}

void ZwIocpDirectoryChanges::OnIoComplete(OVERLAPPED* loverlapped, intptr_t readSize)
{
    OverlappedDirectoryChange* ovDirect = (OverlappedDirectoryChange*)loverlapped;
    ZWASSERT(nullptr != ovDirect);
    if (nullptr == ovDirect) {
        return;
    }
    ZwIocpDirectoryChangeItem* item = ovDirect->item;
    if (nullptr == item) {
        return;
    }

    const uint32_t watchId = item->GetId();
    bool consumed = false;
    if (readSize > 0) {
        DirectoryChangeItem* p = (DirectoryChangeItem*)_ioStream.GetNoCopyBlockPtr(
            int(readSize + (intptr_t)sizeof(DirectoryChangeItem)));
        if (nullptr != p) {
            p->watchId = watchId;
            memcpy((char*)p + sizeof(DirectoryChangeItem), ovDirect->buffer, (size_t)readSize);
            _ioStream.WriteNoCopyBlockPtr(int(readSize + (intptr_t)sizeof(DirectoryChangeItem)));
            consumed = true;
        }
        else {
            // The stream only drains on the UI thread; silently dropping here hides exactly
            // the failure this line is meant to expose.
            LOG(WARNING) << "[dirwatch] notification stream full, dropping " << readSize
                         << " bytes for watch id " << watchId;
        }
    }

    bool teardownHere = false;
    {
        std::lock_guard<std::mutex> guard(item->lock);
        --item->pendingReads;
        // Re-arm right away so no change is missed between two reads, unless the watch is
        // going away. OnIoComplete runs on the port thread, so this never touches the maps.
        if (!item->closing) {
            ArmLocked(item);
        }
        if (item->closing && 0 == item->pendingReads) {
            teardownHere = true;
        }
    }

    if (consumed) {
        PostConsumeTask();
    }
    if (teardownHere) {
        TeardownItem(item);
        _awaitingTeardown.fetch_sub(1);
    }
}

void ZwIocpDirectoryChanges::PostConsumeTask()
{
   // Copying the member is deliberate: GetWeakPtr() mutates the factory and must stay on the
   // owning thread.
   const base::WeakPtr<bool> weak = _weak;
   TaskManager::Singleton().PostUITask([this, weak] {
        if (weak.WasInvalidated()) return;
        OnIdle();
    });
}

// Requires item->lock (see RemoveItem).
bool ZwIocpDirectoryChanges::ArmLocked(ZwIocpDirectoryChangeItem* item)
{
    if (nullptr == _iocpPort || nullptr == item || item->closing) {
        return false;
    }
    OverlappedDirectoryChange* ovDirect = item->GetOverlapped();
    if (nullptr == ovDirect) {
        return false;
    }
    memset(&ovDirect->ov, 0, sizeof(OVERLAPPED));
    ovDirect->item      = item;
    ovDirect->directory = item->GetHandle();
    if (!::ReadDirectoryChangesW(item->GetHandle(), ovDirect->buffer, kDirectoryChangeBufferSize,
            ovDirect->recursive ? TRUE : FALSE, kNotifyMask, nullptr, &ovDirect->ov, nullptr)) {
        LOG(WARNING) << "[dirwatch] ReadDirectoryChangesW failed, error " << ::GetLastError();
        return false;
    }
    ++item->pendingReads;
    return true;
}

void ZwIocpDirectoryChanges::TeardownItem(ZwIocpDirectoryChangeItem* item)
{
    if (nullptr == item) {
        return;
    }
    OverlappedDirectoryChange* ovDirect = item->GetOverlapped();
    delete item;                    // item destructor closes the handle
    if (nullptr != ovDirect && nullptr != _iocpPort) {
        _iocpPort->FreeOverlappedObject(&ovDirect->ov);
    }
}

void ZwIocpDirectoryChanges::RemoveItem(
    std::map<uint32_t, ZwIocpDirectoryChangeItem*>::iterator it)
{
    ZwIocpDirectoryChangeItem* item = it->second;
    _watches.erase(it);
    if (nullptr == item) {
        return;
    }
    _watchIdsByHandle.erase(item->GetHandle());

    bool teardownHere = false;
    {
        std::lock_guard<std::mutex> guard(item->lock);
        item->closing = true;
        // A read is still outstanding: cancel it and let the thread that processes its last
        // completion free the item, so the kernel never writes into a freed buffer.
        if (item->pendingReads > 0) {
            ::CancelIoEx(item->GetHandle(), nullptr);
            _awaitingTeardown.fetch_add(1);
        }
        else {
            teardownHere = true;    // nothing to cancel (ERROR_NOT_FOUND is expected)
        }
    }
    if (teardownHere) {
        TeardownItem(item);
    }
}

bool ZwIocpDirectoryChanges::Create(ZwIocpDirectoryChangeClient* sink, const ZwStringW& path,
                                    bool recursive)
{
    if (!_iocpPort || nullptr == sink) {
        return false;
    }

    HANDLE file = ::CreateFile(path.c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    if (INVALID_HANDLE_VALUE == file) {
        LOG(WARNING) << "[dirwatch] cannot open " << ZW_W2UTF(path.ConstString())
                     << ", error " << ::GetLastError();
        return false;
    }

    if (!_iocpPort->AddHandleObject(file, this)) {
        LOG(WARNING) << "[dirwatch] cannot attach to completion port: "
                     << ZW_W2UTF(path.ConstString()) << ", error " << ::GetLastError();
        ::CloseHandle(file);
        return false;
    }

    // Windows reuses the handle value of a closed watch. Every removal keeps the two maps in
    // sync, so a hit here means a bookkeeping bug: drop the entry instead of touching the
    // handle, which the new watch already owns.
    auto stale = _watchIdsByHandle.find(file);
    if (stale != _watchIdsByHandle.end()) {
        LOG(ERROR) << "[dirwatch] handle " << file << " is still tracked as watch id "
                   << stale->second << "; dropping that entry";
        _watches.erase(stale->second);
        _watchIdsByHandle.erase(stale);
    }

    OverlappedDirectoryChange* ovDirect = (OverlappedDirectoryChange*)
        _iocpPort->MallocOverlappedObject(sizeof(OverlappedDirectoryChange));
    if (nullptr == ovDirect) {
        LOG(WARNING) << "[dirwatch] no overlapped buffer for "
                     << ZW_W2UTF(path.ConstString());
        ::CloseHandle(file);
        return false;
    }
    ovDirect->directory = file;
    ovDirect->recursive = recursive;

    ZwIocpDirectoryChangeItem* item =
        new ZwIocpDirectoryChangeItem(_nextWatchId, sink, path, file);
    item->SetOverlapped(ovDirect);
    ovDirect->item = item;

    bool armed = false;
    {
        std::lock_guard<std::mutex> guard(item->lock);
        armed = ArmLocked(item);
    }
    if (!armed) {
        // Nothing is pending, so this side owns the teardown (ArmLocked logged the API error).
        TeardownItem(item);
        return false;
    }

    ++_nextWatchId;
    _watches[item->GetId()]       = item;
    _watchIdsByHandle[file]       = item->GetId();
    return true;
}

bool ZwIocpDirectoryChanges::ReadDirectoryChanges(HANDLE hDirect, OVERLAPPED* /*overlapped*/,
                                                   bool recursive)
{
    auto id = _watchIdsByHandle.find(hDirect);
    if (id == _watchIdsByHandle.end()) {
        return false;
    }
    auto it = _watches.find(id->second);
    if (it == _watches.end() || nullptr == it->second) {
        return false;
    }
    ZwIocpDirectoryChangeItem* item = it->second;
    std::lock_guard<std::mutex> guard(item->lock);
    if (item->pendingReads > 0) {
        return false;                  // one read per watch: the completion re-arms it
    }
    if (nullptr != item->GetOverlapped()) {
        item->GetOverlapped()->recursive = recursive;
    }
    return ArmLocked(item);
}

void ZwIocpDirectoryChanges::Remove(const ZwStringW& path)
{
    for (auto it = _watches.begin(); it != _watches.end(); ++it) {
        if (nullptr != it->second && it->second->GetFolder() == path) {
            RemoveItem(it);
            return;
        }
    }
}

void ZwIocpDirectoryChanges::Close()
{
    while (!_watches.empty()) {
        RemoveItem(_watches.begin());
    }
    if (0 == _awaitingTeardown.load() || nullptr == _iocpPort || !_iocpPort->IsWorkerRunning()) {
        return;     // nothing is in flight, or no worker is left to dequeue a cancellation
    }
    // Cancelled reads still have to be dequeued by the port thread before the stream and this
    // object may go away.
    for (int waited = 0; waited < 250 && _awaitingTeardown.load() > 0; ++waited) {
        ::Sleep(1);
    }
    if (_awaitingTeardown.load() > 0) {
        // Never free memory the kernel may still write into; a late completion still frees it.
        LOG(WARNING) << "[dirwatch] " << _awaitingTeardown.load()
                     << " watch(es) still pending at close; their buffers are abandoned";
    }
}

void ZwIocpDirectoryChanges::OnIdle()
{
    while (true) {
        char* base = nullptr;
        int buffer_len = 0;
        if (_ioStream.GetBlock(&base, &buffer_len) <= 0) break;

        DirectoryChangeItem* p = (DirectoryChangeItem*)base;
        base = (char*)p + sizeof(DirectoryChangeItem);
        const int notifyLen = buffer_len - (int)sizeof(DirectoryChangeItem);
        auto it = _watches.find(p->watchId);
        if (it == _watches.end() || nullptr == it->second || nullptr == it->second->GetSink() ||
            notifyLen <= 0) {
            _ioStream.FreeBlock(buffer_len);
            continue;
        }

        ZwIocpDirectoryChangeClient* sink = it->second->GetSink();
        // Copy the root: a sink may remove this watch while handling an entry (a watched
        // folder was deleted), which frees the item the root used to point into.
        const std::wstring root = it->second->GetFolder().ConstString();

        int remaining = notifyLen;
        while (remaining > 0) {
            PFILE_NOTIFY_INFORMATION info = (PFILE_NOTIFY_INFORMATION)base;
            const int entryLen = int(offsetof(FILE_NOTIFY_INFORMATION, FileName)) +
                                 int(info->FileNameLength);
            if (entryLen > remaining) break;     // truncated batch: stop instead of reading on

            std::wstring curPath(info->FileName, info->FileNameLength / 2);
            if (info->Action == FILE_ACTION_RENAMED_OLD_NAME) {
                if (info->NextEntryOffset != 0) {
                    base += info->NextEntryOffset;
                    remaining -= (int)info->NextEntryOffset;
                    info = (PFILE_NOTIFY_INFORMATION)base;
                    if (info->Action == FILE_ACTION_RENAMED_NEW_NAME) {
                        std::wstring newFile(info->FileName, info->FileNameLength / 2);
                        sink->OnFileDirectoryRename(root.c_str(), curPath, newFile);
                    }
                    else {
                        sink->OnFileDirectoryChange(DirectoryChange_Deleted, root.c_str(), curPath);
                        continue;
                    }
                }
                else {
                    sink->OnFileDirectoryChange(DirectoryChange_Deleted, root.c_str(), curPath);
                    break;
                }
            }
            else {
                switch (info->Action) {
                case FILE_ACTION_ADDED:
                case FILE_ACTION_RENAMED_NEW_NAME:
                    sink->OnFileDirectoryChange(DirectoryChange_Created, root.c_str(), curPath);
                    break;
                case FILE_ACTION_REMOVED:
                    sink->OnFileDirectoryChange(DirectoryChange_Deleted, root.c_str(), curPath);
                    break;
                case FILE_ACTION_MODIFIED:
                default:  sink->OnFileDirectoryChange(DirectoryChange_Modified, root.c_str(), curPath);
                }
            }

            if (info->NextEntryOffset == 0) break;
            base += info->NextEntryOffset;
            remaining -= (int)info->NextEntryOffset;
        }
        _ioStream.FreeBlock(buffer_len);
    }
}

class  TestZwIocpDirectoryChangeClient :public ZwIocpDirectoryChangeClient
{
public:
    void OnFileDirectoryChange(DirectoryChangeEventType changType, const wchar_t* root, const std::wstring& path)
    {
        if (changType != DirectoryChange_Modified)
            printf("OnFileDirectoryChange\n");
    }
    void OnFileDirectoryRename(const wchar_t* root, const std::wstring& oldPath, const std::wstring& newPath)
    {
        printf("OnFileDirectoryRename\n");
    }
};

void TestZwIocpDirectoryChange()
{
    ZwIocpDirectoryChanges dirChange;
    TestZwIocpDirectoryChangeClient client;

    dirChange.Create(&client, L"D:\\test");

    while (1)
    {
        Sleep(1);
        dirChange.OnIdle();
    }
}
