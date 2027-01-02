#pragma once
#include <cstdint>
#include <string>
#include <nlohmann/json.hpp>
#include "TauriBridge.h"

// Windows Task Manager style process sampling for the PrettyText webview.
// Stateful: keeps per-pid baselines (create-time validated) so CPU% and disk
// B/s are computed as deltas between successive snapshot calls.
namespace taskmgr {

// Full machine + per-process snapshot. First call establishes baselines and
// returns zeros for rates. Mutates internal state; thread-safe internally.
json BuildSnapshot();

// One-shot detail for a single pid (exe path, command line, user, ...).
json BuildProcessDetail(uint32_t pid);

// Small PNG (32x32) exe icon for a single pid, as a "data:image/png;base64,..."
// data URL. { "icon": "" } when no icon is available.
json BuildProcessIcon(uint32_t pid);

// Terminate a single process. Structured result.
json EndTask(uint32_t pid);

// Terminate pid + all descendants, children first; falls back to taskkill /T.
json KillTree(uint32_t pid);

// Reveal the process executable in Explorer (/select). If exePathUtf8 is empty,
// it is resolved from pid.
json OpenFileLocation(uint32_t pid, const std::string& exePathUtf8);

// Register the six async task_manager_* commands on a TauriBridge.
// Each is dispatched to the worker thread and replies on the UI thread.
void RegisterTaskManagerHandlers(TauriBridge& bridge);

}  // namespace taskmgr
