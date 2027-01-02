#pragma once
#include "TauriBridge.h"

// Disk Cleanup webapp (independent page). The native side owns the category
// table, the root paths and the delete engines; the page only ever deals in
// category ids, so it can never point a deletion at a path of its own choosing.
namespace diskcleanup {

// Registers cleanup_categories, cleanup_scan(-_cancel) and the permanent
// cleanup_execute engine.
void RegisterDiskCleanupHandlers(TauriBridge& bridge);

}  // namespace diskcleanup
