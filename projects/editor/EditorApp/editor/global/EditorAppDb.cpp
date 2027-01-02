#include "stdafx.h"
#include "EditorAppDb.h"
#include "EditorApp/editor/global/AppImpl.h"
#include "cereal/archives/binary.hpp"
#include "cereal/types/memory.hpp"
#include "cereal/types/vector.hpp"
#include "PrettyUtils/base/algorithm/Encrypt.h"

using namespace sqlite_orm;

EditorAppDb::EditorAppDb():_storge(InitStorage(ZW_W2UTF(GetAppDataFolderPath() + L"\\db\\editor_app.db3"))) 
{
   
}

//void PrettyQuickDb::IterateALlNote(const std::function<void(const Note&)>& cb)
//{
//  for (auto& it : _storge.iterate<Note>()) {
//    cb(it);
//  }
//}

void EditorAppDb::AddPropertyLimitCount(const std::string& key, const std::string& in,int maxcount)
{
  if (in.empty() || key.empty()) return;

  std::string value = in;
  auto p = _storge.get_pointer<Property>(key);
  if (nullptr != p)
  {
    std::string base64Str;
    base::Base64Decode(p->value, &base64Str);

    std::istringstream ins(base64Str);
    cereal::BinaryInputArchive archive(ins);
    std::vector<std::string> values;
    archive(values);

    for (auto it = values.begin(); it != values.end(); it++)
    {
      if (value == *it)
      {
        values.erase(it);
        break;
      }
    }

    values.insert(values.begin(), value);
    if (values.size() > (unsigned)maxcount)
    {
      values.erase(values.end() - 1);
    }

    std::ostringstream  outs;
    cereal::BinaryOutputArchive archive2(outs);
    archive2(values);

    base::Base64Encode(outs.str(), &p->value);
    _storge.replace(*p);
  }
  else
  {
    std::vector<std::string> values;
    values.emplace_back(value);

    std::ostringstream  outs;
    cereal::BinaryOutputArchive archive2(outs);
    archive2(values);
   
    AddProperty(key, outs.str());
  }
}

void EditorAppDb::DeletePropty(const std::string &key, const std::string &value)
{
    if (value.empty() || key.empty())
        return;

    auto p = _storge.get_pointer<Property>(key);
    if (nullptr != p) {
        std::string base64Str;
        base::Base64Decode(p->value, &base64Str);

        std::istringstream ins(base64Str);
        cereal::BinaryInputArchive archive(ins);
        std::vector<std::string> values;
        archive(values);

        for (auto it = values.begin(); it != values.end(); it++) {
            if (value == *it) {
                values.erase(it);
                break;
            }
        }

        std::ostringstream outs;
        cereal::BinaryOutputArchive archive2(outs);
        archive2(values);

        base::Base64Encode(outs.str(), &p->value);
        _storge.replace(*p);
    }
}

void EditorAppDb::AddProperty(const std::string& key,const std::string& value,bool encrypted)
{
  Property p;
  p.key = key;
  p.value = value;
  p.encrypted = encrypted;
  if (encrypted) {
    Encrypt::GetInstance().EncryptData(p.value);
  }
  else
  {
      std::string base64Str;
      base::Base64Encode(value, &p.value);
  }
  p.createDate = (int64_t)::time(nullptr);
  _storge.replace(p);
}

bool EditorAppDb::GetProperty(const std::string& key, std::string& value)
{
  auto p = _storge.get_pointer<Property>(key);
  if (nullptr != p)
  {
    if (p->encrypted) {
      Encrypt::GetInstance().DecryptData(p->value);
      value = p->value;
    }
    else {
        std::string base64Text;
        base::Base64Decode(p->value, &base64Text);
        value = base64Text;
    }
    return true;
  }
  return false;
}

std::string EditorAppDb::GetProperty(const std::string &key)
{
    std::string ret;
    GetProperty(key, ret);
    return ret;
}

void EditorAppDb::DeleteProperty(const std::string &key) 
{
   _storge.remove<Property>(key);
}

std::vector<std::string> EditorAppDb::GetPropertyVector(const std::string& key)
{
  auto p = _storge.get_pointer<Property>(key);
  if (nullptr != p)
  {
    std::string base64Text;
    base::Base64Decode(p->value, &base64Text);
    std::istringstream ins(base64Text);
    cereal::BinaryInputArchive archive(ins);
    std::vector<std::string> values;
    archive(values);
    return values;
  }
  return {};
}

std::string EditorAppDb::GetPropertyNewestValue(const std::string &key)
{
    auto p = _storge.get_pointer<Property>(key);
    if (nullptr != p) {
        std::string base64Text;
        base::Base64Decode(p->value, &base64Text);
        std::istringstream ins(base64Text);
        cereal::BinaryInputArchive archive(ins);
        std::vector<std::string> values;
        archive(values);
        ZwStringA val = *values.begin();
        val.Trim();
        return val;
    }
    return {};
}


void EditorAppDb::AddApp(const AppItem& item)
{
  _storge.replace(item);
}

void EditorAppDb::DeleteApp(const std::string& url)
{
  _storge.remove<AppItem>(url);
}

void EditorAppDb::UpdateApp(const AppItem& item)
{
  _storge.update(item);
}

std::shared_ptr<AppItem> EditorAppDb::GetApp(const std::string& url)
{
  return _storge.get_pointer<AppItem>(url);
}

std::vector<AppItem> EditorAppDb::GetAllApps()
{
  return _storge.get_all<AppItem>();
}

std::vector<AppItem> EditorAppDb::GetTopUsedApps(int n)
{
    return _storge.get_all<AppItem>(order_by(&AppItem::usage_count).desc(), limit(n));
}

std::vector<AppItem> EditorAppDb::GetAppsByName(const std::string& name)
{
    return _storge.get_all<AppItem>(where(c(&AppItem::name) == name));
}

void EditorAppDb::IncrementAppUsageByName(const std::string& name)
{
    auto apps = _storge.get_all<AppItem>(where(c(&AppItem::name) == name));
    for (auto& app : apps) {
        app.usage_count++;
        app.lastUsedDate = (int64_t)::time(nullptr);
        _storge.update(app);
    }
}

void EditorAppDb::UpdateAppFavicon(const std::string& url, const std::string& faviconData)
{
    auto app = _storge.get_pointer<AppItem>(url);
    if (app) {
        app->faviconData = faviconData;
        _storge.update(*app);
    }
}
