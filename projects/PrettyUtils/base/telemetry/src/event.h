#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace telemetry {

/// Category of a telemetry event. Stable wire format (uint8_t backing).
enum class EventCategory : uint8_t {
    AppLifecycle      = 0,
    Performance       = 1,
    Error             = 2,
    SystemEnvironment = 3,
    FeatureUsage      = 4
};

/// Returns the wire-format string for a category (lowercase snake_case).
const char* category_to_string(EventCategory category);

/// Parses a wire-format string back to a category. Returns true on success.
bool category_from_string(const char* str, EventCategory& out);

/// A single telemetry event.
struct TelemetryEvent {
    std::string id;             ///< UUID v4, generated at construction
    std::string session_id;     ///< From the active session
    std::string timestamp;      ///< ISO 8601 UTC, set at construction
    EventCategory category;
    std::string name;           ///< e.g. "app_start", "crash", "perf_startup"

    /// Arbitrary string metadata. Keys ≤ 64 chars, values ≤ 256 chars.
    std::map<std::string, std::string> properties;

    /// Numeric measurements.
    std::map<std::string, double> metrics;
};

} // namespace telemetry
