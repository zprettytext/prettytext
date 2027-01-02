#pragma once
// ---------------------------------------------------------------------------
// usn.h - NTFS USN change journal primitives (incremental updates)
//
// This file holds the pieces that are independent of how the journal is read: the
// kernel structures, the response parser and the synchronous query/read helpers used
// for the bounded startup/replay passes. The steady-state tail is read by usn_reader.h.
// ---------------------------------------------------------------------------
#include <string>
#include <vector>

#include "common.h"

namespace pti {
namespace usn {

// USN reason flags the indexer reacts to.
constexpr u32 REASON_DATA_OVERWRITE  = 0x00000001;
constexpr u32 REASON_DATA_EXTEND     = 0x00000002;
constexpr u32 REASON_DATA_TRUNCATE   = 0x00000004;
constexpr u32 REASON_HARD_LINK       = 0x00010000;
constexpr u32 REASON_BASIC_INFO      = 0x00008000;
constexpr u32 REASON_CLOSE           = 0x80000000;
constexpr u32 REASON_FILE_CREATE     = 0x00000100;
constexpr u32 REASON_FILE_DELETE     = 0x00000200;
// A rename produces two records: RENAME_OLD_NAME carries the entry that goes away, RENAME_NEW_NAME
// the one that appears. Both are needed to version exactly that directory entry (a file with hard
// links has several); the new name alone cannot tell which link moved.
constexpr u32 REASON_RENAME_OLD_NAME = 0x00001000;
constexpr u32 REASON_RENAME_NEW_NAME = 0x00002000;

// The reasons the indexer acts on. Reading with this mask keeps the kernel from streaming
// every write/close of a busy volume through the buffer (file sizes are not carried by USN
// records anyway). Downstream filtering still decides the final fate of a record.
constexpr u32 kIndexReasons = REASON_FILE_CREATE | REASON_FILE_DELETE | REASON_RENAME_OLD_NAME |
                              REASON_RENAME_NEW_NAME | REASON_DATA_OVERWRITE | REASON_DATA_EXTEND |
                              REASON_DATA_TRUNCATE | REASON_BASIC_INFO | REASON_HARD_LINK |
                              REASON_CLOSE;

struct JournalData {
    u64 journalId = 0;
    i64 firstUsn  = 0;
    i64 lowestValidUsn = 0;
    i64 nextUsn   = 0;
};

#pragma pack(push, 1)
// FSCTL_QUERY_USN_JOURNAL output (USN_JOURNAL_DATA_V0).
struct RawJournalData {
    u64 usnJournalId;
    i64 firstUsn;
    i64 nextUsn;
    i64 lowestValidUsn;
    i64 maxUsn;
    u64 maximumSize;
    u64 allocationDelta;
};

// FSCTL_READ_USN_JOURNAL input (READ_USN_JOURNAL_DATA_V0).
struct ReadRequest {
    i64 startUsn;
    u32 reasonMask;
    u32 returnOnlyOnClose;
    u64 timeout;
    u64 bytesToWaitFor;
    u64 usnJournalId;
};

// USN_RECORD_V2. V3/V4 share the {recordLength, majorVersion, minorVersion} prefix only;
// the reader indexes V2 (64-bit file reference) and skips the others by record length.
struct UsnRecordV2 {
    u32 recordLength;
    u16 majorVersion;
    u16 minorVersion;
    u64 fileReferenceNumber;
    u64 parentFileReferenceNumber;
    i64 usn;
    i64 timeStamp;
    u32 reason;
    u32 sourceInfo;
    u32 securityId;
    u32 fileAttributes;
    u16 fileNameLength;   // bytes
    u16 fileNameOffset;   // bytes from record start
};
#pragma pack(pop)

struct Change {
    // Full NTFS file references include the sequence number.
    u64         frn = 0;
    u64         parentFrn = 0;
    i64         usn = 0;
    u32         reason = 0;
    u32         attrs = 0;
    std::string name;      // UTF-8
    // mmf mode: the RecId this event produced and the one it superseded (both
    // INVALID when the service is not using a generation file).
    u32         recId     = 0xFFFFFFFFu;
    u32         prevRecId = 0xFFFFFFFFu;
};

// Opens a volume for journal IO. FILE_FLAG_OVERLAPPED because every request needs its own
// OVERLAPPED: the reader waits on its event, the replay passes wait for completion.
inline HANDLE openVolume(const std::wstring& device) {
    return ::CreateFileW(device.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
}

// Parses one FSCTL_READ_USN_JOURNAL response buffer (first 8 bytes = continuation USN).
// Records of a version this reader does not understand (V3/V4 use a 128-bit file reference)
// are skipped by their record length and counted in `skippedUnknown` when it is not null.
bool parseJournalBuffer(const u8* data, size_t bytes, std::vector<Change>& out, i64& nextUsn,
                        std::string& err, u64* skippedUnknown = nullptr);

// FSCTL_QUERY_USN_JOURNAL
bool queryJournal(HANDLE volume, JournalData& out, std::string& err);

// FSCTL_READ_USN_JOURNAL - reads all records from `startUsn`.
// `reasonMask` lets the file system drop records whose reasons do not intersect it (the
// indexer only cares about creates, deletes and rename-new-name), which keeps a busy
// volume from streaming write/close noise.
// nextUsnOut receives the journal's continuation USN (may be null).
bool readJournal(HANDLE volume, const JournalData& jd, i64 startUsn,
                 std::vector<Change>& out, i64* nextUsnOut, std::string& err,
                 u32 reasonMask = 0xFFFFFFFFu);

} // namespace usn
} // namespace pti
