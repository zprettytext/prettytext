#include "stdafx.h"
#include "FileUnlock.h"

#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/filelocksmith/filelocksmith.hpp"

#include <string>
#include <vector>

namespace fileunlock {
namespace {

json ProcessLockToJson(const filelocksmith::ProcessLock& lock) {
  json item = json::object();
  item["pid"] = lock.pid;
  item["name"] = w2utf(lock.name);
  item["user"] = w2utf(lock.user);

  json files = json::array();
  for (const auto& file : lock.files) files.push_back(w2utf(file));
  item["files"] = files;
  return item;
}

// Dispatch `job` to the worker thread and reply on the UI thread.  Mirrors the
// helper of the same name in ProcessSampler.cpp.
void RunInWorkerAndReply(const JsCallInfo& callInfo,
                         const std::function<json()>& job) {
  TaskManager::Singleton().PostWorkerTask([callInfo, job]() {
    json res;
    try {
      res = job();
    } catch (const std::exception& e) {
      JsCallParser::InvokeTauriErrorCallback(
          callInfo, std::string("file unlock error: ") + e.what());
      return;
    } catch (...) {
      JsCallParser::InvokeTauriErrorCallback(callInfo, "file unlock error");
      return;
    }
    TaskManager::Singleton().PostUITask([callInfo, res]() {
      JsCallParser::InvokeTauriCallback(callInfo, res);
    });
  });
}

// Accepts either `paths` (array) or `path` (single string); returns false when
// neither carries a usable path.
bool ParsePaths(const json& payload, std::vector<std::wstring>& paths) {
  if (!payload.is_object()) return false;

  auto pathsIt = payload.find("paths");
  if (pathsIt != payload.end() && pathsIt->is_array()) {
    for (const auto& item : *pathsIt) {
      if (item.is_string()) paths.push_back(utf2w(item.get<std::string>()));
    }
  } else {
    auto pathIt = payload.find("path");
    if (pathIt != payload.end() && pathIt->is_string()) {
      paths.push_back(utf2w(pathIt->get<std::string>()));
    }
  }
  return !paths.empty();
}

}  // namespace

void RegisterFileUnlockHandlers(TauriBridge& bridge) {
  // Scan the dropped file(s) for the processes holding them open.  The handle
  // walk touches every process, so it must not run on the UI thread.
  bridge.RegisterAsyncHandler("file_unlock_scan", [](const JsCallInfo& ci) {
    std::vector<std::wstring> paths;
    const bool hasPaths = ParsePaths(ci.paras, paths);

    RunInWorkerAndReply(ci, [paths, hasPaths]() {
      json res = json::object();
      if (!hasPaths) {
        res["ok"] = false;
        res["error"] = "missing path";
        res["processes"] = json::array();
        return res;
      }

      // Best effort: without it the scan misses processes owned by other users.
      filelocksmith::enable_debug_privilege();
      const bool elevated = filelocksmith::is_process_elevated();

      const auto locks = filelocksmith::find_locking_processes(paths);
      json processes = json::array();
      for (const auto& lock : locks) processes.push_back(ProcessLockToJson(lock));

      res["ok"] = true;
      res["elevated"] = elevated;
      res["processes"] = processes;
      return res;
    });
  });

  // Terminate a single process to release the file lock.
  bridge.RegisterAsyncHandler("file_unlock_kill", [](const JsCallInfo& ci) {
    const uint32_t pid = ci.paras.value("pid", static_cast<uint32_t>(0));
    RunInWorkerAndReply(ci, [pid]() {
      json res = json::object();
      res["pid"] = pid;
      if (pid == 0) {
        res["ok"] = false;
        res["error"] = "missing pid";
        return res;
      }
      const bool killed = filelocksmith::terminate_process(pid);
      res["ok"] = killed;
      res["error"] = killed ? std::string() : std::string("terminate failed");
      return res;
    });
  });

  // Report (and try to acquire) SeDebugPrivilege; the page uses it to warn that
  // the scan may be incomplete.
  bridge.RegisterHandler("file_unlock_privilege", [](const json& payload) -> json {
    filelocksmith::enable_debug_privilege();
    json res = json::object();
    res["ok"] = true;
    res["elevated"] = filelocksmith::is_process_elevated();
    return res;
  });
}

}  // namespace fileunlock
