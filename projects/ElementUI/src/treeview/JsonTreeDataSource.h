#pragma once
#include "FileDirTreeDataSource.h"
#include <nlohmann/json.hpp>

namespace element_ui {

    class ELEMENTUI_CLASS JsonTreeDataSource : public FileDirTreeDataSource
    {
    private:
        nlohmann::json _jsonData;

    public:
        JsonTreeDataSource(TreeData* pTreeListData);
        ~JsonTreeDataSource();

        intptr_t AddJsonNodeCallBack(const nlohmann::json& node, const char* nodeName, TreeBaseItem* parentItem);
        void ParseJsonNodeRecursive(const nlohmann::json& node, TreeBaseItem* parentItem);
        void SetJsonData(const nlohmann::json& jsonData, void* pData);
        void SetJsonFilePath(const wchar_t* jsonFilePath, void* pData);
    };
}