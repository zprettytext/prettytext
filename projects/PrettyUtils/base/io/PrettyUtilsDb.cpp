#include "stdafx.h"
#include "PrettyUtilsDb.h"

PrettyUtilsDb::PrettyUtilsDb():_storge(InitPrettyUtilsStorage(ZW_W2UTF(GetAppDataFolderPath() + L"\\db\\prettyutils.db3")))
{

}

void PrettyUtilsDb::AddProperty(PrettyUtilKV& it)
{
  _storge.replace(it);
}

bool PrettyUtilsDb::GetProperty(const std::string& key, std::string& value)
{
  auto its = _storge.get_all<PrettyUtilKV>(where(c(&PrettyUtilKV::key) == key));
  if (its.size() > 0)
  {
    value = its[0].value;
    return true;
  }

  return false;
}

void PrettyUtilsDb::SetProperty(const std::string& key, const std::string& value, bool encrypted)
{
  PrettyUtilKV kv;
  kv.key = key;
  kv.value = value;
  kv.encrypted = encrypted ? 1 : 0;
  kv.createDate = NowToUnixTime();
  _storge.replace(kv);
}

void PrettyUtilsDb::AddHttpRequest(PrettyHttpRequest& it)
{
  it.id = _storge.insert(it);
}

void PrettyUtilsDb::UpdateHttpRequest(const PrettyHttpRequest& it)
{
  _storge.replace(it);
}

void PrettyUtilsDb::DeleteHttpRequests(int id)
{
  auto items = _storge.get_all<PrettyHttpRequest>(where(c(&PrettyHttpRequest::parentId) == id));
  if (items.size() > 0)
  {
    for (auto it : items)
    {
      DeleteHttpRequests(it.id);
    }
  }
  _storge.remove<PrettyHttpRequest>(id);
}

void PrettyUtilsDb::GetChildHttpRequests(std::vector<PrettyHttpRequest>& items, int parentId)
{
  items = _storge.get_all<PrettyHttpRequest>(where(c(&PrettyHttpRequest::parentId) == parentId));
}
