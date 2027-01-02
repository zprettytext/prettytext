#pragma once
// ---------------------------------------------------------------------------
// PiPluginProtocol.h - wire protocol between PrettyText and pi plugins.
//
// Pi plugins connect to the PrettyText named pipe (opened once in AppImpl::Init)
// and push status/output messages. Every message carries the WT_SESSION of the
// terminal it belongs to, so PrettyText can route it to the right CmdApp.
//
// Wire layout (little-endian, same discipline as PrettyTextSrvProtocol):
//   [u32 magic] [u16 version] [u16 type] [u32 requestId]
//   [u16 session_len] [u32 payload_len]
//   [wchar_t session[session_len/2]] [u8 payload[payload_len]]
//
// magic   = 0x50495049 ("PIPI")
// version = 1
// type    = MSG_STATUS(1) / MSG_OUTPUT(2) / MSG_STATE(3)
// ---------------------------------------------------------------------------

namespace pi_plugin {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;

constexpr u32 kMagic   = 0x50495049u;   // "PIPI"
constexpr u16 kVersion = 1;

enum MessageType : u16 {
    MSG_STATUS = 1,   // status line for the terminal
    MSG_OUTPUT = 2,   // raw terminal output to inject
    MSG_STATE  = 3,   // payload = u32 PiState; reserved, no longer consumed
};

// Tab badge states. Agent status now comes from OSC 7501; these values remain
// for the pipe protocol and future producers.
enum PiState : u32 {
    PiState_None     = 0,   // no indicator: the tab keeps its close button
    PiState_Input    = 1,   // waiting for the user; a finished turn lands here
    PiState_Working  = 2,   // the model is busy
    PiState_ToolCall = 3,   // a tool is executing
    // 4..6 were used by older plugins and are rendered as PiState_Input.
    PiState_Blocked  = 7,   // waiting for an approval / answer (OSC 7501 "blocked")
    PiState_Done     = 8,   // the last turn finished (OSC 7501 "done")
    PiState_Error    = 9,   // the last turn failed (OSC 7501 "error")
};

// Decodes a MSG_STATE payload (little-endian u32); 0 when the payload is short.
inline u32 DecodeState(const void* payload, u32 len) {
    if (payload == nullptr || len < sizeof(u32)) return 0;
    u32 state = 0;
    memcpy(&state, payload, sizeof(state));
    return state;
}

#pragma pack(push, 1)
struct MsgHeader {
    u32 magic;
    u16 version;
    u16 type;
    u32 request_id;
    u16 session_len;     // byte length of the session identifier that follows
    u32 payload_len;     // byte length of the utf-8 payload
};
#pragma pack(pop)

// Encodes one frame: header + session (UTF-16LE) + payload (UTF-8).
inline std::vector<u8> EncodeFrame(u16 type, u32 requestId,
                                   const std::wstring& session,
                                   const void* payload, u32 payloadLen) {
    const u32 sessionBytes = static_cast<u32>(session.size() * sizeof(wchar_t));
    MsgHeader hdr{};
    hdr.magic       = kMagic;
    hdr.version     = kVersion;
    hdr.type        = type;
    hdr.request_id  = requestId;
    hdr.session_len = static_cast<u16>(sessionBytes);
    hdr.payload_len = payloadLen;

    std::vector<u8> frame(sizeof(hdr) + sessionBytes + payloadLen);
    u8* p = frame.data();
    memcpy(p, &hdr, sizeof(hdr));        p += sizeof(hdr);
    if (sessionBytes) {
        memcpy(p, session.data(), sessionBytes); p += sessionBytes;
    }
    if (payloadLen) {
        memcpy(p, payload, payloadLen);
    }
    return frame;
}

}  // namespace pi_plugin