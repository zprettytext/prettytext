#pragma once

#include <string>

#include "internal.h"

namespace syncdb::detail {

// Creates sync_state / sync / business tables and change-capture triggers (idempotent),
// and persists device_id.
bool ensureSchema(Db& db, const std::string& deviceId, std::string* err);

}  // namespace syncdb::detail
