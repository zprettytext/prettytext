#pragma once
#include "common.h"
#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace pti {
// Read a logical stream spanning non-contiguous physical runs.
template<class Read> bool readNtfsStream(const std::vector<std::pair<u64,u64>>& runs,
                                        u64 cluster, u64 offset, u8* dest, size_t size,
                                        Read&& read) {
    if (!cluster || (!dest && size)) return false;
    u64 start = 0;
    for (const auto& run : runs) {
        if (run.second > std::numeric_limits<u64>::max() / cluster ||
            run.first > std::numeric_limits<u64>::max() / cluster) return false;
        const u64 length = run.second * cluster;
        if (length > std::numeric_limits<u64>::max() - start) return false;
        if (offset >= start && offset - start < length && size) {
            const u64 inRun = offset - start;
            const size_t chunk = (size_t)std::min<u64>(size, length - inRun);
            const u64 physical = run.first * cluster;
            if (inRun > std::numeric_limits<u64>::max() - physical ||
                !read(physical + inRun, dest, chunk)) return false;
            dest += chunk; size -= chunk;
            if (chunk > std::numeric_limits<u64>::max() - offset) return false;
            offset += chunk;
        }
        start += length;
        if (!size) return true;
    }
    return size == 0;
}
}
