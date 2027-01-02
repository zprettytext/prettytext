#include "stdafx.h"
#include "JsonTreeDataSource.h"
#include "FileDirTreeClient.h"
#include <nlohmann/json.hpp>
#include <fstream>

using json = nlohmann::json;

namespace element_ui {
    JsonTreeDataSource::JsonTreeDataSource(TreeData* pTreeListData)
        :FileDirTreeDataSource(pTreeListData)
    {
    }

    JsonTreeDataSource::~JsonTreeDataSource()
    {
    }

    intptr_t JsonTreeDataSource::AddJsonNodeCallBack(const json& node, const char* nodeName, TreeBaseItem* parentItem)
    {
        std::string itemText = nodeName;
        
        if (!node.is_object() && !node.is_array()) {
            std::string valueStr;
            if (node.is_string()) {
                valueStr = "\"" + node.get<std::string>() + "\"";
            } else if (node.is_number_integer()) {
                valueStr = std::to_string(node.get<int64_t>());
            } else if (node.is_number_float()) {
                valueStr = std::to_string(node.get<double>());
            } else if (node.is_boolean()) {
                valueStr = node.get<bool>() ? "true" : "false";
            } else if (node.is_null()) {
                valueStr = "null";
            }
            
            itemText += ": " + valueStr;
        }
        
        int itemlen = (int)(sizeof(FileDirTreeItem) + itemText.length());
        FileDirTreeItem* pItem = (FileDirTreeItem*)_pTreeListData->NewTreeItemEx(itemlen);
        pItem->Init(itemText.c_str(), _pTreeListData->GetItemHeight());

        TreeBaseItem* ptItem = nullptr;
        if (parentItem)
        {
            if (!parentItem->_childList)
            {
                parentItem->_childList = _pTreeListData->GetItemList();
            }
            ptItem = TreeBaseItem::InsertChildItemAfter(parentItem, NULL, pItem, FALSE);
        }

        // Determine if this node should be treated as a directory (object/array)
        if (node.is_object() || node.is_array())
        {
            TreeBaseItem::SetExpanded(pItem, FALSE);
            pItem->SetType(FileDirTreeItemType_Dir);
        }

        return (intptr_t)pItem;
    }

    void JsonTreeDataSource::ParseJsonNodeRecursive(const json& node, TreeBaseItem* parentItem)
    {
        if (node.is_object())
        {
            for (auto& [key, value] : node.items())
            {
                TreeBaseItem* pItem = (TreeBaseItem*)AddJsonNodeCallBack(value, key.c_str(), parentItem);
                ParseJsonNodeRecursive(value, pItem);
            }
        }
        else if (node.is_array())
        {
            int index = 0;
            for (const auto& value : node)
            {
                std::string key = "[" + std::to_string(index++) + "]";
                TreeBaseItem* pItem = (TreeBaseItem*)AddJsonNodeCallBack(value, key.c_str(), parentItem);
                ParseJsonNodeRecursive(value, pItem);
            }
        }
    }

    void JsonTreeDataSource::SetJsonData(const json& jsonData, void* pData)
    {
        
        _pTreeListData->Reset();
        
        // Store the JSON data
        _jsonData = jsonData;
        
        // Create root item if needed
        TreeBaseItem* pRootItem = nullptr;
        if (pData == nullptr) {
            // Create a root item named "Root"
            pRootItem = (TreeBaseItem*)AddJsonNodeCallBack(jsonData, "Root", nullptr);
            TreeBaseItem::SetExpanded(pRootItem, TRUE);
            pData = pRootItem;
        }
        
        // Parse JSON data recursively
        ParseJsonNodeRecursive(jsonData, (TreeBaseItem*)pData);
    }

    void JsonTreeDataSource::SetJsonFilePath(const wchar_t* jsonFilePath, void* pData)
    {
        try {
            // Read JSON from wide char file path
            std::ifstream file(jsonFilePath);
            if (file.is_open()) {
                json jsonData;
                file >> jsonData;
                file.close();
                
                // Set the JSON data
                SetJsonData(jsonData, pData);
            }
        } catch (const std::exception& /*e*/) {
            // Handle exceptions silently (as requested)
        }
    }
}
