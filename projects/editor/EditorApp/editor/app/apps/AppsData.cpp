#include "stdafx.h"
#include "AppsData.h"
#define JSON_USE_IMPLICIT_CONVERSIONS 0
#include "nlohmann/json.hpp"
#include "AppsApp.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"
#include <infra/base64.hpp>
#include <mutex>
#include <sstream>
#include <vector>

namespace editor_app {

using json = nlohmann::json;

namespace {

constexpr const char* kTable      = "apps";
constexpr const char* kRootName   = "apps";

std::mutex g_storeMutex;

// Opens the shared sync store on first use. RemoteSyncDb::Init is not reentrant
// from this side, so the check-and-open runs under one lock.
bool EnsureStore(std::string* error)
{
    std::lock_guard<std::mutex> lock(g_storeMutex);
    auto& store = PrettyUtil::RemoteSyncDb::Singleton();
    if (!store.IsReady() && !store.Init(error))
        return false;
    return true;
}

syncdb::Client& Store()
{
    return PrettyUtil::RemoteSyncDb::Singleton().Client();
}

std::vector<std::string> split_xpath(const std::string& xpath)
{
    std::vector<std::string> parts;
    std::stringstream ss(xpath);
    std::string token;
    while (std::getline(ss, token, '/')) {
        if (!token.empty()) parts.push_back(token);
    }
    if (parts.size() <= 1) {
        parts.clear();
        std::stringstream ss2(xpath);
        while (std::getline(ss2, token, '\\')) {
            if (!token.empty()) parts.push_back(token);
        }
    }
    return parts;
}

json rowToAppJson(const json& row)
{
    json app = json::object();
    app["name"]        = row.value("title", std::string());
    app["url"]         = row.value("content", std::string());
    app["description"] = row.value("description", std::string());
    app["icon"]        = row.value("icon", std::string());

    bool multiInst  = false;
    int64_t useCount = 0;
    auto extraIt = row.find("extra");
    if (extraIt != row.end() && extraIt->is_object()) {
        multiInst = extraIt->value("multiInst", false);
        useCount  = extraIt->value("useCount", (int64_t)0);
    }
    app["multiInst"] = multiInst;
    app["useCount"]  = useCount;
    return app;
}

json buildCategoryNode(syncdb::Client& client, const json& row)
{
    const std::string id = row.value("id", std::string());

    json node = json::object();
    node["name"] = row.value("title", std::string());

    json children = json::array();
    json apps     = json::array();
    for (auto& child : client.listChildren(kTable, id)) {
        if (child.value("node_type", std::string()) == "app")
            apps.push_back(rowToAppJson(child));
        else
            children.push_back(buildCategoryNode(client, child));
    }
    node["children"] = children;
    node["apps"]     = apps;
    return node;
}

json buildRootTree(syncdb::Client& client)
{
    json root = json::object();
    root["name"] = kRootName;

    json children = json::array();
    json apps     = json::array();
    for (auto& row : client.listChildren(kTable, "")) {
        if (row.value("node_type", std::string()) == "app")
            apps.push_back(rowToAppJson(row));
        else
            children.push_back(buildCategoryNode(client, row));
    }
    root["children"] = children;
    root["apps"]     = apps;
    return root;
}

json findChildRow(syncdb::Client& client, const std::string& parentId, const std::string& name)
{
    for (auto& row : client.listChildren(kTable, parentId)) {
        if (row.value("title", std::string()) == name)
            return row;
    }
    return json();
}

std::string findChildId(syncdb::Client& client, const std::string& parentId, const std::string& name)
{
    json row = findChildRow(client, parentId, name);
    if (row.is_null() || !row.is_object()) return std::string();
    return row.value("id", std::string());
}

// Resolves an "apps/.../name" xpath to a row id by walking the tree level by
// level; empty parent_id means the implicit root.
std::string resolveIdByXPath(syncdb::Client& client, const std::string& xpath)
{
    auto parts = split_xpath(xpath);
    size_t i = 0;
    if (i < parts.size() && parts[i] == kRootName) ++i;

    std::string parentId;
    for (; i < parts.size(); ++i) {
        parentId = findChildId(client, parentId, parts[i]);
        if (parentId.empty()) return std::string();
    }
    return parentId;
}

// Resolves the parent folder of an add/modify operation. The implicit root
// ("apps") is valid and maps to an empty parent id; anything else must resolve.
bool resolveParentId(syncdb::Client& client, const std::string& xpath, std::string& id)
{
    id = resolveIdByXPath(client, xpath);
    if (id.empty() && !xpath.empty() && xpath != kRootName) return false;
    return true;
}

bool softDeleteSubtree(syncdb::Client& client, const std::string& id, std::string* error)
{
    for (auto& child : client.listChildren(kTable, id)) {
        const std::string childId = child.value("id", std::string());
        if (childId.empty()) continue;
        if (!softDeleteSubtree(client, childId, error)) return false;
    }
    return client.softDelete(kTable, id, error);
}

}  // namespace

void AppsData::Load(element_ui::TreeData* treeData, element_ui::TreeBaseItem* rootItem)
{
    json root;
    std::string error;
    if (EnsureStore(&error)) {
        root = buildRootTree(Store());
        // Start the background loop only after the first tree build. It is a
        // no-op without a server config and idempotent otherwise.
        PrettyUtil::RemoteSyncDb::Singleton().EnsureBackgroundSync();
    }
    // Always hand a root to the view so LoadApps can rely on GetFirstRootItem.
    if (!root.is_object()) {
        root = json::object();
        root["name"]     = kRootName;
        root["children"] = json::array();
        root["apps"]     = json::array();
    }
    parseCategory(treeData, root, rootItem);
}

void AppsData::parseCategory(element_ui::TreeData* treeData, const json& item, element_ui::TreeBaseItem* parent)
{
    std::string name = item.value("name", "");

    int itemlen = (int)(sizeof(AppsTreeItem) + name.length());
    AppsTreeItem* pItem = (AppsTreeItem*)treeData->NewTreeItemEx(itemlen);
    pItem->Init(name.c_str(), treeData->GetItemHeight());

    if (!parent->_childList) {
        parent->_childList = treeData->GetItemList();
    }
    element_ui::TreeBaseItem* ptItem
        = element_ui::TreeBaseItem::InsertChildItemAfter(parent, NULL, pItem, FALSE);
    element_ui::TreeBaseItem::SetExpanded(pItem, FALSE,FALSE);
    pItem->SetType(element_ui::FileDirTreeItemType_Dir);

    if (item.contains("children") && item["children"].is_array()) {
        for (auto& c : item["children"]) {
            parseCategory(treeData, c, ptItem);
        }
    }

    if (item.contains("apps") && item["apps"].is_array()) {
        for (auto& app : item["apps"]) {
            std::string name = app.value("name", "");

            int itemlen = (int)(sizeof(AppsTreeItem) + name.length());
            AppsTreeItem* appsItem = (AppsTreeItem*)treeData->NewTreeItemEx(itemlen);
            appsItem->Init(name.c_str(), treeData->GetItemHeight());
            appsItem->_appsInfo = std::make_unique<AppsInfo>();
            appsItem->_appsInfo->description = app.value("description", "");
            appsItem->_appsInfo->url = app.value("url", "");
            appsItem->_appsInfo->multiInst = app.value("multiInst", false);
            appsItem->_appsInfo->useCount = app.value("useCount", 0);

            if (app.contains("icon"))
            {
                std::string iconBase64 = app.value("icon", "");
                if (!iconBase64.empty())
                {
                    auto data = cycfi::base64_decode(iconBase64);
                    if (!data.empty())
                    {
                        appsItem->_appsInfo->icon = std::make_unique<pixmap>(data.data(), data.size(),1.f);
                    }
                }
            }

            element_ui::TreeBaseItem::InsertChildItemAfter(pItem, NULL, appsItem, FALSE);
        }
    }
}

bool AppsData::AddCategory(const std::string &name, const std::string &parentXPath)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, parentXPath, parentId)) return false;

    json fields = json::object();
    fields["title"]          = name;
    fields["node_type"]      = "category";
    fields["pinned"]         = 0;
    fields["schema_version"] = 1;
    return !client.insertNode(kTable, fields, parentId, "", &error).empty();
}

bool AppsData::ModifyCategory(const std::string& xpath, const std::string& newName)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    const std::string id = resolveIdByXPath(client, xpath);
    if (id.empty()) return false;

    json fields = json::object();
    fields["title"] = newName;
    return client.updateRow(kTable, id, fields, &error);
}

bool AppsData::DeleteCategory(const std::string& xpath)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    const std::string id = resolveIdByXPath(client, xpath);
    if (id.empty()) return false;

    return softDeleteSubtree(client, id, &error);
}

bool AppsData::AddApp(const std::string& categoryXPath, const std::string& name, const std::string& url, const std::string& desc, bool multiInst)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, categoryXPath, parentId)) return false;

    json extra         = json::object();
    extra["multiInst"] = multiInst;
    extra["useCount"]  = 0;

    json fields              = json::object();
    fields["title"]          = name;
    fields["content"]        = url;
    fields["description"]    = desc;
    fields["icon"]           = "";
    fields["node_type"]      = "app";
    fields["extra"]          = extra;
    fields["pinned"]         = 0;
    fields["schema_version"] = 1;
    return !client.insertNode(kTable, fields, parentId, "", &error).empty();
}

bool AppsData::ModifyApp(const std::string& categoryXPath, const std::string& oldName, const std::string& newName, const std::string& newUrl, const std::string& newDesc, bool newMultiInst)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, categoryXPath, parentId)) return false;

    json row = findChildRow(client, parentId, oldName);
    if (!row.is_object()) return false;
    const std::string id = row.value("id", std::string());
    if (id.empty()) return false;

    int64_t useCount = 0;
    auto extraIt = row.find("extra");
    if (extraIt != row.end() && extraIt->is_object())
        useCount = extraIt->value("useCount", (int64_t)0);

    json extra         = json::object();
    extra["multiInst"] = newMultiInst;
    extra["useCount"]  = useCount;

    json fields           = json::object();
    fields["title"]       = newName;
    fields["content"]     = newUrl;
    fields["description"] = newDesc;
    fields["extra"]       = extra;
    return client.updateRow(kTable, id, fields, &error);
}

bool AppsData::MoveApp(const std::string& sourceParentXPath, const std::string& name,
                       const std::string& destParentXPath, const std::string& beforeName)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string sourceParentId;
    if (!resolveParentId(client, sourceParentXPath, sourceParentId)) return false;
    const std::string id = findChildId(client, sourceParentId, name);
    if (id.empty()) return false;

    std::string destParentId;
    if (!resolveParentId(client, destParentXPath, destParentId)) return false;

    std::string beforeId;
    if (!beforeName.empty()) {
        beforeId = findChildId(client, destParentId, beforeName);
        if (beforeId.empty()) return false;
    }
    return client.moveNode(kTable, id, destParentId, beforeId, &error);
}

bool AppsData::DeleteApp(const std::string& categoryXPath, const std::string& name)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, categoryXPath, parentId)) return false;

    const std::string id = findChildId(client, parentId, name);
    if (id.empty()) return false;
    return client.softDelete(kTable, id, &error);
}

bool AppsData::UpdateAppHistory(const std::string& categoryXPath, const std::string& name)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, categoryXPath, parentId)) return false;

    json row = findChildRow(client, parentId, name);
    if (!row.is_object()) return false;
    const std::string id = row.value("id", std::string());
    if (id.empty()) return false;

    json extra = json::object();
    auto extraIt = row.find("extra");
    if (extraIt != row.end() && extraIt->is_object()) extra = *extraIt;
    extra["useCount"] = extra.value("useCount", (int64_t)0) + 1;

    json fields      = json::object();
    fields["extra"]  = extra;
    return client.updateRow(kTable, id, fields, &error);
}

bool AppsData::UpdateAppIcon(const std::string& categoryXPath, const std::string& name, const std::string& iconBase64)
{
    std::string error;
    if (!EnsureStore(&error)) return false;

    syncdb::Client& client = Store();
    std::string parentId;
    if (!resolveParentId(client, categoryXPath, parentId)) return false;

    const std::string id = findChildId(client, parentId, name);
    if (id.empty()) return false;

    json fields     = json::object();
    fields["icon"]  = iconBase64;
    return client.updateRow(kTable, id, fields, &error);
}

}
