#pragma once
#include "TauriBridge.h"

// Calendar webapp (independent page): event CRUD over the shared RemoteSyncDb
// store. Events are stored as root nodes of the sync `calendars` table, so the
// same local rows can later join the multi-device sync with no schema change.
//
// Local CRUD is synchronous (a few statements against the local sqlite file).
// Only `calendar_sync_now` runs on a worker thread, because it performs
// blocking HTTP against the sync server.
namespace calendar {

void RegisterCalendarHandlers(TauriBridge& bridge);

}  // namespace calendar
