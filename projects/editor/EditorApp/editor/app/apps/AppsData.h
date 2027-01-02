#pragma once
#include "ElementUI/include/ElementUI.h"
#include "nlohmann/json_fwd.hpp"

namespace editor_app {

class AppsData
{
public:
    void Load(element_ui::TreeData* treeData, element_ui::TreeBaseItem* rootItem);

    bool AddCategory(const std::string& name, const std::string& parentXPath);
    bool ModifyCategory(const std::string& xpath, const std::string& newName);
    bool DeleteCategory(const std::string& xpath);

    bool AddApp(const std::string& categoryXPath, const std::string& name, const std::string& url, const std::string& desc, bool multiInst);
    bool ModifyApp(const std::string& categoryXPath, const std::string& oldName, const std::string& newName, const std::string& newUrl, const std::string& newDesc, bool newMultiInst);
    bool MoveApp(const std::string& sourceParentXPath, const std::string& name,
                 const std::string& destParentXPath, const std::string& beforeName);
    bool DeleteApp(const std::string& categoryXPath, const std::string& name);

    bool UpdateAppHistory(const std::string& categoryXPath, const std::string& name);
    bool UpdateAppIcon(const std::string& categoryXPath, const std::string& name, const std::string& iconBase64);

private:
    void parseCategory(element_ui::TreeData* treeData, const nlohmann::json& item, element_ui::TreeBaseItem* parent);
};

}
