#pragma  once
#pragma warning(disable:4275)
#include "editor/EditorModel/search/BackForwardViewSearch.h"
namespace editor_model
{
  class EDITOR_MODEL_EXPORT TextModelMgr {
  public:
    static TextModelMgr& Singleton() {
      static TextModelMgr instance;
      return instance;
    }

    void AddTextModel(const std::string& key, TextModel* obj) {
      ZWASSERT(!key.empty() && obj != nullptr);
      _textModels[key] = obj;
    }

    void RemoveTextModel(const std::string& key) {
      auto it = _textModels.find(key);
      if (it != _textModels.end()) {
        _textModels.erase(it);
      }
    }

    void DeleteTextModel(const std::string& key);
    TextModel* GetTextModel(const std::string& key) const {
      auto it = _textModels.find(key);
      if (it != _textModels.end()) {
        return it->second;
      }
      return nullptr;
    }
    TextModel* FindTextModel(const std::wstring& filePath) const;
    void SetForegroundModel(TextModel* model);
    std::string GetForegroundModelId() { return _foregroundModel; }
    BackForwardViewSearch& GetBackForwardViewSearch() { return _backForwardSearch; }
  private:
    std::map<std::string, TextModel*> _textModels;
    std::string  _foregroundModel;
    BackForwardViewSearch  _backForwardSearch;
  };
}