#include "stdafx.h"
#include "event.h"


namespace telemetry {

const char* category_to_string(EventCategory category) {
    switch (category) {
    case EventCategory::AppLifecycle:      return "app_lifecycle";
    case EventCategory::Performance:       return "performance";
    case EventCategory::Error:             return "error";
    case EventCategory::SystemEnvironment: return "system_environment";
    case EventCategory::FeatureUsage:      return "feature_usage";
    }
    return "unknown";
}

bool category_from_string(const char* str, EventCategory& out) {
    if (std::strcmp(str, "app_lifecycle") == 0) {
        out = EventCategory::AppLifecycle;
        return true;
    }
    if (std::strcmp(str, "performance") == 0) {
        out = EventCategory::Performance;
        return true;
    }
    if (std::strcmp(str, "error") == 0) {
        out = EventCategory::Error;
        return true;
    }
    if (std::strcmp(str, "system_environment") == 0) {
        out = EventCategory::SystemEnvironment;
        return true;
    }
    if (std::strcmp(str, "feature_usage") == 0) {
        out = EventCategory::FeatureUsage;
        return true;
    }
    return false;
}

} // namespace telemetry
