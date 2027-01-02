#include "stdafx.h"
#include <shellapi.h>
#include "LocalFileDirTreeDataSource.h"
#include "FileDirTreeClient.h"

namespace element_ui {
    LocalFileDirTreeDataSource::LocalFileDirTreeDataSource(TreeData* pTreeListData)
        :FileDirTreeDataSource(pTreeListData)
    {
        _fileNumber = 0;
        _fileFind._statusSearch.SetStatus(FILE_FIND_STATUS_RETURN_DIR | FILE_FIND_STATUS_IGNORE_SVNGITHG);
        _fileFind._findCallbackEx = std::bind(&LocalFileDirTreeDataSource::FindFileCallBack, this, std::placeholders::_1, std::placeholders::_2);
    }

    LocalFileDirTreeDataSource::~LocalFileDirTreeDataSource()
    {

    };

    intptr_t LocalFileDirTreeDataSource::FindFileCallBack(p_path_info& pathInfo, WIN32_FIND_DATA* pData)
    {
        if (_filterFn && !_filterFn(pathInfo, pData))
        {
            return TRUE;
        }

        ZwStringA pathName(ZW_W2UTF(pData->cFileName));
        int itemlen = (int)(sizeof(FileDirTreeItem) + pathName.length());
        FileDirTreeItem* pItem = (FileDirTreeItem*)_pTreeListData->NewTreeItemEx(itemlen);
        pItem->Init(pathName.c_str(), _pTreeListData->GetItemHeight());

        TreeBaseItem* pParent = (TreeBaseItem*)pathInfo.pData;
        if (!pParent->_childList)
        {
            pParent->_childList = _pTreeListData->GetItemList();
        }
        TreeBaseItem* ptItem = TreeBaseItem::InsertChildItemAfter(pParent, NULL, pItem, FALSE);

        if ((pData->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            TreeBaseItem::SetExpanded(pItem, FALSE);
            pItem->SetType(FileDirTreeItemType_Dir);
        }
        _fileNumber++;
        return (intptr_t)pItem;
    }

    void LocalFileDirTreeDataSource::SetRootPath(const wchar_t* szPath, void* pData)
    {
        _rootPath = szPath;
        _fileNumber = 0;
        _fileFind.AddDirEx(szPath, pData);
    }
}