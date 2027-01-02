#pragma once
#include "thirdparty/sqlite_orm.h"
#include <nlohmann/json.hpp>
using json = nlohmann::json;
using namespace sqlite_orm;

struct PrettyUtilKV {
  std::string key;
  std::string value;
  int encrypted = 0;
  int64_t createDate = 0;
};

struct PrettyHttpRequest {
  int id = 0;
  int parentId = 0;
  std::string name;
  std::string url;
  std::string method;
  std::string headers;
  std::string params;
  std::string body;
  std::string extern1;
  std::string extern2;
  std::string extern3;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PrettyHttpRequest, id, parentId, name, url, method, headers, params, body);

inline auto InitPrettyUtilsStorage(const std::string& path) {
  auto storage = sqlite_orm::make_storage(path,
    sqlite_orm::make_table("prettyutil_kv",
      sqlite_orm::make_column("key", &PrettyUtilKV::key, sqlite_orm::primary_key()),
      sqlite_orm::make_column("value", &PrettyUtilKV::value),
      sqlite_orm::make_column("encrypted", &PrettyUtilKV::encrypted),
      sqlite_orm::make_column("createDate", &PrettyUtilKV::createDate)),

    sqlite_orm::make_table("prettyutil_httprequest",
      sqlite_orm::make_column("id", &PrettyHttpRequest::id, sqlite_orm::primary_key().autoincrement()),
      sqlite_orm::make_column("parentId", &PrettyHttpRequest::parentId),
      sqlite_orm::make_column("name", &PrettyHttpRequest::name),
      sqlite_orm::make_column("url", &PrettyHttpRequest::url),
      sqlite_orm::make_column("method", &PrettyHttpRequest::method),
      sqlite_orm::make_column("headers", &PrettyHttpRequest::headers),
      sqlite_orm::make_column("params", &PrettyHttpRequest::params),
      sqlite_orm::make_column("body", &PrettyHttpRequest::body),
      sqlite_orm::make_column("extern1", &PrettyHttpRequest::extern1),
      sqlite_orm::make_column("extern2", &PrettyHttpRequest::extern2),
      sqlite_orm::make_column("extern3", &PrettyHttpRequest::extern3))

  );

  storage.sync_schema();
  return storage;
}

using PrettyUtilsStorage = decltype(InitPrettyUtilsStorage(""));

class PRETTYTEXT_CLASS PrettyUtilsDb
{
public:
  PrettyUtilsDb();
  static PrettyUtilsDb& Singleton() {
    static PrettyUtilsDb sinstance;
    return sinstance;
  }
  void AddProperty(PrettyUtilKV& it);
  bool GetProperty(const std::string& key, std::string& value);
  void SetProperty(const std::string& key, const std::string& value, bool encrypted = false);
  void AddHttpRequest(PrettyHttpRequest& it);
  void UpdateHttpRequest(const PrettyHttpRequest& it);
  void GetChildHttpRequests(std::vector<PrettyHttpRequest>& items, int parentId);
  void DeleteHttpRequests(int id);

private:
   PrettyUtilsStorage _storge;
};

