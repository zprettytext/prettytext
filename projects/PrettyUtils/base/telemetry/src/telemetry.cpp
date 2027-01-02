#include "stdafx.h"
#include "telemetry.h"
#include "serializer.h"
#include "clock.h"

namespace telemetry {

// --- OS auto-detection ---

namespace {


std::string detect_os_name() { return "windows"; }

std::string detect_os_version() {
    // Use RtlGetVersion for accurate Windows version
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto RtlGetVersion = reinterpret_cast<RtlGetVersionFn>(
            GetProcAddress(ntdll, "RtlGetVersion"));
        if (RtlGetVersion) {
            RTL_OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (RtlGetVersion(&info) == 0) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%lu.%lu.%lu",
                              info.dwMajorVersion, info.dwMinorVersion,
                              info.dwBuildNumber);
                return std::string(buf);
            }
        }
    }
    return "unknown";
}

int detect_cpu_cores() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<int>(info.dwNumberOfProcessors);
}

unsigned long long detect_ram_gb() {
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        return mem.ullTotalPhys / (1024ULL * 1024 * 1024);
    }
    return 0;
}
} // namespace

// --- Telemetry singleton ---

Telemetry& Telemetry::instance() {
    static Telemetry inst;
    return inst;
}

void Telemetry::initialize(const TelemetryConfig& config) {
    auto& self = instance();
    self.config_ = config;
    if (self.config_.client_id.empty())
    {
        // The host normally passes a stable device id (the Windows MachineGuid);
        // fall back to a per-session UUID so telemetry still works without one.
        self.config_.client_id = base::GenerateGUID();
    }
    self.config_.client_version = CLIENT_VERSION;

    // Auto-detect OS info if not provided
    if (self.config_.os_name.empty()) {
        self.config_.os_name = detect_os_name();
    }
    if (self.config_.os_version.empty()) {
        self.config_.os_version = detect_os_version();
    }

    self.batch_ = TelemetryBatch{};
    self.batch_.batch_id = base::GenerateGUID();
    self.batch_.client_id = self.config_.client_id;
    self.batch_.client_version = self.config_.client_version;
    self.batch_.os_name = self.config_.os_name;
    self.batch_.os_version = self.config_.os_version;
    self.batch_.created_at = clock::iso8601_utc();

    self.session_ = Session();
    self.dropped_ = 0;
    self.initialized_ = true;
}

void Telemetry::shutdown() {
    auto& self = instance();
    if (!self.initialized_) return;
    self.initialized_ = false;
}

bool Telemetry::is_initialized() {
    return instance().initialized_;
}

void Telemetry::set_account_id(const std::string& account_id) {
    instance().account_id_ = account_id;
}

void Telemetry::record(EventCategory category, const std::string& name,
                       const std::map<std::string, std::string>& properties,
                       const std::map<std::string, double>& metrics) {
    auto& self = instance();
    if (!self.initialized_ || !self.config_.enabled) return;

    // Drop if batch is full
    if (self.batch_.events.size() >= self.config_.max_events_per_batch) {
        ++self.dropped_;
        return;
    }

    TelemetryEvent event;
    event.id = base::GenerateGUID();
    event.session_id = self.session_.id();
    event.timestamp = clock::iso8601_utc();
    event.category = category;
    event.name = name.substr(0, kMaxEventNameLength);

    // Copy and enforce limits on properties
    for (const auto& [key, value] : properties) {
        std::string safe_key = key.substr(0, kMaxPropKeyLength);
        std::string safe_val = value.substr(0, kMaxPropValueLength);
        event.properties[std::move(safe_key)] = std::move(safe_val);
    }
    event.metrics = metrics;

    self.session_.next_sequence();
    self.batch_.events.push_back(std::move(event));
}

// --- Convenience methods ---

void Telemetry::record_app_start(bool cold_start, double startup_ms) {
    record(EventCategory::AppLifecycle, "app_start",
           {{"cold_start", cold_start ? "true" : "false"}},
           {{"startup_time_ms", startup_ms}});
}

void Telemetry::record_app_stop(double session_duration_s, bool clean_exit) {
    record(EventCategory::AppLifecycle, "app_stop",
           {{"clean_exit", clean_exit ? "true" : "false"}},
           {{"session_duration_s", session_duration_s}});
}

void Telemetry::record_performance(const std::string& name, double value_ms,
                                   const std::map<std::string, std::string>& props) {
    record(EventCategory::Performance, name, props,
           {{"duration_ms", value_ms}});
}

void Telemetry::record_error(const std::string& error_type,
                             const std::string& message,
                             const std::map<std::string, std::string>& props) {
    auto merged = props;
    merged["error_type"] = error_type;
    merged["message"] = message;
    record(EventCategory::Error, "error", merged, {});
}

void Telemetry::record_system_info() {
    record(EventCategory::SystemEnvironment, "system_info",
           {
               {"cpu_cores", std::to_string(detect_cpu_cores())},
               {"ram_gb", std::to_string(detect_ram_gb())},
           },
           {});
}

// --- Batch lifecycle ---

std::string Telemetry::flush() {
    auto& self = instance();
    if (!self.initialized_) return "";

    // Throttle: skip if called within flush_interval_seconds
    if (self.config_.flush_interval_seconds > 0.0 && self.has_flushed_) {
        double elapsed = clock::seconds_since(self.last_flush_time_);
        if (elapsed < self.config_.flush_interval_seconds) {
            return "";
        }
    }

    // Save dropped info before serializing
    size_t dropped = self.dropped_;

    // Add dropped-count as metadata if any were dropped
    if (dropped > 0 && !self.batch_.events.empty()) {
        self.batch_.events.front().metrics["events_dropped_since_last_flush"] =
            static_cast<double>(dropped);
    }

    // Attribute the whole batch to the account signed in at flush time.
    self.batch_.account_id = self.account_id_;

    std::string json = serializer::serialize_batch(self.batch_);
    if (json.empty()) return "";

    // Start a new batch
    self.batch_ = TelemetryBatch{};
    self.batch_.batch_id = base::GenerateGUID();
    self.batch_.client_id = self.config_.client_id;
    self.batch_.client_version = self.config_.client_version;
    self.batch_.os_name = self.config_.os_name;
    self.batch_.os_version = self.config_.os_version;
    self.batch_.created_at = clock::iso8601_utc();
    self.batch_.account_id = self.account_id_;
    self.dropped_ = 0;
    self.last_flush_time_ = std::chrono::system_clock::now();
    self.has_flushed_ = true;

    return json;
}

void Telemetry::record_feature_usage(const std::string &feature_name,
    const std::map<std::string, std::string> &props)
{
    record(EventCategory::FeatureUsage, feature_name, props, {});
}


size_t Telemetry::pending_count() {
    return instance().batch_.events.size();
}

size_t Telemetry::dropped_count() {
    return instance().dropped_;
}

} // namespace telemetry
