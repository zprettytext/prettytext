#pragma once
#include "PrettyUtils/PrettyUtilsDefine.h"
#include <stddef.h>

// Process-wide small-object pool for UI objects (cycfi::elements::element,
// facebook::yoga::Node, ...).
//
// The implementation lives in PrettyUtils so that every module shares one pool.
// This matters because yogacore is a *static* library: if each module carried
// its own pool instance, a node allocated in one module and freed in another
// would corrupt the free list. Routing through this DLL keeps a single pool and
// a single block layout.
//
// The returned memory is 16-byte aligned (alignof for x64 operator new), and is
// never returned to the OS; freed blocks are reused. Not thread-safe: UI
// objects are created and destroyed on the UI thread only.
PRETTYTEXT_API void* ZwUiObjectPoolMalloc(size_t size);
PRETTYTEXT_API void  ZwUiObjectPoolFree(void* p);
