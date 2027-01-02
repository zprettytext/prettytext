#pragma once
// ---------------------------------------------------------------------------
// mmf_format.h - layout of one index generation (EVCM1).
//
// The layout is defined by this header (see docs/explorer-code-guide.md).
//   [0, 4096)          Header (192 B; the rest of the page stays reserved)
//   [4096, ...)        Record[recordsCapacity] x 44 B   (append only)
//   [namesOffset, ...) names[namesCapacity]             (append only)
//
// One writer (the service), many readers (GUI, python test client). Readers only
// consult header.count / committedLength and need no lock.
// ---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>

namespace pti {
namespace mmf {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i64 = int64_t;
using RecId = u32;

constexpr RecId INVALID_REC = 0xFFFFFFFFu;

constexpr char kMagic[8]  = { 'E', 'V', 'C', 'M', '1', '\0', '\0', '\0' };
constexpr u32  kVersion   = 3;
constexpr u32  kRecordsOffset = 4096;
constexpr u64  kPageSize  = 4096;

constexpr u16 ATTR_TOMBSTONE = 0x8000u;

constexpr unsigned kMtimeShift = 10;                 // FILETIME >> 10 => 102.4 us

#pragma pack(push, 1)
struct Header {
    char magic[8];          //   0  "EVCM1"
    u32  version;           //   8  kVersion (3)
    u32  layoutHash;        //  12  see layoutHash()
    u64  generation;        //  16  bumped for every new generation file
    u64  count;             //  24  published record count (only visibility gate)
    u64  arenaSize;         //  32  published name bytes
    u64  epoch;             //  40  batch sequence (even = idle, odd = writing)
    u64  recordsCapacity;   //  48
    u64  namesCapacity;     //  56
    u32  recordsOffset;     //  64  4096
    u32  namesOffset;       //  68  align4096(4096 + recordsCapacity*44)
    u32  flags;             //  72
    u32  crc32;             //  76  computed when the generation is sealed
    u32  serial;            //  80  NTFS volume serial
    u32  reserved0;         //  84
    u32  labelLen;          //  88
    char label[36];         //  92  "C:"
    u64  updateVersion;     // 128  +1 per published batch (0 after a remap)
    u64  committedLength;   // 136  namesOffset + arenaSize (readers must not pass it)
    u64  mappedLength;      // 144  file size = namesOffset + namesCapacity
    char reserved1[40];     // 152
};

struct Record {
    u64  frn;               //   0
    u64  parentFrn;         //   8
    u8   mtime[6];          //  16  FILETIME >> 10
    u16  nameLen;           //  22
    RecId parent;           //  24  parent RecId (may be an old version: follow nextVersion)
    u32  nameOff;           //  28  offset relative to namesOffset
    u8   size[6];           //  32
    u16  attrs;             //  38  bit15 = tombstone
    RecId nextVersion;      //  40  0 = current version
};
#pragma pack(pop)

static_assert(sizeof(Header) == 192, "Header must be 192 bytes");
static_assert(sizeof(Record) == 44, "Record must be 44 bytes");
static_assert(offsetof(Record, nextVersion) == 40, "nextVersion must sit at 40");

// C++ and the python checker must compute the same value (spec 2.1).
inline u32 layoutHash() {
    static const char* kText =
        "EVCM1|hdr=192|rec=44|ro=4096|count@24|arena@32|gen@16|epoch@40"
        "|upd@128|committed@136|mapped@144"
        "|frn:0,parentFrn:8,mtime:16,nameLen:22,parent:24,nameOff:28,size:32,attrs:38,nextVersion:40";
    u32 h = 2166136261u;                       // FNV-1a 32
    for (const char* p = kText; *p; ++p) {
        h ^= (u8)*p;
        h *= 16777619u;
    }
    return h;
}

inline u64 alignUp(u64 v, u64 a) { return (v + a - 1) / a * a; }

inline u64 namesOffsetFor(u64 recordsCapacity) {
    return alignUp(kRecordsOffset + recordsCapacity * sizeof(Record), kPageSize);
}

inline u64 recSize(const Record& r) {
    u64 v = 0;
    for (int i = 0; i < 6; ++i) v |= (u64)r.size[i] << (8 * i);
    return v;
}
inline void setRecSize(Record& r, u64 v) {
    for (int i = 0; i < 6; ++i) r.size[i] = (u8)(v >> (8 * i));
}
inline u64 recMtime(const Record& r) {
    u64 v = 0;
    for (int i = 0; i < 6; ++i) v |= (u64)r.mtime[i] << (8 * i);
    return v << kMtimeShift;
}
inline void setRecMtime(Record& r, u64 filetime) {
    const u64 v = filetime >> kMtimeShift;
    for (int i = 0; i < 6; ++i) r.mtime[i] = (u8)(v >> (8 * i));
}

inline bool tombstoned(const Record& r) { return (r.attrs & ATTR_TOMBSTONE) != 0; }

} // namespace mmf
} // namespace pti
