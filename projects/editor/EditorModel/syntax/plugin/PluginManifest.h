#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace syntax {

// One injected language layer (HTML <script>/<style>, Markdown inline, ...).
struct PluginInjectionSpec {
  std::string language;                // normalized language of the layer
  std::vector<std::string> queries;    // package-relative query paths, in order
  std::string range;                   // range query compiled on the outer grammar
};

// One plugin package entry from the remote manifest (or the single-package
// manifest stored next to an installed plugin).
struct PluginPackage {
  std::string id;
  std::string version;
  std::string file;                    // zip file name
  std::string entry;                   // exported entry point
  std::string dll;                     // dll file name inside the package
  std::vector<std::string> languages;  // normalized language aliases
  std::vector<std::string> dependencies;  // plugin ids this package depends on
  std::vector<std::string> highlights; // package-relative query paths, in order
  std::string fold;                    // package-relative fold query
  std::vector<PluginInjectionSpec> injections;
  std::map<std::string, std::string> extra_entries;
  uint64_t size = 0;
  std::string sha256;
};

// Parsed top-level manifest (`plugins` map) or single-package manifest.
struct PluginManifest {
  int schema = 0;
  int abi = 0;
  std::string base_url;
  std::map<std::string, PluginPackage> plugins;  // key = plugin id

  // Returns false and fills `error` when the JSON is malformed or has no plugins.
  bool Parse(const std::string& json_utf8, std::string* error);
};

}  // namespace syntax
