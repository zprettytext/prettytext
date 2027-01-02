#include "stdafx.h"
#include "clock.h"


namespace telemetry::clock {

namespace {

std::string format_iso8601(const std::chrono::system_clock::time_point& tp) {
    auto time_t_val = std::chrono::system_clock::to_time_t(tp);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  tp.time_since_epoch()) %
              1000;

    std::tm tm_utc{};
#ifdef _WIN32
    gmtime_s(&tm_utc, &time_t_val);
#else
    gmtime_r(&time_t_val, &tm_utc);
#endif

    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03lldZ",
                  tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
                  tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec,
                  static_cast<long long>(ms.count()));
    return std::string(buf);
}

} // namespace

std::string iso8601_utc() {
    return format_iso8601(std::chrono::system_clock::now());
}

std::string iso8601_at(const std::chrono::system_clock::time_point& point) {
    return format_iso8601(point);
}

double seconds_since(const std::chrono::system_clock::time_point& point) {
    auto now = std::chrono::system_clock::now();
    return std::chrono::duration<double>(now - point).count();
}

} // namespace telemetry::clock
