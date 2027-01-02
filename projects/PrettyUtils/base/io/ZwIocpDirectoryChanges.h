#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include "PrettyUtils/base/buffer/ZwBlockBuffer.h"
#include "PrettyUtils/base/common/ZwWeakPtr.h"
#include "ZwCompletionPort.h"

enum DirectoryChangeEventType {
  DirectoryChange_Created  = 0,
  DirectoryChange_Deleted  = 1,
  DirectoryChange_Modified = 2,
  DirectoryChange_Renamed  = 3
};

class PRETTYTEXT_CLASS ZwIocpDirectoryChangeClient
{
public:
  virtual void OnFileDirectoryChange(DirectoryChangeEventType, const wchar_t *root, const std::wstring& path) = 0;
  virtual void OnFileDirectoryRename(const wchar_t *root, const std::wstring& oldPath,const std::wstring& newPath) = 0;
};

struct OverlappedDirectoryChange;

// One watch. `id` is the identity carried by the completion packets and by the batches that
// wait in the stream: Windows hands the handle value of a closed watch to the next CreateFile
// immediately, so a handle is not an identity.
class PRETTYTEXT_CLASS ZwIocpDirectoryChangeItem
{
public:
  ZwIocpDirectoryChangeItem(uint32_t id, ZwIocpDirectoryChangeClient* sink, const ZwStringW& path,
                            HANDLE file)
    : _id(id)
    , _file(file)
    , _path(path)
    , _sink(sink)
  {}

  ~ZwIocpDirectoryChangeItem()
  {
    if (_file) {
      CloseHandle(_file);
    }
  }

  uint32_t GetId() const { return _id; }
  HANDLE GetHandle() const { return _file; }
  const ZwStringW& GetFolder() const { return _path; }
  ZwIocpDirectoryChangeClient* GetSink() const { return _sink; }
  OverlappedDirectoryChange* GetOverlapped() const { return _overlapped; }
  void SetOverlapped(OverlappedDirectoryChange* overlapped) { _overlapped = overlapped; }

  // Remove() cancels on the UI thread while the completion thread may be re-arming the read,
  // so the two share this lock: exactly one of them owns the teardown, and no read may be
  // armed after `closing` was set.
  std::mutex lock;
  bool       closing      = false;   // guarded by `lock`
  int        pendingReads = 0;       // guarded by `lock`

private:
  uint32_t                     _id;
  HANDLE                       _file;
  ZwStringW                    _path;
  ZwIocpDirectoryChangeClient* _sink       = nullptr;
  OverlappedDirectoryChange*   _overlapped = nullptr;
};

// Kept with the pending read: OnIoComplete re-arms with the handle only, and the completion
// thread must not consult the watch map (the UI thread mutates it). `item` stays valid until
// the watch's last completion, so it is the only thing the completion thread needs.
struct OverlappedDirectoryChange
{
    OVERLAPPED ov;      // must stay first: the port hands this pointer back
    ZwIocpDirectoryChangeItem* item = nullptr;
    HANDLE     directory = INVALID_HANDLE_VALUE;
    bool       recursive = true;
    // ReadDirectoryChangesW accepts a misaligned lpBuffer but then never delivers a
    // completion, so the padding here keeps the notify buffer DWORD-aligned.
    alignas(8) char buffer[64 * 1024];
};

class PRETTYTEXT_CLASS ZwIocpDirectoryChanges: public CompletionObject, public ZwWeakPtr{
public:
  void OnIoComplete(OVERLAPPED *, intptr_t) override;

public:
  ZwIocpDirectoryChanges();
  // Cancels every pending read and waits (bounded) for its completion, so no packet can reach
  // this object after it is gone.
  ~ZwIocpDirectoryChanges();
  // `recursive` covers the whole subtree; pass false for a watch that follows a single folder.
  // False when the folder cannot be opened or the first read cannot be armed; nothing is left
  // registered in that case, so the caller may retry later.
  bool Create(ZwIocpDirectoryChangeClient* sink,const ZwStringW& path, bool recursive = true);
  void Remove(const ZwStringW& path);
  // Re-arms a watch that already exists for `hDirect`; `overlapped` is ignored (the read must
  // use the watch's own OVERLAPPED, which carries the identity).
  bool ReadDirectoryChanges(HANDLE hDirect, OVERLAPPED* overlapped = nullptr,
                            bool recursive = true);
  void Close();
  void OnIdle();

private:
  void PostConsumeTask();
  bool ArmLocked(ZwIocpDirectoryChangeItem* item);
  void TeardownItem(ZwIocpDirectoryChangeItem* item);
  void RemoveItem(std::map<uint32_t, ZwIocpDirectoryChangeItem*>::iterator it);

  ZwCompletionPort *_iocpPort = nullptr;
  ZwBlockBuffer _ioStream;
  // Created on the owning thread: WeakPtrFactory must not be touched from the port thread.
  base::WeakPtr<bool> _weak;
  uint32_t _nextWatchId = 1;
  std::map<uint32_t, ZwIocpDirectoryChangeItem*> _watches;          // UI thread only
  std::map<HANDLE, uint32_t>                     _watchIdsByHandle; // UI thread only
  // Items whose last read is still in flight; the completion thread frees them.
  std::atomic<int> _awaitingTeardown{ 0 };
};
