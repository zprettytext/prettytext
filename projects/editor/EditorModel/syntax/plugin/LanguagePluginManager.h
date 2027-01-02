#pragma once

#include "PluginManifest.h"

#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace syntax {

// Manages grammar plugins: the locally installed index, the remote manifest,
// and on-demand download/verification/installation.
//
// Nothing here touches the UI thread: RefreshManifest and EnsureInstalled do
// blocking network and disk work and must be called from a worker thread. The
// query helpers are cheap and safe to call anywhere.
class LanguagePluginManager {
public:
  static LanguagePluginManager& Instance();

  // Scans the local plugin directory once. Idempotent.
  void Initialize();

  // Re-scans the local plugin directory (e.g. after an external change).
  void RefreshInstalled();

  enum class Status {
    Unknown,       // no local copy and not in the remote manifest
    Installed,     // present in the local plugin directory
    NotInstalled,  // available in the manifest (or outdated locally), needs a download
  };

  Status GetStatus(const std::string& normalized_language) const;

  bool HasRemoteManifest() const;

  // True when a language alias is provided by the remote manifest or by an
  // installed package. Used to resolve plugin-provided languages at runtime.
  bool HasPluginLanguage(const std::string& normalized_language) const;

  // Parses and installs a manifest document without network I/O. RefreshManifest
  // and callers that already hold the JSON (tests, offline import) share this path.
  bool ApplyManifest(const std::string& json_utf8, std::string* error);

  // Plugin id that provides `normalized_language`, using the installed index
  // first and then the remote manifest. Empty when unknown.
  std::string PluginIdForLanguage(const std::string& normalized_language) const;

  // Resolved paths for an *installed* plugin, or empty when not installed.
  std::wstring InstalledDllPath(const std::string& normalized_language) const;
  std::string InstalledEntry(const std::string& normalized_language) const;
  std::vector<std::wstring> InstalledHighlightQueries(
      const std::string& normalized_language) const;
  std::wstring InstalledFoldQuery(const std::string& normalized_language) const;

  // Fetches and parses the remote manifest. Blocking. Returns true when a
  // usable manifest is available afterwards.
  bool RefreshManifest(std::string* error);

  // Downloads, verifies and installs the plugin that provides
  // `normalized_language` and its dependencies. Blocking; call off the UI
  // thread. Returns true when the language is available afterwards.
  bool EnsureInstalled(const std::string& normalized_language, std::string* error);

private:
  LanguagePluginManager() = default;
  ~LanguagePluginManager() = default;
  LanguagePluginManager(const LanguagePluginManager&) = delete;
  LanguagePluginManager& operator=(const LanguagePluginManager&) = delete;

  struct InstalledPlugin {
    std::string id;
    std::string version;
    std::wstring dir;
    std::wstring dll_path;
    std::string entry;
    std::vector<std::wstring> highlights;
    std::wstring fold;
    std::vector<std::string> languages;
  };

  void RescanInstalled();
  void RescanInstalledLocked();  // caller already holds mutex_
  const InstalledPlugin* FindInstalled(const std::string& normalized_language) const;
  std::string FindPluginIdInManifest(const std::string& normalized_language) const;
  // Returns true when a usable manifest is available; a failed first fetch is
  // remembered so offline clients do not retry it on every highlight request.
  bool EnsureRemoteManifest(std::string* error);
  bool EnsureInstalledById(const std::string& plugin_id, std::string* error);

  mutable std::mutex mutex_;
  std::mutex install_mutex_;
  std::mutex attempt_mutex_;
  bool initialized_ = false;

  std::map<std::string, InstalledPlugin> installed_;      // plugin id -> install
  std::map<std::string, std::string> language_to_plugin_; // language -> plugin id
  // Last install attempt per plugin; a recent failure is not retried immediately
  // so a missing network does not hammer the repository.
  std::map<std::string, std::chrono::steady_clock::time_point> last_attempt_;

  PluginManifest remote_;
  bool remote_loaded_ = false;
  bool remote_attempted_ = false;
};

}  // namespace syntax
