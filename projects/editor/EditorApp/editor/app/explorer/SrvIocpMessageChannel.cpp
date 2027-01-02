// ---------------------------------------------------------------------------
// SrvIocpMessageChannel.cpp
//
// Byte stream -> frames on the completion-port thread. Every read asks for exactly the
// number of bytes the current frame still needs, so a completion never delivers bytes
// of a second frame and the buffer is never compacted.
// ---------------------------------------------------------------------------
#include "stdafx.h"
#include "SrvIocpMessageChannel.h"

#include <cstring>

#include "PrettyUtils/base/io/ZwIocpPipeManager.h"

namespace editor_app {

using namespace prettytext_srv_ipc;

SrvIocpMessageChannel::~SrvIocpMessageChannel()
{
    Close();
}

bool SrvIocpMessageChannel::Open(const std::wstring& pipeName, DWORD* err)
{
    Close();                                  // drop a previous (possibly dead) connection
    if (err != nullptr) *err = 0;

    const std::wstring full = L"\\\\.\\pipe\\" + pipeName;
    DWORD openError = 0;
    ZwIocpPipe* pipe = ZwIocpPipeManager::Singleton().OpenClient(this, full, &openError);
    if (pipe == nullptr) {
        _error.store(openError != 0 ? openError : ERROR_OPEN_FAILED);
        if (err != nullptr) *err = _error.load();
        return false;
    }

    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        _pipe        = pipe;
        _closed      = false;
        _closeReason = 0;
        ResetFrame();
    }
    _error.store(0);
    _active.store(true);

    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        StartRead();
    }
    if (!_active.load()) {                    // the first read failed right away
        const DWORD e = _error.load();
        Close();
        if (err != nullptr) *err = e != 0 ? e : ERROR_BROKEN_PIPE;
        return false;
    }
    return true;
}

void SrvIocpMessageChannel::Close()
{
    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        _closed   = true;
        if (_closeReason == 0) _closeReason = ERROR_OPERATION_ABORTED;
        ResetFrame();
    }
    _active.store(false);

    ZwIocpPipe* pipe = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        pipe   = _pipe;
        _pipe  = nullptr;
    }
    if (pipe != nullptr) {
        // CancelIoEx + wait for the in-flight completion + CloseHandle + release the
        // overlapped buffers. Must not run under _mtx: the completion thread needs it to
        // deliver the aborted IO.
        ZwIocpPipeManager::Singleton().DeletePipe(pipe);
    }
}

void SrvIocpMessageChannel::SetEventHandler(EventFn fn)
{
    std::lock_guard<std::recursive_mutex> lk(_mtx);
    _onEvent = std::move(fn);
}

void SrvIocpMessageChannel::SetCloseHandler(CloseFn fn)
{
    std::lock_guard<std::recursive_mutex> lk(_mtx);
    _onClose = std::move(fn);
}

bool SrvIocpMessageChannel::Send(u16 type, u32 requestId, const void* payload, u32 len)
{
    std::lock_guard<std::recursive_mutex> lk(_mtx);
    if (_closed || _pipe == nullptr) return false;
    if (len != 0 && payload == nullptr) return false;

    const FrameHeader hdr{ kMagic, kProtoVer, type, requestId, len };
    std::vector<u8> frame(sizeof(hdr) + len);
    std::memcpy(frame.data(), &hdr, sizeof(hdr));
    if (len != 0) std::memcpy(frame.data() + sizeof(hdr), payload, len);
    return _pipe->WriteAsync(frame.data(), (int)frame.size());
}

// The posted task carries only the hook copy + the frame, never `this`: a channel that
// was closed (and possibly destroyed) while the task was queued is not touched. This is
// what makes the shutdown flow able to own a temporary channel without ever waiting.
void SrvIocpMessageChannel::PostFrameToUi(FrameHeader hdr, std::vector<u8> payload)
{
    EventFn fn;
    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        fn = _onEvent;
    }
    if (!fn) {
        // No consumer: nothing routes this channel's frames (the shutdown flow sets a
        // handler before Open). Nothing to deliver; the read loop already re-armed.
        return;
    }
    TaskManager::Singleton().PostUITask(
        [fn = std::move(fn), hdr = std::move(hdr), payload = std::move(payload)]() mutable {
            fn(hdr, payload);
        });
}

void SrvIocpMessageChannel::OnDisConnect(OverlappedPipe*, DWORD error)
{
    ShutdownFromCallback(error);
}

void SrvIocpMessageChannel::OnRead(OverlappedPipe*, void* buffer, intptr_t len)
{
    if (len <= 0) {
        ShutdownFromCallback(ERROR_BROKEN_PIPE);
        return;
    }

    std::lock_guard<std::recursive_mutex> lk(_mtx);
    if (_have + (size_t)len > _buf.size()) {   // defensive: reads are clamped to the gap
        _buf.resize(_have + (size_t)len);
    }
    std::memcpy(_buf.data() + _have, buffer, (size_t)len);
    _have += (size_t)len;

    for (;;) {
        if (_phase == Phase::Header) {
            if (_have < sizeof(FrameHeader)) {
                StartRead();
                return;
            }
            FrameHeader hdr{};
            std::memcpy(&hdr, _buf.data(), sizeof(hdr));
            if (hdr.magic != kMagic || hdr.version != kProtoVer || hdr.payloadLen > kMaxPayload) {
                ShutdownFromCallback(ERROR_INVALID_DATA);
                return;
            }
            _hdr = hdr;
            _buf.resize(sizeof(FrameHeader) + (size_t)_hdr.payloadLen);
            _phase = Phase::Payload;
            if (_hdr.payloadLen == 0) {
                PostFrameToUi(_hdr, std::vector<u8>());
                ResetFrame();
                StartRead();
                return;
            }
            continue;
        }

        if (_have < _buf.size()) {            // payload still incomplete (short read)
            StartRead();
            return;
        }
        const FrameHeader frame = _hdr;
        std::vector<u8> payload(_buf.begin() + sizeof(FrameHeader), _buf.end());
        PostFrameToUi(frame, std::move(payload));
        ResetFrame();
        StartRead();
        return;
    }
}

// ---------------------------------------------------------------------------
// Helpers (require _mtx)
// ---------------------------------------------------------------------------
void SrvIocpMessageChannel::StartRead()
{
    if (!_active.load() || _pipe == nullptr) return;
    const size_t need = _buf.size() - _have;
    if (need == 0) return;
    if (!_pipe->Read((int)need)) {
        const DWORD e = _pipe->LastError();
        ShutdownFromCallback(e != 0 ? e : ERROR_BROKEN_PIPE);
    }
}

void SrvIocpMessageChannel::ResetFrame()
{
    _phase = Phase::Header;
    _hdr   = FrameHeader{};
    _have  = 0;
    _buf.assign(sizeof(FrameHeader), 0);
}

void SrvIocpMessageChannel::ShutdownFromCallback(DWORD error)
{
    CloseFn closeFn;
    DWORD   reason = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(_mtx);
        if (_closed) return;                  // already reported
        _closed      = true;
        _closeReason = error != 0 ? error : ERROR_BROKEN_PIPE;
        reason       = _closeReason;
        _error.store(reason);
        closeFn = _onClose;
    }
    _active.store(false);
    if (closeFn) {
        // Same rule as PostFrameToUi: the task keeps only the hook copy + the reason, so
        // a closed (and maybe destroyed) channel is never dereferenced by the UI thread.
        TaskManager::Singleton().PostUITask([fn = std::move(closeFn), reason]() {
            fn(reason);
        });
    }
}

} // namespace editor_app