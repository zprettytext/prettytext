#pragma once
namespace telemetry {

struct TelemetryConfig {
    /// Stable per-installation UUID. Generated once, persisted by the host app.
    /// Required.
    std::string client_id;

    /// Application version, e.g. "1.2.3"
    /// Required.
    std::string client_version;

    /// OS name. Auto-detected if left empty ("Windows", "macOS").
    std::string os_name;

    /// OS version. Auto-detected if left empty ("11.0.26200", "14.5").
    std::string os_version;

    /// Maximum events per batch before new events are dropped.
    /// Default: 500.
    size_t max_events_per_batch = 500;

    /// Minimum interval in seconds between flush() calls actually producing
    /// output. Calls within the interval return an empty string.
    /// Default: 60.0 (flush every 60 seconds).
    double flush_interval_seconds = 60.0;

    /// Global kill-switch. When false, all record() calls are no-ops.
    /// Default: true.
    bool enabled = true;
};

} // namespace telemetry
