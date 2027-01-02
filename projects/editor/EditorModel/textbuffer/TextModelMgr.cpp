#include "stdafx.h"
#include "TextModelMgr.h"

namespace editor_model
{
    TextModel* TextModelMgr::FindTextModel(const std::wstring& filePath) const
    {
        if (filePath.empty())
        {
            return nullptr;
        }

        for (const auto& pair : _textModels) 
        {
            if (pair.second->GetFileInfo().filePath == filePath) {
                return pair.second;
            }
        }
        return nullptr;
    }

    void TextModelMgr::SetForegroundModel(TextModel* model)
    {
        _foregroundModel = model->GetGuid();
        //model->RedrawDocRegion();
    }

    void TextModelMgr::DeleteTextModel(const std::string& key) {
        auto it = _textModels.find(key);
        if (it != _textModels.end()) {
            delete it->second;
        }
    }
}