#pragma once

// The editor's line-text pool.
//
// This used to be a byte-for-byte copy of PrettyUtils' ZwEditMemPool (with its
// own size classes / p_free_mem_item / _getExtraLen / ... and its own
// ZWEDITMEMPOOL_DEBUG). Keeping two copies meant two block layouts and a macro
// defined in two headers, so the pool now reuses the single implementation;
// change it (and the debug guards) in one place.
#include "PrettyUtils/base/memory/ZwEditMemPool.h"

namespace editor_model {
using TextMemPool = ZwEditMemPool<4>;
}
