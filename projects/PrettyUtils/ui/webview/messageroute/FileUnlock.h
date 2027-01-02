#pragma once
#include "TauriBridge.h"

// File Unlock webapp (independent page): dropped files are scanned for the
// processes that hold them open, using the bundled filelocksmith library.  The
// scan walks the system handle table, so it runs on the worker thread.
namespace fileunlock {

// Registers file_unlock_scan / file_unlock_kill / file_unlock_privilege.
void RegisterFileUnlockHandlers(TauriBridge& bridge);

}  // namespace fileunlock
