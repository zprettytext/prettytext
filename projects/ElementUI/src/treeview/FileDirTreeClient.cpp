#include "stdafx.h"
#include "FileDirTreeClient.h"

namespace element_ui {

  const char* DefaultFileDirTreeClient::GetItemText(const TreeBaseItem* ppItem)
  {
    if (nullptr == ppItem)
    {
      return nullptr;
    }
    return ((FileDirTreeItem*)ppItem)->_text;
  }

  void DefaultFileDirTreeClient::OnNewItem(TreeBaseItem* ppItem)
  {
    ((FileDirTreeItem*)ppItem)->Init(nullptr, 0);
  }

  bool DefaultFileDirTreeClient::CheckDragToNewParent(TreeBaseItem* ppItem, TreeBaseItem*& parent)
  {
    ZWASSERT(fileDirTreeData_ != nullptr);

    TreeBaseItem* p1 = ppItem;
    TreeBaseItem* p2 = parent;
    if (FileDirTreeItemType_Dir != p2->GetType()) {
      p2 = (TreeBaseItem*)p2->_ppParentItem;
      p2->SetExpanded(p2, TRUE);
    }

    ZwStringW src;
    ZwStringW dst;

    fileDirTreeData_->GetFullPathW(p1, '\\', TRUE, src);
    fileDirTreeData_->GetFullPathW(p2, '\\', TRUE, dst);

    std::wstring dstPath(dst);
    if (p2 != parent) {
      dstPath.append(L"\\");
      dstPath.append(ZW_UTF2W(GetItemText(p1)));
    }

    if (dstPath.compare(src.StdString()) == 0) {
      return false;
    }

    TreeBaseItem* sameItem = nullptr;
    FileDirTreeItem* realp1 = (FileDirTreeItem*)ppItem;
    parent->GetTreeData()->FilterOneItem(
      parent,
      [realp1, this, &sameItem](TreeBaseItem* p) {
        if (!p->GetChildList()) {
          FileDirTreeItem* tmpItem = (FileDirTreeItem*)p->GetRealItem();
          if (strcmp(tmpItem->_text, realp1->_text) == 0) {
            sameItem = p;
            return ZwReturn::ZwReturn_ExitRecur;
          }
        }

        return ZwReturn::ZwReturn_Success;
      },
      false, false);

    PrettyBuffer moveBuffer;
    moveBuffer.Init(4096);
    wcscpy_s(moveBuffer.WCharData(), moveBuffer.Size() / sizeof(wchar_t), src.c_str());

    parent = p2;
    SHFILEOPSTRUCT FileOp = { 0 };
    FileOp.fFlags = FOF_NOCONFIRMMKDIR;
    FileOp.pFrom = moveBuffer.WCharData();
    FileOp.pTo = dst.c_str();
    FileOp.wFunc = FO_MOVE;
    int ret = SHFileOperation(&FileOp);
    ret = (ret == 0 && !PathFileExists(src.c_str()));
    if (ret != 0) {
      sameItem->TakeItem(sameItem);
    }

    return ret;
  }

  int DefaultFileDirTreeClient::ItemHitTest(const TreeViewNotify& notifyItem)
  {
    if (notifyItem._ptCursor.x - notifyItem._rc.left <= 18.f)
    {
      return 1;
    }

    return 0;
  }
}

