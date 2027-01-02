#include "stdafx.h"
#include "session.h"
#include "clock.h"


namespace telemetry {

Session::Session()
    : session_id_(base::GenerateGUID())
    , started_at_(std::chrono::system_clock::now())
    , seq_(0) {}

std::string Session::started_at_iso() const {
    return clock::iso8601_at(started_at_);
}

double Session::elapsed_seconds() const {
    return clock::seconds_since(started_at_);
}

} // namespace telemetry
