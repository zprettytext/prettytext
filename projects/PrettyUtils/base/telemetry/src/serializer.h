#pragma once

#include "batch.h"

namespace telemetry::serializer {
std::string serialize_batch(const TelemetryBatch& batch);
std::string serialize_event(const TelemetryEvent& event);

} // namespace telemetry::serializer
