#pragma once
// ---------------------------------------------------------------------------
// SrvIocpMessageChannel.h - the message connection to prettytext_srv, served by the
// process-wide completion port (ZwCompletionPort, started once in AppImpl::Init).
//
// Two channels, two responsibilities (the data channel is PrettyTextSrvChangeStream):
//   * message channel (this class): server -> GUI status broadcast. The service
//     pushes MSG_INDEX_STATE_ACK when the connection is accepted and whenever the state
//     changes; the only GUI -> server frame is MSG_SHUTDOWN (Help -> Exit Index Service).
//   * data channel: GUI subscribes, the server streams USN batches.
//
// Only the message channel moved to IOCP. No thread ever blocks in ReadFile: the read is
// re-armed from the completion-port thread and every complete frame is handed to the
// frame hook *posted to the UI thread* (TaskManager::PostUITask) - handlers never run on
// the completion port. There is no blocking WaitFrame any more: a consumer either routes
// every frame through the hook (the persistent client does) or drives a one-shot
// handshake from it (the shutdown request does).
//
// Threads:
//   * Open/Close/Send - the caller (PrettyTextSrvClient serialises them).
//   * OnRead/OnWrite/OnDisConnect - the completion-port thread. They only copy bytes,
//     reassemble one frame, post the frame / close hook to the UI thread and re-arm the
//     next read. The posted task carries only the hook copy and the frame data, never a
//     channel pointer, so a channel torn down while the task was queued is never touched.
//   * Frame / close hooks - the UI thread.
//
// The wire types are fully qualified (`::pti::ipc::FrameHeader`, `::pti::u*`) on purpose:
// this header is included from editor_app code that has no `using namespace
// prettytext_srv_ipc`, and a bare `u32` there would not resolve.
// ---------------------------------------------------------------------------
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "PrettyTextSrvProtocol.h"
#include "PrettyUtils/base/io/ZwIocpPipe.h"

namespace editor_app {

class SrvIocpMessageChannel : public ZwIocpPipeClient {
public:
    SrvIocpMessageChannel() = default;
    ~SrvIocpMessageChannel() override;
    SrvIocpMessageChannel(const SrvIocpMessageChannel&) = delete;
    SrvIocpMessageChannel& operator=(const SrvIocpMessageChannel&) = delete;

    // Opens \\.\pipe\<pipeName> (GENERIC_READ|GENERIC_WRITE, share 0, overlapped) and
    // posts the first read. `err` receives GetLastError() when the open fails.
    bool Open(const std::wstring& pipeName, DWORD* err);
    // Cancels pending IO, waits for the in-flight completion, unregisters the pipe and
    // drops every reference to the pipe. Idempotent; never call it from a client callback.
    void Close();

    bool  active() const { return _active.load(); }
    DWORD lastError() const { return _error.load(); }

    // Frame hook, invoked on the UI thread for every received frame (posted by OnRead).
    // Returning true consumes the frame. The hook may use the channel (Send for
    // MSG_SHUTDOWN, Close to abort): it runs off the completion port, so it does not
    // risk a re-entrant read.
    using EventFn = std::function<bool(const ::pti::ipc::FrameHeader&,
                                       const std::vector<::pti::u8>&)>;
    void SetEventHandler(EventFn fn);

    // Close hook, invoked on the UI thread when the connection was dropped by the peer or
    // a read failed (not for an owner-initiated Close()): `error` is the completion code.
    // This is how a one-shot handshake learns that the peer went away.
    using CloseFn = std::function<void(DWORD error)>;
    void SetCloseHandler(CloseFn fn);

    // Sends one GUI -> server frame (MSG_SHUTDOWN today): the message channel is otherwise
    // server -> GUI only. False when the channel is closed or the write could not be posted
    // (another write is still in flight). WriteAsync copies the frame, so `payload` may be
    // temporary.
    bool Send(::pti::u16 type, ::pti::u32 requestId, const void* payload, ::pti::u32 len);

private:
    // ZwIocpPipeClient
    void OnConnect(OverlappedPipe* ov, bool success) override {}
    void OnDisConnect(OverlappedPipe* ov, DWORD error) override;
    void OnRead(OverlappedPipe* ov, void* buffer, intptr_t len) override;
    void OnWrite(OverlappedPipe* ov, intptr_t len, DWORD error) override {}

    // All of these require _mtx (they are called from the public entry points and from
    // the callbacks, which take it at entry).
    void StartRead();
    // Copies the frame + the current frame hook and posts both to the UI thread. Called
    // from OnRead (completion-port thread), so it never blocks.
    void PostFrameToUi(::pti::ipc::FrameHeader hdr, std::vector<::pti::u8> payload);
    void ResetFrame();
    // Marks the connection dead from a callback: it must not call Close(), because
    // ZwIocpPipeManager::DeletePipe() waits for the completion it is running in. Posts
    // the close hook to the UI thread.
    void ShutdownFromCallback(DWORD error);

    // One (recursive) lock for the pipe pointer and the read state machine: the callbacks
    // re-arm the next read while holding it.
    std::recursive_mutex        _mtx;
    ZwIocpPipe*                 _pipe = nullptr;   // owned by ZwIocpPipeManager

    enum class Phase { Header, Payload };
    Phase                   _phase = Phase::Header;
    ::pti::ipc::FrameHeader _hdr{};
    std::vector<::pti::u8>  _buf;    // header, or header + payload of the frame
    size_t                  _have = 0;   // valid bytes in _buf

    bool                     _closed = true;
    DWORD                    _closeReason = 0;

    std::atomic<bool>  _active{ false };
    std::atomic<DWORD> _error{ 0 };

    // Frame hook; installed before Open() and only replaced while closed.
    EventFn _onEvent;
    // Close hook; installed before Open().
    CloseFn _onClose;
};

} // namespace editor_app