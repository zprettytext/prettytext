#pragma once
#include <chrono>
#include "PrettyUtils\base\telemetry\src\batch.h"
#include "PrettyUtils\base\telemetry\src\config.h"
#include "PrettyUtils\base\telemetry\src\event.h"
#include "PrettyUtils\base\telemetry\src\session.h"

namespace telemetry {

/// Lightweight telemetry SDK.
///
/// All-static public API. No networking, no threading — the host application
/// owns the upload. Usage:
///
///   Telemetry::initialize(config);
///   Telemetry::record_app_start(true, 1420.0);
///   // ... app runs ...
///   std::string json = Telemetry::flush();
///   // POST json to the telemetry server
///   Telemetry::record_app_stop(3600.0, true);
///   std::string final_json = Telemetry::flush();
///   Telemetry::shutdown();
///
class PRETTYTEXT_CLASS Telemetry {
public:
    // --- Lifecycle ---

    /// Initialize the SDK. Must be called once at app startup, before any
    /// record() calls. The config's client_id and client_version are required.
    static void initialize(const TelemetryConfig& config);

    /// Shut down the SDK. Records an app_stop event if flush() has been called
    /// at least once. Call at application exit.
    static void shutdown();

    /// Whether the SDK has been initialized.
    static bool is_initialized();

    // --- Event recording ---

    /// Record a generic telemetry event.
    static void record(EventCategory category, const std::string& name,
                       const std::map<std::string, std::string>& properties = {},
                       const std::map<std::string, double>& metrics = {});

    /// Convenience: record an app_start event.
    static void record_app_start(bool cold_start, double startup_ms);

    /// Convenience: record an app_stop event.
    static void record_app_stop(double session_duration_s, bool clean_exit);

    /// Convenience: record a performance metric.
    static void record_performance(const std::string& name, double value_ms,
                                   const std::map<std::string, std::string>& props = {});

    /// Convenience: record an error event. stack_hash should be a hash of the
    /// stack trace — never send raw stack traces or file paths.
    static void record_error(const std::string& error_type,
                             const std::string& message,
                             const std::map<std::string, std::string>& props = {});

    /// Convenience: record system environment info.
    /// Automatically fills os_name, os_version, cpu_cores, ram_gb, etc.
    static void record_system_info();

    /// Convenience: record a feature usage event.
    /// Use this when a user interacts with a specific feature in the app.
    static void record_feature_usage(const std::string &feature_name,
        const std::map<std::string, std::string> &props = {});

    // --- Batch lifecycle ---

    /// Sets the account attributed to the next flush. The SDK does not read
    /// the session itself; the host calls this before flush().
    static void set_account_id(const std::string& account_id);

    /// Serialize the current batch to JSON and start a fresh one.
    /// Returns an empty string if the batch is empty.
    /// The host app calls this periodically (e.g. every 60s or on background).
    static std::string flush();

    /// Number of events accumulated in the current batch.
    static size_t pending_count();

    /// Number of events dropped due to batch being full (since last flush).
    static size_t dropped_count();

private:
    Telemetry() = default;
    static Telemetry& instance();

    TelemetryConfig config_;
    TelemetryBatch batch_;
    std::string account_id_;
    Session session_;
    bool initialized_ = false;
    bool has_flushed_ = false;
    std::chrono::system_clock::time_point last_flush_time_;
    size_t dropped_ = 0;
};

} // namespace telemetry
