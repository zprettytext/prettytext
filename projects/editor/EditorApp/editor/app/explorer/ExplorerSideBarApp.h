#pragma once
// ---------------------------------------------------------------------------
// ExplorerSideBarApp - sidebar view that hosts the Explorer tree and its
// local filter box (same shape as the other sidebar tree views).
//
// The tree only enumerates folders: selecting a node drives the list in the body
// app (ExplorerApp) through ExplorerModel, and the box above the tree
// filters the nodes that are already loaded. Neither the tree nor its box ever
// queries the search index.
// ---------------------------------------------------------------------------
#include "ExplorerModel.h"

namespace editor_app {

class ExplorerBox;   // dropdown_editbox exposing its edit box for the hint

class ExplorerSideBarApp : public BaseApp,
                              public element_ui::TreeViewClient,
                              public ExplorerModel::Observer
{
public:
    explicit ExplorerSideBarApp(view* view_);
    ~ExplorerSideBarApp() override;

    std::string GetName() override { return "ExplorerSideBarApp"; }
    bool        Create(const EditorAppInitParas& paras) override;
    void        InitView(element& parent) override;

    // TreeViewClient
    ZwReturn Notify(element_ui::TreeViewNotifyType notifyType,
                    element_ui::TreeViewNotify& notifyItem) override;
    void     OnContextMenu(element_ui::TreeViewNotify& notifyItem) override;
    void     DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem) override;
    rect     GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem) override;
    // Full path of the node (the caption is only a leaf name or a drive label).
    std::string GetItemTooltip(element_ui::TreeBaseItem* item) override;

    // File drag and drop: dragging a folder out to Explorer/other apps, and dropping files
    // onto a folder node (the shell performs the move/copy).
    std::vector<std::wstring> GetDragPaths() override;
    element_ui::TreeBaseItem* GetDropTargetItem(element_ui::TreeBaseItem* hitItem,
                                                const std::vector<std::wstring>& paths) override;
    bool OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                     const std::vector<std::wstring>& paths, bool move) override;
    void OnDragFinished(unsigned long effect) override;

    // ExplorerModel::Observer
    void OnSearchTreeChanged() override;
    void OnSearchTreeRefreshed() override;
    void OnSearchStateChanged(int state) override;
    void OnSearchRevealItem(element_ui::TreeBaseItem* item) override;

private:
    void UpdateHint();
    // Asks for a directory or file path and pins it to the favourites group.
    void PromptAddFavoritePath();
    // False (with an error tip) when the clicked node is a favourite whose target
    // no longer exists on disk.
    bool CheckFavoriteTarget(element_ui::TreeBaseItem* item);
    // Draws a tree caption, highlighting the sidebar filter (never the query).
    void DrawItemCaption(context const& ctx, const rect& rc, element_ui::TreeBaseItem* item,
                         std::wstring& caption);

    element_ui::TreeView* _treeView = nullptr;
    ExplorerBox*       _searchBox = nullptr;
    // Paths put on the data object by the drag in flight, used by OnDragFinished to tell
    // whether the drop actually removed them from disk.
    std::vector<std::wstring> _dragOutPaths;
    // FileIconCache listener id (UI thread callback that repaints the tree).
    int64_t               _iconListener = 0;
};

} // namespace editor_app
