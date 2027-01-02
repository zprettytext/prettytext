#pragma once
#include "FileDirTreeDataSource.h"
#include "TreeData.h"
#include "TreeItemIterator.h"

namespace element_ui {

  enum FileDirTreeItemType {
    FileDirTreeItemType_File,
    FileDirTreeItemType_Dir,
    FileDirTreeItemType_Disk,
    FileDirTreeItemType_Repo,
    FileDirTreeItemType_Branch,
    FileDirTreeItemType_Add,
    FileDirTreeItemType_Modify,
    FileDirTreeItemType_Delete,
  };
  enum FileDirTreeItemFlag {
    FileDirTreeItemFlag_Index = 1 << 8,
    FileDirTreeItemFlag_UnTracked = 1 << 9,
    FileDirTreeItemFlag_Label = 1 << 10,
  };

  class ELEMENTUI_CLASS FileDirTreeItem : public TreeBaseItem
  {
  public:
    char _text[1];
    void Init(const char* szText, float itemHeight)
    {
      SetHeight(itemHeight);
      if (szText) {
        strcpy_s(_text, MAX_PATH, szText);
      }
      _flags |= TREEITEM_SATTUS_CAN_BESECLECT;
    }
  };

  class ELEMENTUI_CLASS DefaultFileDirTreeClient :public TreeDataClient
  {
  public:
    DefaultFileDirTreeClient(TreeData* fileDirTreeClient) :fileDirTreeData_(fileDirTreeClient) {}
    const char* GetItemText(const TreeBaseItem* ppItem) override;
    bool CheckDragToNewParent(TreeBaseItem* ppItem, TreeBaseItem*& parent) override;
    void OnAfterDragItem(TreeBaseItem* ppItem, TreeBaseItem* parent)  override {}
    int  ItemHitTest(const TreeViewNotify& notifyItem) override;
    void OnNewItem(TreeBaseItem* ppItem) override;
  private:
    TreeData* fileDirTreeData_ = nullptr;
  };
}
