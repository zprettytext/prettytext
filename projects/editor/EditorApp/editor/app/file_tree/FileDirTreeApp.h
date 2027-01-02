#pragma once
#include "PrettyUtils/base/io/ZwIocpDirectoryChanges.h"
#include "ElementUI/include/ElementUI.h"
#include "mvc/BaseApp.h"

namespace editor_app {
  class EDITOR_APP_CLASS FileDirTreeApp:public BaseApp,public element_ui::TreeViewClient,
      public ZwIocpDirectoryChangeClient
  {
  public:
    FileDirTreeApp(view* _view):BaseApp(_view),_treeData(&_defaultFileDirTreeClient)
      , _defaultFileDirTreeClient(&_treeData) 
    {
      
    }
    ~FileDirTreeApp() override;
    
    void InitView(element& parent) override;
    std::string GetName() override { return "FileDirTreeApp"; }
    bool Create(const EditorAppInitParas& paras) override;
    void OpenItem(element_ui::TreeBaseItem* pInItem);
    ZwReturn OnKeyDown(element_ui::TreeViewNotify& notifyItem);

    //ZwTreeViewClient
    void OnContextMenu(element_ui::TreeViewNotify& notifyInfo) override;
    ZwReturn Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify& notifyItem)  override;

    // File drag and drop: dragging the selection out (Explorer, other apps) and dropping
    // files from anywhere onto a folder row.
    std::vector<std::wstring> GetDragPaths() override;
    element_ui::TreeBaseItem* GetDropTargetItem(element_ui::TreeBaseItem* hitItem,
                                                const std::vector<std::wstring>& paths) override;
    bool OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                     const std::vector<std::wstring>& paths, bool move) override;
    void OnDragFinished(unsigned long effect) override;

    bool RenameNote(element_ui::TreeBaseItem* item, const std::string& newText);

    void    DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem) override;
    rect    GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem) override;
    element_ui::TreeData& GetOriginTreeData();
    void OpenFolder(const wchar_t* szFolder, BOOL useCache);
    void OpenSelItems();
    void OpenFile(const wchar_t* lpszPath);
    void AddFileType(wchar_t* pFileExt);
    void RefreshFolder(element_ui::TreeBaseItem* pItem);
    bool FilerFileContent(const std::string& text);
    bool GetRootFath(ZwStringW& buffer);
    void OnSearchTextChange(const std::string& text);
    void OnIdle(int64_t idleCnt) override;

    std::string GetItemXPath(element_ui::TreeBaseItem* item, bool isReferTree);
    element_ui::TreeBaseItem* FindItemXPath(const std::string& path, bool isReferTree = false);

    void OnFileDirectoryChange(DirectoryChangeEventType type, const wchar_t* root, const std::wstring& path) override;
    void OnFileDirectoryRename(const wchar_t* root, const std::wstring& oldPath, const std::wstring& newPath) override;

    // Row showing `path` on disk, or nullptr when the tree does not show it.
    element_ui::TreeBaseItem* FindItemByPath(const std::wstring& path);
    // Rebuilds the children of `folderItem` from disk. Used after a copy: moved rows carry
    // their subtree along, a copied folder has to be read again.
    void RescanFolder(element_ui::TreeBaseItem* folderItem);


    std::any GetCmd(EditorAppGetCmd cmd) override;

  public:
    element_ui::TreeData         _treeData;
    element_ui::TreeView        *_treeView = nullptr;
    zwbind1<int, const wchar_t*> _findcallback;
    zwbind0<int> _findEndCallback;
    ZwStatus     _fileDirStatus;
    element_ui::DefaultFileDirTreeClient _defaultFileDirTreeClient;
    element_ui::LocalFileDirTreeDataSource* _localFileSrc = nullptr;
    ZwStringW              _currentRootPath;
    ZwIocpDirectoryChanges _dirChange;
    // FileIconCache listener id (UI thread callback that repaints the tree).
    int64_t                _iconListener = 0;
    // Paths put on the data object by the drag in flight. Used after a move to drop the rows
    // whose file is gone, without waiting for the directory watcher (which does not run while
    // the drag loop or another window owns the message queue).
    std::vector<std::wstring> _dragOutPaths;
  };
}
