#pragma once
// ---------------------------------------------------------------------------
// PrettyTextSrvProtocol.h - client view of the wire protocol.
//
// The wire format itself is defined ONCE, in PrettyTextSrv/src/ipc/protocol.h. This
// header only re-exports it under the client's namespace and adds the two request
// builders the GUI needs. Never define a message layout here: that is exactly how
// the two sides drifted apart before (kProtoVer mismatch, a mis-escaped
// "\\.\pipe\" path, a missing SUBSCRIBE payload field).
//
// Frame: 16-byte header + payload, little-endian.
// Strings: uint32 length + bytes (UTF-8 for text, UTF-16LE for paths).
// ---------------------------------------------------------------------------
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../../../../../PrettyTextSrv/src/ipc/protocol.h"

namespace editor_app {
namespace prettytext_srv_ipc {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i64 = int64_t;

// kMagic / kProtoVer / kMaxPayload, MsgType + MSG_*, ServerState, FrameHeader,
// Writer/Reader, every payload codec (including UsnBatch) and the frame I/O.
using namespace ::pti::ipc;

// SUBSCRIBE payload: one entry per volume whose position the GUI already has.
struct SubscribeVolume {
    u32 index = 0;
    u64 journalId = 0;
    i64 lastUsn = 0;
};

inline std::vector<u8> EncodeSubscribe(const std::vector<SubscribeVolume>& vols) {
    ::pti::ipc::SubscribeReq q;
    q.volumes.reserve(vols.size());
    for (const auto& v : vols) {
        ::pti::ipc::SubVolume sv;
        sv.index     = v.index;
        sv.journalId = v.journalId;
        sv.lastUsn   = v.lastUsn;
        q.volumes.push_back(sv);
    }
    return ::pti::ipc::encodeSubscribe(q);
}

// [u32 resyncMask]: bit N set = reload the database for volume N.
inline u32 DecodeSubscribeAck(const u8* d, size_t n) {
    return ::pti::ipc::decodeSubscribeAck(d, n);
}

inline UsnBatch DecodeUsnBatch(const u8* d, size_t n) {
    return ::pti::ipc::decodeUsnBatch(d, n);
}

// PascalCase aliases so the existing call sites stay readable.
inline bool WriteAll(HANDLE h, const void* data, size_t n) {
    return ::pti::ipc::writeAll(h, data, n);
}
inline bool ReadAll(HANDLE h, void* data, size_t n) {
    return ::pti::ipc::readAll(h, data, n);
}
inline bool WriteFrame(HANDLE h, u16 type, u32 requestId, const void* payload, u32 len) {
    return ::pti::ipc::writeFrame(h, type, requestId, payload, len);
}
inline bool ReadFrame(HANDLE h, FrameHeader& hdr, std::vector<u8>& payload) {
    return ::pti::ipc::readFrame(h, hdr, payload);
}

} // namespace prettytext_srv_ipc
} // namespace editor_app
