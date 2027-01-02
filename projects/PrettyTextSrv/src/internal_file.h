#pragma once
#include "common.h"
#include "usn.h"
#include <vector>
namespace pti {
// Identity of a file the service owns (its own index, log and marker files).
//
// `frn` is the complete 64-bit file reference: NTFS stores the sequence number in the high 16
// bits and the MFT record number below, and GetFileInformationByHandle() reports exactly that
// value (verified with `fsutil file queryfileid`). A USN record carries the same 64-bit
// reference, so both sides are compared unmasked.
struct InternalFileId { u32 serial; u64 frn; };
inline bool isInternalFile(u32 serial, u64 frn, const std::vector<InternalFileId>& ids) {
    for (const auto& id : ids) if (id.serial == serial && id.frn == frn) return true;
    return false;
}
}
