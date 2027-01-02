#pragma once
namespace element_ui {
  class TreeData;
  class ELEMENTUI_CLASS FileDirTreeDataSource
  {
  public:
	TreeData* _pTreeListData;
  public:
	virtual ~FileDirTreeDataSource() {}
	FileDirTreeDataSource(TreeData* pTreeListData) { _pTreeListData = (TreeData*)pTreeListData; }
  };
}