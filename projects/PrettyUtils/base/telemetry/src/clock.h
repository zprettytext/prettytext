#pragma once

#include <chrono>
#include <string>

namespace telemetry::clock {

/// Current time as ISO 8601 UTC string (e.g. "2026-08-09T14:30:00.123Z").
std::string iso8601_utc();

/// Convert a time_point to an ISO 8601 UTC string.
std::string iso8601_at(const std::chrono::system_clock::time_point& point);

/// Seconds elapsed since the given time_point.
double seconds_since(const std::chrono::system_clock::time_point& point);

} // namespace telemetry::clock
