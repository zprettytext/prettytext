#pragma once
#include "ElementUI/include/ElementUI.h"
#include "mvc/BaseApp.h"
#include "EditorApp/editor/app/common/CloundBase.h"

struct NotebookOp
{
    element_ui::FileDirTreeItem* realItem = nullptr;
    element_ui::FileDirTreeItem* referItem = nullptr;
    std::string               xpath;
    std::string               fileName;
    bool                      isDir = false;
    bool                      syncFile = false;
    bool                      syncCloud = false;
    bool                      syncTreeView = false;
    bool IsValid() { return realItem != nullptr; }
};

namespace editor_app {
  class EDITOR_APP_CLASS NotebookApp:public BaseApp
      ,public element_ui::TreeViewClient
  {
  public:
    NotebookApp(view* _view);
    std::string GetName() override { return "NotebookApp"; }
   
    bool Create(const EditorAppInitParas& paras) override;
    ZwReturn OnKeyDown(element_ui::TreeViewNotify& notifyItem);

    //ZwTreeViewClient
    void OnContextMenu(element_ui::TreeViewNotify& notifyInfo) override;
    ZwReturn Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify& notifyItem)  override;

    // File drag and drop. Dragging out only offers DROPEFFECT_COPY (the notebook is mirrored
    // to the cloud, so a move out of it would be undone by the next sync); dropping inside
    // moves the note and its cloud keys.
    std::vector<std::wstring> GetDragPaths() override;
    unsigned long GetDragEffects() override;
    element_ui::TreeBaseItem* GetDropTargetItem(element_ui::TreeBaseItem* hitItem,
                                                const std::vector<std::wstring>& paths) override;
    bool OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                     const std::vector<std::wstring>& paths, bool move) override;
    void OnDragFinished(unsigned long effect) override;

    void OpenItem(element_ui::TreeBaseItem* pInItem);

    void    DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem) override;
    rect    GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem) override;
    element_ui::TreeData& GetOriginTreeData();
    void OpenFolder(const wchar_t* szFolder, BOOL useCache);
    void OpenSelItems();
    void OpenFile(const wchar_t* lpszPath);
    void RefreshFolder(element_ui::TreeBaseItem* pItem);
    std::vector<std::pair<int, std::string>> GetTopMatchPaths(const std::string& pattern, int n);
    bool FilerFileContent(const std::string& searchText);
    bool GetRootFath(ZwStringW& buffer);
    void OnSearchTextChange(const std::string& text);
    void OnIdle(int64_t idleCnt) override;
    std::map<std::string, CloudFile> GetLocalNotebookFiles();
    void SyncNoteWithCloud();
    std::string GetItemXPath(element_ui::TreeBaseItem* item, bool isReferTree);
    element_ui::TreeBaseItem* FindItemXPath(const std::string& path, bool isReferTree = false);

    // In-place rename: opens an edit box on the item's caption instead of a
    // dialog. Enter commits, Esc or a click elsewhere ends the edit.
    void BeginRenameItem(element_ui::TreeBaseItem* item);
    void OnTreeScrolled() override;

    void ImplDeleteOp(NotebookOp& op);
    void ImplAddOp(NotebookOp& op);
    void ImplRenameOp(NotebookOp& op);
    // Moves `item` (and its subtree) into `targetDir`: local move, hash-cache and cloud key
    // migration, then the tree row is re-parented.
    void ImplMoveOp(element_ui::TreeBaseItem* item, element_ui::TreeBaseItem* targetDir);
    void SetNotebookOpItem(NotebookOp& op, element_ui::TreeBaseItem* item);
    void OnDeletePath(const std::wstring& path, bool syncCloud);
    void OnAddPath(const std::wstring& path, bool isDir, bool syncTreeView);
    void OnFileSaved(const std::wstring& path);

    std::wstring ConvertToXPath(const std::wstring& path);
    void InitView(element& parent) override;
    
  public:
    element_ui::TreeData         _treeData;
    element_ui::TreeView       *_treeView = nullptr;
    zwbind1<int, const wchar_t*> _findcallback;
    zwbind0<int> _findEndCallback;
    ZwStatus     _fileDirStatus;
    element_ui::DefaultFileDirTreeClient _defaultFileDirTreeClient;
    element_ui::LocalFileDirTreeDataSource* _localFileSrc = nullptr;
    int64_t _lastSyncFinishTime = 0;
    bool    _inSync = false;
    std::unique_ptr<ICloudObjectStorage> _cloudStorage;
    std::string _notePath;
    // Bumped by OpenFolder so a background scan that finishes late is ignored.
    std::atomic<uint64_t> _scanGeneration{0};
    // Rows whose paths are on the data object of the in-flight drag: an in-tree drop moves
    // these items (and their cloud keys) instead of resolving the paths back to rows.
    std::vector<element_ui::TreeBaseItem*> _dragSourceItems;

  private:
    class InlineRenameEditor;

    // Rect (view coordinates) of `item`'s caption. Empty when the row is not
    // fully inside the tree's viewport.
    rect RenameEditorRect(element_ui::TreeBaseItem* item);
    // Resolves the item being renamed by path, so a tree rebuild does not leave
    // a dangling pointer behind. Empty when it cannot be resolved.
    rect RenameEditorRectForEditing();
    void UpdateRenameEditor();
    void CancelRenameEditor();
    void OnRenameEditorFinished(InlineRenameEditor* editor, const std::string& name, bool commit);
    void ApplyRenameName(const std::string& name);

    InlineRenameEditor*       _renameEditor = nullptr;
    element_ui::TreeBaseItem* _renamingItem = nullptr;  // caption hidden while editing
    std::string               _renameXPath;
    bool                      _renameRefer = false;
  };
}