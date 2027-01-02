#pragma once
#include "FileSearchView.h"
#include "SearchFileList.h"

namespace editor_app {
  class EDITOR_APP_CLASS FileSearchApp:public BaseApp,public element_ui::ListViewClient
  {
  public:
    intptr_t FindFileCallBack(std::wstring& path, WIN32_FIND_DATA* pData, int curFileNumber);
    FileSearchApp(view* _view);
    ~FileSearchApp();
    std::string GetName() override { return "FileSearchApp"; }
    void InitView(element& parent) override;
    void OnIdle(int64_t idleCnt) override;
    void OnViewReady() override;
    bool Create(const EditorAppInitParas& paras) override;
    bool OnClickSearch(const event_para& p);
    void DrawListItem(context const& ctx, int column,rect rc,const element_ui::ListItemBase* item) override;
    void OnNotify(const event_para& p, element_ui::ListItemBase* item) override;
    std::string GetToottipText(int column, const element_ui::ListItemBase* item) override;
    int CompareItem(int column, const element_ui::ListItemBase* item1, const element_ui::ListItemBase* item2) override;
  private:
    void OnSearchEnd();
    void PullSearchCacheBuffer();
  public:
    std::unique_ptr<FileSearchView> _searchView;
    std::unique_ptr<element_ui::ListData> _listData;
    element_ui::ListView *_listView = nullptr;
 

    std::unique_ptr<ZwBlockBuffer> _filePathCache;
    std::vector<std::wstring>      _filterPaths;
    ZwFileFind				       _fileFinder;
    std::future<int>     _fileSearchTask;
    int _searchFileCount           = 0;
    int _searchResultCount         = 0;
    bool            _isFileContentSearch = false;
    bool            _isInSearch = false;
   
  };
}