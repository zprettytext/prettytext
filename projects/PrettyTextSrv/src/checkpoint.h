#pragma once
#include "common.h"
#include "usn.h"
namespace pti {
// A dirty checkpoint forces a full rebuild after interrupted batch application.
struct UsnMark {
    u64 magic = 0x32534e55535450ull;
    u64 generation = 0;
    u64 journalId = 0;
    i64 usn = 0;
    u32 serial = 0;
    u32 dirty = 0;
};
inline bool validUsnMark(const UsnMark& mark, u64 generation, u32 serial,
                         const usn::JournalData& journal) {
    return mark.magic == 0x32534e55535450ull && !mark.dirty &&
           mark.generation == generation && mark.serial == serial &&
           mark.journalId == journal.journalId && mark.usn >= journal.firstUsn &&
           mark.usn >= journal.lowestValidUsn && mark.usn <= journal.nextUsn;
}
}
