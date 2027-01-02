#pragma  once
#include "PrettyUtils\base\algorithm\ZwIndexDoubleList.h"
#include "ElementUI/include/ElementUI.h"

namespace editor_app {
#pragma warning(push)  
#pragma warning(disable:4200)  
  typedef struct _tagSearchFileInfoItem:element_ui::ListItemBase {
    int                 _find_count;
    unsigned            _file_size;
    FILETIME            _modify_time;
    int                 _fileNameOffset;
    bool                _isDir;

    wchar_t             _path[0];
  } search_file_info_item;
#pragma warning(pop)

  class SearchFileList
  {
  public:
    SearchFileList();
    virtual ~SearchFileList() {}
    void    Reset();
    void    OnFindFile(search_file_info_item* pItem, int itemLen);
    int     UpdateFileList(BOOL forceUpdate = FALSE);
    int     cbListOrder(int nType, search_file_info_item* p1, search_file_info_item* p2);
  public:
    ZwIndexDoubleList<search_file_info_item>              _orderFileList;
  public:
    zwbind1<void, wchar_t*>            _cbOpenFile;
    DWORD                              _dwLastUpdateTick = 0;
    std::wstring                       _curSearchPath;
  private:
    int                               _curFlashItem = 0;
  private:

  };
}