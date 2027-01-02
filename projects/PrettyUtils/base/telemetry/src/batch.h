#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "event.h"

namespace telemetry {

/// A batch of telemetry events ready for upload.
struct TelemetryBatch {
    std::string batch_id;         ///< UUID v4
    std::string client_id;        ///< Installation-scoped UUID (stable across sessions)
    std::string client_version;   ///< e.g. "1.2.3"
    std::string os_name;          ///< "Windows" | "macOS"
    std::string os_version;       ///< "11.0.26200" | "14.5"
    std::string created_at;       ///< ISO 8601 UTC when the batch was created
    std::string account_id;       ///< Signed-in account at flush time; empty when logged out
    std::vector<TelemetryEvent> events;
};

/// Maximum events per batch. Events beyond this limit are dropped.
constexpr size_t kMaxEventsPerBatch = 500;

/// Maximum length for a property key.
constexpr size_t kMaxPropKeyLength = 64;

/// Maximum length for a property value.
constexpr size_t kMaxPropValueLength = 256;

/// Maximum length for an event name.
constexpr size_t kMaxEventNameLength = 128;

} // namespace telemetry
