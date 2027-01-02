#pragma once
#pragma warning(disable : 4996)
#include "thirdparty/sqlite_orm.h"
#pragma warning(default : 4996) 

#define PRETTYCACHE_SEARCHAPP_PATH         "searchapp_path"
#define PRETTYCACHE_SEARCHAPP_FILE_FILTER  "searchapp_file_filter"
#define PRETTYCACHE_SEARCHAPP_FILE_TYPE    "searchapp_file_type"
#define PRETTYCACHE_SEARCHAPP_FILE_CONTENT "searchapp_content_filter"

#define PRETTYCACHE_NOTEAPP_CONTENT_FILTER "noteapp_content_filter"

#define PRETTYCACHE_VIEW_SEARCH_TEXT "search_text"
#define PRETTYCACHE_OPENFILES          "open_files"
#define PRETTYCACHE_OPENFOLDERS        "open_folders"

struct Property {
  std::string key;
  std::string value;
  int encrypted = 0;
  int64_t createDate = 0;
};

struct AppItem {
    std::string url;
    std::string name;
    std::string description;
    std::string faviconData;
    int usage_count = 0;
    int64_t createDate = 0;
    int64_t lastUsedDate = 0;
};

inline auto InitStorage(const std::string& path) {
  auto storage = sqlite_orm::make_storage(path,
    sqlite_orm::make_table("property",
      sqlite_orm::make_column("key", &Property::key, sqlite_orm::primary_key()),
      sqlite_orm::make_column("value", &Property::value),
      sqlite_orm::make_column("encrypted", &Property::encrypted),
      sqlite_orm::make_column("createDate", &Property::createDate)),
    sqlite_orm::make_table("apps",
          sqlite_orm::make_column("url", &AppItem::url, sqlite_orm::primary_key()),
          sqlite_orm::make_column("name", &AppItem::name),
          sqlite_orm::make_column("description", &AppItem::description),
          sqlite_orm::make_column("faviconData", &AppItem::faviconData),
          sqlite_orm::make_column("usage_count", &AppItem::usage_count),
          sqlite_orm::make_column("createDate", &AppItem::createDate),
          sqlite_orm::make_column("lastUsedDate", &AppItem::lastUsedDate))
  );

  storage.sync_schema();
  return storage;
}

using Storage = decltype(InitStorage(""));
class EDITOR_APP_CLASS EditorAppDb
{
public:
  static EditorAppDb& Singleton() {
    static EditorAppDb sInstance;
    return sInstance;
  }
public:
  EditorAppDb();
  void AddPropertyLimitCount(const std::string& key, const std::string& value, int maxcount = 20);
  void DeletePropty(const std::string& key, const std::string& value);
  //void IterateLanucher(const std::function<void(const Lanucher&)>& cb);
  void AddProperty(const std::string& key,const std::string& value,bool encrypted = false);
  std::string GetProperty(const std::string &key);
  bool GetProperty(const std::string& key, std::string& value);
  void DeleteProperty(const std::string& key);
  std::vector<std::string> GetPropertyVector(const std::string& key);
  std::string GetPropertyNewestValue(const std::string& key);
  
  void AddApp(const AppItem& item);
  void DeleteApp(const std::string& url);
  void UpdateApp(const AppItem& item);
  std::shared_ptr<AppItem> GetApp(const std::string& url);
  std::vector<AppItem> GetAllApps();

  std::vector<AppItem> GetTopUsedApps(int n);
  std::vector<AppItem> GetAppsByName(const std::string& name);
  void IncrementAppUsageByName(const std::string& name);
  void UpdateAppFavicon(const std::string& url, const std::string& faviconData);
  Storage& GetStorage() noexcept { return _storge; }

private:
  Storage _storge;
  std::string _noteSyncHistory;
};
