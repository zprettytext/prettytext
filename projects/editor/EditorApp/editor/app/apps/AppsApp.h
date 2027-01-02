#pragma once
#include "ElementUI/include/ElementUI.h"
#include "mvc/BaseApp.h"
#include "EditorApp/editor/app/common/CloundBase.h"
#include "AppsData.h"
#include "AppsPlane.hpp"

struct AppsInfo
{
    std::string url;
    std::string description;
    std::unique_ptr<pixmap> icon;
    int openIndex  = 0;
    int useCount   = 0;
    bool multiInst = false;
};

class AppsTreeItem : public element_ui::TreeBaseItem
{
  public:
    std::unique_ptr<AppsInfo> _appsInfo;
    char _text[1];
    void Init(const char *szText, float itemHeight)
    {
        SetHeight(itemHeight);
        if (szText) {
            strcpy_s(_text, MAX_PATH, szText);
        }
        _flags |= element_ui::TREEITEM_SATTUS_CAN_BESECLECT;
    }
};

struct AppsOp
{
    AppsTreeItem* realItem = nullptr;
    AppsTreeItem* referItem = nullptr;
    std::unique_ptr<AppsInfo> appsInfo;
    std::string               xpath;
    std::string               parentXpath;
    std::string               fileName;
    bool                      isDir = false;
    bool IsValid() { return realItem != nullptr; }
};



namespace editor_app {
  class EDITOR_APP_CLASS AppsApp:public BaseApp
      ,public element_ui::TreeViewClient,public  element_ui::TreeDataClient
  {
  public:
    AppsApp(view* _view);
    std::string GetName() override { return "AppsApp"; }
   
    bool Create(const EditorAppInitParas& paras) override;

    //ZwTreeViewClient
    void OnContextMenu(element_ui::TreeViewNotify& notifyInfo) override;
    ZwReturn Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify& notifyItem)  override;

    void OpenItem(element_ui::TreeBaseItem* pInItem);

    void DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem) override;
    rect GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem) override;

    //element_ui::TreeDataClient
    const char *GetItemText(const element_ui::TreeBaseItem *ppItem) override;
    bool CheckDragToNewParent(element_ui::TreeBaseItem *ppItem, element_ui::TreeBaseItem *&parent) override;
    void OnAfterDragItem(element_ui::TreeBaseItem *ppItem, element_ui::TreeBaseItem *parent) override {}

    // Apps drag through the regular OLE file-drop path with apps:// pseudo-paths.
    std::vector<std::wstring> GetDragPaths() override;
    unsigned long GetDragEffects() override;
    element_ui::TreeBaseItem *GetDropTargetItemAt(element_ui::TreeBaseItem *hitItem,
        const std::vector<std::wstring> &paths, const rect &hitRect, const point &ptr) override;
    bool OnDropFilesAt(element_ui::TreeBaseItem *targetDirItem,
        const std::vector<std::wstring> &paths, bool move,
        const rect &hitRect, const point &ptr) override;
    int ItemHitTest(const element_ui::TreeViewNotify &notifyItem) override;
    void OnNewItem(element_ui::TreeBaseItem *ppItem) override;


    element_ui::TreeData& GetOriginTreeData();
    void LoadApps();
    void OpenSelItems();
    void RefreshFolder(element_ui::TreeBaseItem* pItem);
    std::vector<std::pair<int, std::string>> GetTopMatchApps(const std::string& pattern, int n);
    bool GetRootFath(ZwStringW& buffer);
    void OnSearchTextChange(const std::string& text);
    void OnIdle(int64_t idleCnt) override;
    void SyncNoteWithCloud();
    std::string GetItemXPath(element_ui::TreeBaseItem* item, bool isReferTree);
    element_ui::TreeBaseItem* FindItemXPath(const std::string& path, bool isReferTree = false);

    void ImplDeleteOp(AppsOp& op);
    void ImplAddOp(AppsOp& op);
    void ImplRenameOp(AppsOp& op);
    void SetNotebookOpItem(AppsOp& op, element_ui::TreeBaseItem* item);

    std::wstring ConvertToXPath(const std::wstring& path);
    void InitView(element& parent) override;
    

    void ShowPlane();
    void HidePlane();
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;

  public:
    element_ui::TreeData         _treeData;
    AppsData                  _dataMgr;
    element_ui::TreeView       *_treeView = nullptr;
    zwbind1<int, const wchar_t*> _findcallback;
    zwbind0<int> _findEndCallback;
    ZwStatus     _fileDirStatus;
    int64_t _lastSyncFinishTime = 0;
    bool    _inSync = false;
    std::unique_ptr<ICloudObjectStorage> _cloudStorage;
    std::unique_ptr <AppsPlane>          _appsPlane;
  };
}