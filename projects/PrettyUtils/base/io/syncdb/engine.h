#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "internal.h"

namespace syncdb::detail {

struct AppliedStats {
  int applied = 0;
  int conflicts = 0;
  int echoed = 0;  // applied changes this client wrote itself
};

// Applies a remote batch in one transaction and advances the cursor to newCursor.
// If an entity has a local pending change and the remote version is newer, it is marked
// as conflict and the local data is preserved.
bool applyRemoteBatch(Db& db, const std::vector<nlohmann::json>& changes, int64_t newCursor,
                      AppliedStats* out, std::string* err);

// Adopts a server snapshot in one transaction (triggers suppressed), so a store
// with no history does not have to replay the whole change log.
bool applySnapshot(Db& db, const std::string& table, const std::vector<nlohmann::json>& rows,
                   int* applied, std::string* err);

// Local pending changes; multiple edits of the same entity are merged into one
// (latest snapshot + smallest base_version).
struct PendingGroup {
  std::string entity_table;
  std::string entity_id;
  std::string client_change_id;  // latest
  int64_t base_version = 0;      // smallest in the group
  std::string op;                // from the latest change
  bool has_data = false;
  std::string data_json;         // latest snapshot (absent for delete)
  int64_t client_ts = 0;
  std::vector<int64_t> local_ids;
};

bool buildPendingGroups(Db& db, int maxGroups, std::vector<PendingGroup>& out, std::string* err);

// Persists push outcome. Accepted updates the local version and marks acked.
// Rejected goes through the same conflict policy as a pull-time conflict:
// retryable ones are rebased and requeued, the rest are parked as a record.
bool applyPushOutcome(Db& db, const PendingGroup& g, bool accepted, int64_t newVersion,
                      int64_t serverSeq, const nlohmann::json& serverData,
                      const std::string& reason, std::string* err);

}  // namespace syncdb::detail
