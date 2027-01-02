#pragma once
#include "FileDirTreeDataSource.h"
namespace element_ui {

  class TreeBaseItem;
  class TreeDataClient;
  class ELEMENTUI_CLASS LocalFileDirTreeDataSource :public FileDirTreeDataSource
  {
  public:
    ZwFileFind                  _fileFind;
    int                         _fileNumber;
    TreeDataClient* _fileDirTreeClient = nullptr;
    std::function<bool(p_path_info& pathInfo, WIN32_FIND_DATA* pData)>_filterFn;
    std::wstring _rootPath;
  public:
    LocalFileDirTreeDataSource(TreeData* pTreeListData);
    ~LocalFileDirTreeDataSource();

    intptr_t FindFileCallBack(p_path_info& pathInfo, WIN32_FIND_DATA* pData);
    void SetRootPath(const wchar_t* szPath, void* pData);
  };
}