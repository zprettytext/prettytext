#include "stdafx.h"
#include "CloudStorageFactory.h"

#include "PrettyUtils/base/io/r2/R2Cloud.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"

#include <nlohmann/json.hpp>

namespace editor_app {

  namespace {

    using json = nlohmann::json;

    // Property values are stored as JSON text (WebAppMsgHander::OnJs2C_SetProperty
    // writes value.dump()), so a plain string arrives quoted, e.g. "\"r2\"".
    // Tolerate both the quoted and the raw form.
    json ReadJsonProperty(EditorAppDb& db, const char* key) {
      const std::string raw = db.GetProperty(key);
      if (raw.empty()) return json::object();
      json parsed = json::parse(raw, nullptr, false);
      if (parsed.is_discarded()) return json::object();
      // The property bridge stores value.dump(); a value that was already a string
      // ends up double encoded, so unwrap one level when needed.
      if (parsed.is_string()) {
        const json inner = json::parse(parsed.get<std::string>(), nullptr, false);
        if (!inner.is_discarded()) parsed = inner;
      }
      return parsed;
    }

    std::string JsonString(const json& object, const char* key) {
      if (!object.contains(key) || !object[key].is_string()) return {};
      return object[key].get<std::string>();
    }

    bool JsonBool(const json& object, const char* key, bool fallback) {
      if (!object.contains(key)) return fallback;
      const json& value = object[key];
      if (value.is_boolean()) return value.get<bool>();
      if (value.is_number_integer()) return value.get<int64_t>() != 0;
      if (value.is_string()) {
        const std::string text = value.get<std::string>();
        return text == "1" || text == "true" || text == "True";
      }
      return fallback;
    }

    // "cloud.active" holds the backend type ("r2" or "oss"); anything else
    // falls back to R2 so a missing or malformed value never disables sync.
    std::string NormalizeConfigName(const std::string& name) {
      std::string lower;
      lower.reserve(name.size());
      for (char c : name) {
        lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
      }
      return lower == "oss" ? "oss" : "r2";
    }

    std::string ReadActiveConfigName(EditorAppDb& db) {
      const json active = ReadJsonProperty(db, "cloud.active");
      if (active.is_string()) return NormalizeConfigName(active.get<std::string>());
      return "r2";
    }

    // Bucket names are DNS-like, but keep the directory name valid on Windows in
    // case a stray character is typed.
    std::string SanitizeDirComponent(const std::string& value) {
      std::string out = value;
      for (char& c : out) {
        switch (c) {
          case '<': case '>': case ':': case '"': case '/': case '\\':
          case '|': case '?': case '*':
            c = '_';
            break;
          default:
            break;
        }
      }
      return out;
    }

    // The sub-directory under `notebook` is "r2_prettytext" / "oss_prettytext".
    // The config requires a restart, so the name is resolved once and cached;
    // this also keeps background sync threads off the database.
    const std::string& NotebookConfigDirName() {
      static const std::string name = [] {
        auto& db = EditorAppDb::Singleton();
        const std::string configName = ReadActiveConfigName(db);
        const json cfg = ReadJsonProperty(db, ("cloud." + configName).c_str());
        const std::string bucket = SanitizeDirComponent(JsonString(cfg, "bucket"));
        std::string dir = configName;
        if (!bucket.empty()) {
          dir += "_";
          dir += bucket;
        }
        return dir;
      }();
      return name;
    }

  }  // namespace

  std::wstring GetNotebookRootPath(bool create)
  {
    std::wstring root = GetAppDataFolderSubPath(L"notebook", create);
    if (root.empty()) return root;

    root += L"\\";
    root += ZW_UTF2W(NotebookConfigDirName());
    if (create && !PathFileExists(root.c_str())) {
      CreateDirectory(root.c_str(), nullptr);
    }
    return root;
  }

  std::string GetNotebookConfigDirName()
  {
    return NotebookConfigDirName();
  }

  std::unique_ptr<ICloudObjectStorage> CreateCloudStorage()
  {
    auto& db = EditorAppDb::Singleton();
    const std::string name = ReadActiveConfigName(db);
    const json cfgJson = ReadJsonProperty(db, ("cloud." + name).c_str());

    PrettyUtil::R2CloudConfig cfg;
    cfg.endpoint        = JsonString(cfgJson, "endpoint");
    cfg.region          = JsonString(cfgJson, "region");
    cfg.accessKeyId     = JsonString(cfgJson, "accessKeyId");
    cfg.secretAccessKey = JsonString(cfgJson, "secretAccessKey");
    if (cfg.secretAccessKey.empty()) {
      // Aliyun OSS config uses the historical "accessKeySecret" field name.
      cfg.secretAccessKey = JsonString(cfgJson, "accessKeySecret");
    }
    cfg.sessionToken    = JsonString(cfgJson, "sessionToken");
    cfg.bucket          = JsonString(cfgJson, "bucket");
    cfg.signature       = JsonString(cfgJson, "signature");
    if (cfg.signature.empty()) cfg.signature = (name == "oss") ? "oss" : "s3";
    cfg.usePathStyle    = JsonBool(cfgJson, "usePathStyle", false);

    // An incomplete configuration leaves the client uninitialized; its
    // operations fail gracefully instead of throwing at startup.
    auto cloud = std::make_unique<PrettyUtil::R2Cloud>();
    cloud->SetConfig(cfg);
    if (cfg.endpoint.empty() || cfg.bucket.empty()) {
      LOG(INFO) << "[cloud] cloud." << name << " is incomplete (endpoint/bucket); backend disabled";
    }
    else {
      LOG(INFO) << "[cloud] backend = R2Cloud (" << name << ")";
    }
    return cloud;
  }

}  // namespace editor_app
