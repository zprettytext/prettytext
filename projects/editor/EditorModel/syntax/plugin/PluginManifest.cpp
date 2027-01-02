#include "stdafx.h"
#include "PluginManifest.h"

#include "nlohmann/json.hpp"

namespace syntax {
namespace {

using json = nlohmann::json;

std::vector<std::string> ReadStringArray(const json& value) {
  std::vector<std::string> out;
  if (!value.is_array()) return out;
  for (const auto& item : value) {
    if (item.is_string()) out.push_back(item.get<std::string>());
  }
  return out;
}

PluginPackage ParsePackage(const std::string& id, const json& value) {
  PluginPackage package;
  package.id = id;
  if (value.contains("version") && value["version"].is_string()) {
    package.version = value["version"].get<std::string>();
  }
  if (value.contains("file") && value["file"].is_string()) {
    package.file = value["file"].get<std::string>();
  }
  if (value.contains("entry") && value["entry"].is_string()) {
    package.entry = value["entry"].get<std::string>();
  }
  if (value.contains("dll") && value["dll"].is_string()) {
    package.dll = value["dll"].get<std::string>();
  }
  if (value.contains("languages")) package.languages = ReadStringArray(value["languages"]);
  if (value.contains("requires")) package.dependencies = ReadStringArray(value["requires"]);
  if (value.contains("highlights")) package.highlights = ReadStringArray(value["highlights"]);
  if (value.contains("fold") && value["fold"].is_string()) {
    package.fold = value["fold"].get<std::string>();
  }
  if (value.contains("size") && value["size"].is_number_unsigned()) {
    package.size = value["size"].get<uint64_t>();
  }
  if (value.contains("sha256") && value["sha256"].is_string()) {
    package.sha256 = value["sha256"].get<std::string>();
  }
  if (value.contains("extra_entries") && value["extra_entries"].is_object()) {
    for (auto it = value["extra_entries"].begin(); it != value["extra_entries"].end(); ++it) {
      if (it.value().is_string()) {
        package.extra_entries[it.key()] = it.value().get<std::string>();
      }
    }
  }
  if (value.contains("injections") && value["injections"].is_array()) {
    for (const auto& item : value["injections"]) {
      PluginInjectionSpec injection;
      if (item.contains("language") && item["language"].is_string()) {
        injection.language = item["language"].get<std::string>();
      }
      if (item.contains("queries")) injection.queries = ReadStringArray(item["queries"]);
      if (item.contains("range") && item["range"].is_string()) {
        injection.range = item["range"].get<std::string>();
      }
      if (!injection.language.empty()) package.injections.push_back(std::move(injection));
    }
  }
  return package;
}

}  // namespace

bool PluginManifest::Parse(const std::string& json_utf8, std::string* error) {
  plugins.clear();
  schema = 0;
  abi = 0;
  base_url.clear();

  json root = json::parse(json_utf8, nullptr, false);
  if (root.is_discarded() || !root.is_object()) {
    if (error != nullptr) *error = "manifest is not valid JSON";
    return false;
  }
  if (root.contains("schema") && root["schema"].is_number_integer()) {
    schema = root["schema"].get<int>();
  }
  if (root.contains("abi") && root["abi"].is_number_integer()) {
    abi = root["abi"].get<int>();
  }
  if (root.contains("base_url") && root["base_url"].is_string()) {
    base_url = root["base_url"].get<std::string>();
  }

  if (root.contains("plugins") && root["plugins"].is_object()) {
    for (auto it = root["plugins"].begin(); it != root["plugins"].end(); ++it) {
      plugins[it.key()] = ParsePackage(it.key(), it.value());
    }
  } else if (root.contains("id") && root["id"].is_string()) {
    // Single-package manifest written next to an installed plugin.
    const std::string id = root["id"].get<std::string>();
    plugins[id] = ParsePackage(id, root);
  }

  if (plugins.empty()) {
    if (error != nullptr) *error = "manifest has no plugins";
    return false;
  }
  return true;
}

}  // namespace syntax
