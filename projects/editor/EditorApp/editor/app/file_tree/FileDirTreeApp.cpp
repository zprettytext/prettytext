#include "stdafx.h"
#include "FileDirTreeApp.h"
#include "editor/app/explorer/FileIconCache.h"
#include "editor/app/file_search/FileContentSearchApp.h"
#include "PrettyUtils/helper/ZwFileClipboard.h"


namespace editor_app {

FileDirTreeApp::~FileDirTreeApp()
{
  FileIconCache::Singleton().RemoveListener(_iconListener);
}

void FileDirTreeApp::InitView(element &parent) 
{
  _treeView = new element_ui::TreeView(this);
  auto dropdown = new  element_ui::dropdown_editbox(EditorAppControlId_FileDirSearch);
  dropdown->marginLeft(5.f);
  dropdown->marginRight(5.f);
  _treeView->flexShrink(1.0f);
  dropdown->init_view(&parent, "");
  parent.addChild(_treeView);



  _treeView->SetTreeData(&_treeData);

  // Shell file-type icons shared with the Explorer views. The cache calls back on the
  // UI thread when an icon was merged, guarded by this app's weak pointer.
  auto& icons = FileIconCache::Singleton();
  icons.SetScale(GetView()->get_scale());
  icons.RemoveListener(_iconListener);        // InitView may run again
  _iconListener = icons.AddListener(*this, [this] {
      if (nullptr != _treeView) GetView()->refresh(*_treeView);
  });

  ZwStringA folder("Double click open dir");
  element_ui::TreeDataClient *fileDirTreeClient = GetOriginTreeData().GetTreeDataClient();
  auto *pItem                                   = (element_ui::FileDirTreeItem *)_treeData.NewTreeItemEx(
      sizeof(element_ui::FileDirTreeItem) + folder.GetLength());

  pItem->Init(folder.c_str(), _treeView->GetItemHeight());

  pItem->SetType(element_ui::FileDirTreeItemType_Dir);
  GetOriginTreeData().InsertRootItemAfter(nullptr, pItem);
  GetOriginTreeData()._itemIter.Init(GetOriginTreeData().GetFirstRootItem(), 0);
  // OpenFolder(L"D:/work/prettytext", FALSE);

  GetView()->RegisterEventHandler(element_text_change, EditorAppControlId_FileDirSearch,
      [this](const event_para &p, event_out_para &, bool &h) {
          OnSearchTextChange(p.text);
          h = true;
      });

  GetView()->RegisterEventHandler(select_menu_item, EditorAppControlId_FileDirSearch,
      [this](const event_para &p, event_out_para &, bool &h) {
          FilerFileContent(p.text);
          h = true;
      });

  GetView()->RegisterEventHandler(key_press, EditorAppControlId_FileDirSearch,
      [this](const event_para &p, event_out_para &, bool &h) {
          switch (p.lp) {
              case (int64_t)key_code::enter:
              case (int64_t)key_code::kp_enter: {
                  std::string text;
                  p.ctx->view.GetControlValue(EditorAppControlId_FileDirSearch, text);
                  if (!FilerFileContent(text)) {
                      std::vector<element_ui::TreeBaseItem *> v;
                      _treeView->GetNoReferSelectItems(v);
                      if (!v.empty()) {
                          OpenItem(v[0]);
                      }
                  }
              } break;
              case (int64_t)key_code::up: _treeView->SelectNeighborItem(*p.ctx, FALSE); break;
              case (int64_t)key_code::down: _treeView->SelectNeighborItem(*p.ctx, TRUE); break;
          }
      });
}

bool FileDirTreeApp::Create(const EditorAppInitParas &paras)
  {
    _treeData.SetReferTree(new element_ui::TreeData(&_defaultFileDirTreeClient));
    _localFileSrc = new element_ui::LocalFileDirTreeDataSource(&_treeData);
    SetAppType(paras._appType);
    
    return true;
  }

  void FileDirTreeApp::OpenItem(element_ui::TreeBaseItem* pInItem)
  {
      ZwStringW buffer;
      GetOriginTreeData().GetFullPathW(pInItem, '\\', TRUE, buffer);

      if (PathFileExists(buffer.c_str()))
      {
          if (!PathIsDirectory(buffer.c_str()))
          {
              OpenFile(buffer.c_str());
          }
          else
          {
              pInItem->SwichExpanded(pInItem);
          }
      }
  }

  ZwReturn FileDirTreeApp::OnKeyDown(element_ui::TreeViewNotify& notifyItem)
  {
      ZwReturn zr = ZwReturn::ZwReturn_Fail;
      key_info *k = (key_info *)notifyItem._lParam;
      if (k->key == key_code::enter) {
          auto selItems = _treeView->GetSelItems();
          if (!selItems.empty()) {
              OpenItem(selItems[0]);
              return ZwReturn::ZwReturn_Success;
          }
      }
      return zr;
  }

  ZwReturn FileDirTreeApp::Notify(element_ui::TreeViewNotifyType notifyType, element_ui::TreeViewNotify& notifyItem)
  {
     if (!notifyItem._item && notifyType != element_ui::TreeViewNotifyType_KeyDown) return ZwReturn::ZwReturn_NullPtr;
     
     switch (notifyType)
     {
     case element_ui::TreeViewNotifyType_KeyDown:
       return OnKeyDown(notifyItem);
     case element_ui::TreeViewNotifyType_LButtonDown:
       if (notifyItem._hitTestPos == 1) {
           notifyItem._item->SwichExpanded(notifyItem._item);
       }
       break;

     case element_ui::TreeViewNotifyType_LButtonDoubleClick:
     {
       ZwStringW buffer;
       GetOriginTreeData().GetFullPathW(notifyItem._item->GetRealItem(), '\\', TRUE,buffer);

       if (GetOriginTreeData().GetFirstRootItem() == notifyItem._item->GetRealItem()) {
           TaskManager::Singleton().PostDiffStackTask([this] {
               std::wstring path;
               if (ZwSelectFolder(path)) {
                   OpenFolder(path.c_str(), TRUE);
               }
           });
       }
       else if (PathFileExists(buffer.c_str()))
       {
         if (!PathIsDirectory(buffer.c_str()))
         {
           OpenFile(buffer.c_str());
         }
         else
         {
           notifyItem._item->SwichExpanded(notifyItem._item);
         }
       }
     }
       break;

     case element_ui::TreeViewNotifyType_RButtonDown:
       OnContextMenu(notifyItem);
       break;

     case element_ui::TreeViewNotifyType_GetItemText:
       notifyItem._rc.left = (notifyItem._item->GetRealItem()->GetLevel() - 1) * 10.f + 32.f;
       //notifyItem.text = ((FileDirTreeItem*)notifyItem._item->GetRealItem())->_text;
       break;

       break;
     default:
       return ZwReturn::ZwReturn_Fail;
     }
    return ZwReturn::ZwReturn_Success;
  }

  bool FileDirTreeApp::RenameNote(element_ui::TreeBaseItem* item,const std::string &newText)
  {
      auto* pItem = (element_ui::FileDirTreeItem*)item->GetRealItem();
      ZwStringW buffer;
      GetOriginTreeData().GetFullPathW(pItem, '\\', FALSE, buffer);

      std::wstring oldPath(buffer);
      std::wstring newPath(buffer);
      oldPath += L"\\";
      newPath += L"\\";

      oldPath += ZW_UTF2W(pItem->_text);
      newPath += ZW_UTF2W(newText);
      if (MoveFile(oldPath.c_str(), newPath.c_str())) {
          if (!PathIsDirectory(oldPath.c_str())) {
              //pApp->OnRenameFile(oldPath.c_str(), newPath.c_str());
          }

          int newTextLen = newText.length();
          if (newTextLen > strlen(pItem->_text)) {

              auto* pNewItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().UpdateReallocItem(
                  pItem->GetRealItem(), sizeof(element_ui::FileDirTreeItem) + sizeof(wchar_t) * newTextLen);

              if (pNewItem)
              {
                  strcpy(pNewItem->_text, newText.c_str());
                  _treeView->InvalidateItemWidth(pNewItem);
                  if (item->IsReferItem()) {
                      item->SetReferItem(pNewItem);
                  }
                  _treeView->DoSelectItem(item, TRUE);
              }
          }
          else
          {
              auto* pTmp = (element_ui::FileDirTreeItem*)item->GetRealItem();
              strcpy(pTmp->_text, newText.c_str());
              _treeView->InvalidateItemWidth(pTmp);
          }
          return true;
      }
      return false;
  }

  element_ui::TreeData& FileDirTreeApp::GetOriginTreeData()
  {
    return _treeData;
  }

  void FileDirTreeApp::DrawTreeItem(context const& ctx, const element_ui::TreeViewNotify& notifyItem)
  {
    auto* pItem = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
    auto& fontMgr = DWriteFontMgr::Singleton();
    rect rc(notifyItem._rc);

    if (pItem->_childList && pItem->_childList->Size() > 0 && pItem->_childList->_childLogicHeight > 0) 
    {
      int val = pItem->IsExpanded() ? IcoFontIds::TriangleDown : IcoFontIds::TriangleRight;
    
      ctx.canvas.SetColor(rgb(190, 190, 190));
      fontMgr.DrawIcoFont(ctx, { rc.left + 2.f, rc.bottom - 1.f}, val);
    }

    const bool   isDir = pItem->GetType() == element_ui::FileDirTreeItemType_Dir;
    std::wstring caption(ZW_UTF2W(pItem->_text));

    // Shell icon of the node, same cache as the Explorer views: directories show the
    // folder icon, files the icon of their type. The root node resolves its icon from the
    // real path so a special folder (Desktop, Pictures, a volume) shows its own icon.
    constexpr float kTreeIconSize = 16.f;
    const float     iconTop = rc.top + (rc.height() - kTreeIconSize) * 0.5f;
    std::wstring    key;
    if (pItem->GetLevel() == 1 && PathIsDirectory(caption.c_str())) {
      key = FileIconCache::KeyForPath(caption);
    } else {
      key = FileIconCache::KeyFor(caption, isDir);
    }

    cycfi::elements::pixmap* shellIcon = FileIconCache::Singleton().Get(key);
    if (nullptr != shellIcon) {
      const extent size = shellIcon->size();
      ctx.canvas.DrawImage(*shellIcon, { 0, 0, size.x, size.y },
                           { rc.left + 11.f, iconTop,
                             rc.left + 11.f + kTreeIconSize, iconTop + kTreeIconSize });
    } else {
      // Glyph until the shell answers (and the placeholder for unknown types).
      const int glyph = isDir ? (pItem->IsExpanded() ? IcoFontIds::FolderOpen : IcoFontIds::Folder)
                              : IcoFontIds::File;
      ctx.canvas.SetColor(rgba(190, 190, 190, 190));
      fontMgr.DrawIcoFont(ctx, { rc.left + 12.5f, rc.bottom }, glyph);
    }

    element_ui::DrawTreeCaption(ctx, rc, rc.left + 28.f, pItem, caption, rgb(190, 190, 190));
  }

  rect FileDirTreeApp::GetItemDrawRegion(const element_ui::TreeViewNotify& notifyItem)
  {
    auto* pItem = (element_ui::FileDirTreeItem*)notifyItem._item->GetRealItem();
    return element_ui::TreeCaptionRegion(notifyItem, 28.f, std::wstring(ZW_UTF2W(pItem->_text)));
  }

  void FileDirTreeApp::OpenFolder(const wchar_t* szFolder, BOOL useCache)
  {
    if (_currentRootPath == szFolder) {
        return;
    }
    _dirChange.Remove(_currentRootPath);
    _currentRootPath = szFolder;

    ZWASSERT(szFolder);
    GetOriginTreeData().Reset();
    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_OPENFOLDERS, ZW_W2UTF(szFolder));

    wchar_t buffer[1024];
    wsprintf(buffer, L"%s\\.ztp", szFolder);
    BOOL bUseCache = FALSE;

    //if (false /*useCache*/) {
    //  if (INVALID_FILE_ATTRIBUTES != GetFileAttributes(buffer)) {
    //    wsprintf(buffer, L"%s\\.ztp\\dircache.dat", szFolder);
    //    if (INVALID_FILE_ATTRIBUTES != GetFileAttributes(buffer)) {
    //      GetOriginTreeData().LoadFromFile(buffer);
    //      bUseCache = TRUE;
    //    }
    //  }
    //  else {
    //    CreateDirectory(buffer, nullptr);
    //    SetFileAttributes(buffer, FILE_ATTRIBUTE_HIDDEN);
    //  }
    //}

    if (!bUseCache) {
      ZwStringA folder(ZW_W2UTF(szFolder));
      element_ui::TreeDataClient* fileDirTreeClient = GetOriginTreeData().GetTreeDataClient();
      auto* pItem = (element_ui::FileDirTreeItem*)_treeData.NewTreeItemEx(
        sizeof(element_ui::FileDirTreeItem) + folder.length());
      pItem->Init(folder.c_str(), _treeView->GetItemHeight());


      pItem->SetType(element_ui::FileDirTreeItemType_Dir);

      GetOriginTreeData().InsertRootItemAfter(nullptr, pItem);
      GetOriginTreeData()._itemIter.Init(GetOriginTreeData().GetFirstRootItem(), 0);


      _localFileSrc->SetRootPath(szFolder, GetOriginTreeData().GetFirstRootItem());
      _localFileSrc->_fileFind.DoFindEx();

      //wsprintf(buffer, L"%s\\.ztp\\dircache.dat", szFolder);
      //GetFileDirTree().SaveToFile(buffer);
    }

    _dirChange.Create(this, szFolder);

    _treeView->SetTreeData(&GetOriginTreeData());
    _treeView->DoSelectItem(GetOriginTreeData().GetFirstRootItem(), TRUE);
    _treeView->Invalid();
  }

  void FileDirTreeApp::OnContextMenu(element_ui::TreeViewNotify& notifyInfo)
  {
    auto* it = (element_ui::FileDirTreeItem*)notifyInfo._item->GetRealItem();
    if (it->GetLevel() == 1 && _currentRootPath.IsEmpty())
    {
      std::vector<std::string> items = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_OPENFOLDERS);
      if (items.empty()) {
        return;
      }

      basic_menu *menu = new basic_menu(_view, EditorAppNotify_ViewContextMenu);
      menu->owner_id(GetId());
      menu->set_text_menu(true);
    
      int id = 100;
      for (auto &folder : items) {
        menu->add_simple_menu_item(id++, folder);
      }

      
      basic_menu::show_menu(*_view, menu, notifyInfo._ptCursor, 600.f);
      menu->menu_item_click([this, items, it](const event_para &ep) {
       if (ep.lp >= 100 && (ep.lp - 100) < items.size()) {
          auto path = items[ep.lp - 100];
          _view->PostTask([this, path]() {
             OpenFolder(ZW_UTF2W(path).c_str(), FALSE);
          });
        }
      });
      return;
    }

    basic_menu *menu = new basic_menu(_view, EditorAppNotify_ViewContextMenu);
    menu->owner_id(GetId());
    menu->set_text_menu(true);
    menu->menu_width(80.f);
    
    if (it->GetLevel() == 1)
    {
        std::vector<std::string> items = EditorAppDb::Singleton().GetPropertyVector(PRETTYCACHE_OPENFOLDERS);
        if (!items.empty()) {
            menu->add_simple_menu_item(0, PR_STR(PR_STR_COMMON_OPEN_FOLDER));
            auto child_menui = new basic_menu(_view, 0, menu_position::bottom_right, false);
            child_menui->parent_id(menu->get_item(0)->GetId());
            child_menui->menu_width(600.f);
            int id = 100;
            for (auto &folder : items) {
                child_menui->add_simple_menu_item(id++, folder);
            }
            menu->get_item(0)->child_menu(child_menui);

            child_menui->menu_item_click([this, items, it](const event_para &ep) {
                if (ep.lp >= 100 && (ep.lp - 100) < items.size()) {
                    auto path = items[ep.lp - 100];
                    _view->PostTask([this, path]() { OpenFolder(ZW_UTF2W(path).c_str(), FALSE); });
                }
            });
        }
    }
   
    menu->add_simple_menu_item(1, PR_STR(PR_STR_COMMON_NEW_FILE));
    menu->add_simple_menu_item(2, PR_STR(PR_STR_COMMON_NEW_DIRECTORY));
    menu->add_spacer();
    menu->add_simple_menu_item(3, PR_STR(PR_STR_COMMON_OPEN_PATH));
    menu->add_simple_menu_item(4, PR_STR(PR_STR_COMMON_RENAME));
    menu->add_simple_menu_item(5, PR_STR(PR_STR_COMMON_DELETE));
    menu->add_simple_menu_item(6, PR_STR(PR_STR_COMMON_COPY_PATH));
    if (notifyInfo._item->GetType() != element_ui::FileDirTreeItemType_Dir) {
        menu->add_simple_menu_item(7, PR_STR(PR_STR_COMMON_SYSTEM_OPEN));
    }
    menu->add_simple_menu_item(8, PR_STR(PR_STR_COMMON_COPY_RELATIVE_PATH));

    basic_menu::show_menu(*_view, menu, notifyInfo._ptCursor, 300.f);

    element_ui::TreeBaseItem* treeItem = notifyInfo._item;
    menu->menu_item_click([this, it, treeItem](const event_para &p) {
      switch (p.lp) {
      case 1: // create file
      {
        auto dialog = new basic_dialog(_view);
        dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
            if (btn_id == common_control_ok && !text.empty()) {
                ZwStringW buffer;
                GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
                std::wstring path = buffer.c_str();
                if (it->GetType() != element_ui::FileDirTreeItemType_Dir) {
                    size_t pos = path.find_last_of(L"\\");
                    if (pos != std::wstring::npos) path = path.substr(0, pos);
                }
                path += L"\\";
                path += ZW_UTF2W(text);
                HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hFile != INVALID_HANDLE_VALUE) {
                    CloseHandle(hFile);
                    OpenFile(path.c_str());
                } else {
                    //GetPrettyEditorService()->ShowToolTip(L"Create file failed!", _treeView, 2000);
                }
            }
        });
        basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit, PR_STR(PR_STR_DLG_CREATE_FILE), "", {"new_file.txt", ""}});
        break;
      }
      case 2: // Create Directory
      {
        auto dialog = new basic_dialog(_view);
        dialog->dialog_item_click([this, it](int64_t btn_id, std::string &text) {
            if (btn_id == common_control_ok && !text.empty()) {
                ZwStringW buffer;
                GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
                std::wstring path = buffer.c_str();
                if (it->GetType() != element_ui::FileDirTreeItemType_Dir) {
                    size_t pos = path.find_last_of(L"\\");
                    if (pos != std::wstring::npos) path = path.substr(0, pos);
                }
                path += L"\\";
                path += ZW_UTF2W(text);
                CreateDirectoryW(path.c_str(), NULL);
            }
        });
        basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit, PR_STR(PR_STR_DLG_CREATE_DIRECTORY), "", {"new_folder", ""}});
        break;
      }
      case 3: // select file in explorer
      {
        _view->PostTask([this, it] {
          ZwStringW buffer;
          GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
          OpenFolderAndSelectFile(buffer.c_str());
        });
        break;
      }
      case 4: // rename
      {
        auto dialog = new basic_dialog(_view);
        dialog->dialog_item_click([this, treeItem](int64_t btn_id, std::string &text) {
            if (btn_id == common_control_ok && !text.empty()) {
                RenameNote(treeItem, text);
            }
        });
        basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit, PR_STR(PR_STR_DLG_RENAME), "", {it->_text, ""}});
        break;
      }
      case 5: // delete
      {
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
        std::wstring path = buffer.c_str();
        path.push_back(L'\0'); // Double null termination for SHFileOperation
        SHFILEOPSTRUCTW file_op = {};
        file_op.wFunc = FO_DELETE;
        file_op.pFrom = path.c_str();
        file_op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
        if (SHFileOperationW(&file_op) == 0 && !file_op.fAnyOperationsAborted) {
            _treeView->GetOriginTree()->DeleteItem(it);
            if (_treeView->IsDisplayReferTree()) {
                _treeView->GetReferTree()->DeleteItem(treeItem);
            }
            _treeView->Invalid();
        }
      } break;
      case 6: // copy path
      {
        ZwClipBoard clipBoard(_view->GetHostWindow());
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
        clipBoard.CopyToClipBoard(buffer.c_str(), buffer.GetLength());
      } break;
      case 7: // open with default program
      {
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
        ShellExecuteW(NULL, L"open", buffer.c_str(), NULL, NULL, SW_SHOWNORMAL);
      } break;
      case 8: 
      {
        ZwClipBoard clipBoard(_view->GetHostWindow());
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(it, '\\', TRUE, buffer);
        std::wstring fullPath = buffer;
        if (fullPath.find(_localFileSrc->_rootPath) == 0 && fullPath.length() > _localFileSrc->_rootPath.length()) {
            std::wstring relativePath = fullPath.substr(_localFileSrc->_rootPath.length() + 1);
            clipBoard.CopyToClipBoard(relativePath.c_str(), relativePath.length());
        } else {
            clipBoard.CopyToClipBoard(buffer.c_str(), buffer.GetLength());
        }
      } break;
      default: break;
      }
    });
  }

  void FileDirTreeApp::OpenSelItems()
  {
   /* std::vector<TreeBaseItem*> selItems;

    if (_treeView.GetNoReferSelectItems(selItems)) {
      ZwStringW buffer;
      for (unsigned i = 0; i < selItems.size(); i++) {
        GetOriginTreeData().GetFullPathW((FileDirTreeItem *)selItems[i], '\\', TRUE,buffer);
        if (!PathIsDirectory(buffer.c_str())) {
          OpenFile(buffer.c_str());
        }
      }
    }*/
  }

  void FileDirTreeApp::OpenFile(const wchar_t* lpszPath)
  {
    if (nullptr != lpszPath)
    {
      std::string path = ZW_W2UTF(lpszPath);

      // If the file is part of the active content search results, open it at the
      // first occurrence so the keyword is highlighted.
      int gotoOccur = -1;
      auto searchApp = dynamic_cast<FileContentSearchApp*>(
          AppImpl::Singleton().GetAppMgr().GetSpecialEditApp(EditorAppType_FileContentSearch));
      if (nullptr != searchApp && searchApp->HasSearchResult(lpszPath)) {
        gotoOccur = 0;
      }

      GetView()->PostTask([this, path, gotoOccur]() {
         event_para ep(EditorAppNotify_OpenFile, 0, gotoOccur);
         ep.text = path;
         GetView()->notify(ep);
      });
    }



     //if (!GetPrettyEditorService()->GetEditorClient()->SwitchToAppByPath(std::wstring(lpszPath))){
     
      /* auto paras = new PrettyTextAppInitParas(EditorApp_EDITOR, FILE_OPEN_FLAGS_SYNTAX);
       if (_fileDirStatus.GetStatus(ZwCommonStatus_FileContentSearch)) {
         paras->_flags |= FILE_OPEN_FLAGS_SEARCHFILE_OCCUR_POS;
         paras->_gotoSearchOccur = 0;
       }*/

      
    // }
  }

  int GetFileTypeKey(const wchar_t* pFileExt)
  {
    int ret = 0;
    for (int i = 1; pFileExt[i] != 0; i++)
    {
      ret = (ret << 16) + pFileExt[i];
    }
    return ret;
  }

  void FileDirTreeApp::AddFileType(wchar_t* pFileExt)
  {
    /* if (pFileExt) {
       int key = GetFileTypeKey(pFileExt);
       if (nullptr == _resoures.GetResource(key)) {
         SHFILEINFO info;
         if (SHGetFileInfo(pFileExt, FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
               SHGFI_SYSICONINDEX | SHGFI_ICON | SHGFI_USEFILEATTRIBUTES)) {

           ICONINFO icInfo = {0};
           if (!::GetIconInfo(info.hIcon, &icInfo)) {}

           BITMAP bitmap;
           GetObject(icInfo.hbmColor, sizeof(BITMAP), &bitmap);
           Gdiplus::Bitmap *pBitmap     = NULL;
           Gdiplus::Bitmap *pWrapBitmap = NULL;
           do {
             if (bitmap.bmBitsPixel != 32) {
               pBitmap = Gdiplus::Bitmap::FromHICON(info.hIcon);
             } else {
               pWrapBitmap = Gdiplus::Bitmap::FromHBITMAP(icInfo.hbmColor, NULL);
               if (!pWrapBitmap)
                 break;

               Gdiplus::BitmapData bitmapData;
               Gdiplus::Rect rcImage(0, 0, pWrapBitmap->GetWidth(), pWrapBitmap->GetHeight());
               pWrapBitmap->LockBits(
                 &rcImage, Gdiplus::ImageLockModeRead, pWrapBitmap->GetPixelFormat(), &bitmapData);
               pBitmap = new (Gdiplus::Bitmap)(bitmapData.Width, bitmapData.Height, bitmapData.Stride,
                 PixelFormat32bppARGB, (BYTE *)bitmapData.Scan0);
               pWrapBitmap->UnlockBits(&bitmapData);
             }
             _resoures.AddGdiplusBitmapResource(key, pBitmap);
           } while (0);
         } else {
           _resoures.AddNullResource(key);
         }
       }
     }*/
  }

  //Gdiplus::Bitmap *FileDirTreeView::GetFileTypeIcon(const wchar_t *pFileName)
  //{
  //  Gdiplus::Bitmap *hRet = NULL;
  //  wchar_t *pExt         = PathFindExtension(pFileName);
  //  int key               = GetFileTypeKey(pExt);
  //  if (pExt && wcslen(pExt) > 0) {
  //    hRet = _resoures.GetGdiplusBitmap(key);
  //    if (nullptr == hRet) {
  //      AddFileType(pExt);
  //      hRet = _resoures.GetGdiplusBitmap(key);
  //    }
  //  }
  //  /*if (!hRet) {
  //    hRet = _resoures.GetGdiplusBitmap(ZwNoteTreeViewResourceType_NoExt);
  //  }*/
  //  return hRet;
  //}

  void FileDirTreeApp::RefreshFolder(element_ui::TreeBaseItem* pItem)
  {
    /*if (!pItem)
      return;
    GetOriginTreeData()._status.UnSetStatus(TreeListData_Flag_DoModify_Callback | TreeListData_Flag_Display);

    pItem->DelAllChildItem();

    ZwStringW buffer;
    GetOriginTreeData().GetFullPathW(pItem, '\\', TRUE, buffer);

    _localFileSrc->SetRootPath(buffer.c_str(), pItem);
    _localFileSrc->_fileFind.DoFindEx();

    GetOriginTreeData()._status.SetStatus(TreeListData_Flag_DoModify_Callback | TreeListData_Flag_Display);
    GetOriginTreeData()._itemIter.Init(GetOriginTreeData().GetFirstRootItem(), 0);*/
  }

  bool FileDirTreeApp::FilerFileContent(const std::string& text)
  {
      if (text[0] != '/')
      {
          return false;
      }

      auto app = dynamic_cast<editor_app::FileContentSearchApp*>(
          editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));

      EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_NOTEAPP_CONTENT_FILTER, text, 10);

      FileSearchParas searchParas;
      searchParas.folder = ZW_W2UTF(_localFileSrc->_rootPath);
      searchParas.contentFilter = text.substr(1);
      searchParas.isStartContentSearchThread = true;
      searchParas.treeData = GetOriginTreeData().GetReferTree();
      app->SetSearchParas(searchParas);

      _treeView->SetTreeData(GetOriginTreeData().GetReferTree());

      _treeData.TraversalToReferTree([this, app](element_ui::TreeBaseItem* p) -> ZwReturn {

          auto* item = (element_ui::FileDirTreeItem*)p;
          if (element_ui::FileDirTreeItemType_Dir != item->GetType()) {
              if (item->IsVisable()) {
                  ZwStringW buffer;
                  _treeData.GetFullPathW(item, '\\', TRUE, buffer);
                  app->AddContentSearchPath(buffer, item);
                  return ZwReturn::ZwReturn_Fail;
              }
          }
          else if (strcmp(item->_text, ".git") == 0) {
              return ZwReturn::ZwReturn_Fail;
          }
          else if (item->GetLevel() == 1) {
            return ZwReturn::ZwReturn_Success;
          }

          return ZwReturn::ZwReturn_Fail;
          });

      app->EndInputFilePath();
      GetView()->refresh(*_treeView);
      event_para ep(EditorAppNotify_SetBottomTabViewSelectItem, 0, 0, 0);
      GetView()->notify(ep);
      return true;
  }

  bool FileDirTreeApp::GetRootFath(ZwStringW& buffer)
  {
    auto* ppItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().GetFirstRootItem();
    GetOriginTreeData().GetFullPathW(ppItem, '\\', TRUE, buffer);
    return true;
  }

  void FileDirTreeApp::OnSearchTextChange(const std::string& text)
  {
    if (text[0] == '/') return;

    if (text.length() > 0)
    {
      _treeView->SetTreeData(GetOriginTreeData().GetReferTree());

      BOOL wildcardmode = FALSE;
      if (std::string::npos != text.find('?') || std::string::npos != text.find('*'))
        wildcardmode = TRUE;

      GetOriginTreeData().TraversalToReferTree(
        [text,wildcardmode](element_ui::TreeBaseItem* p) -> ZwReturn {
          auto* item = (element_ui::FileDirTreeItem*)p;
          if (wildcardmode) {
            if (0 == rk_fnmatch(text.c_str(), item->_text, 0))
              return ZwReturn::ZwReturn_Success;
          }
          else {
            if (StrStrIA(item->_text, text.c_str()))
              return ZwReturn::ZwReturn_Success;
          }
          return ZwReturn::ZwReturn_Fail;
        });
    }
    else
    {
      _treeView->SetTreeData(&GetOriginTreeData());
    }
    //_hasPendingSearch = FALSE;
    GetView()->refresh(*_treeView);
  }

  void FileDirTreeApp::OnIdle(int64_t idleCnt)
  {
      _dirChange.OnIdle();
  }

  std::string FileDirTreeApp::GetItemXPath(element_ui::TreeBaseItem* item, bool isReferTree)
  {
      element_ui::TreeData& treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();

      return treeData.GetItemXPath(item, [](element_ui::TreeBaseItem* it) -> std::string {
          auto* pItem = (element_ui::FileDirTreeItem*)it;
          return pItem->_text;
          });
  }

  element_ui::TreeBaseItem* FileDirTreeApp::FindItemXPath(const std::string& path, bool isReferTree)
  {
      element_ui::TreeData& treeData = isReferTree ? *GetOriginTreeData().GetReferTree() : GetOriginTreeData();
      return treeData.FindItemXPath(path, [](element_ui::TreeBaseItem* it) -> std::string {
          auto* pItem = (element_ui::FileDirTreeItem*)it;
          return pItem->_text;
          });
  }

  void FileDirTreeApp::OnFileDirectoryChange(DirectoryChangeEventType type, const wchar_t* root, const std::wstring& path)
  {
      char buffer[1024];
      sprintf(buffer, "OnFileDirectoryChange type:%d path:%s\n", GetTickCount(), ZW_W2UTF(path).c_str());
      OutputDebugStringA(buffer);

      std::wstring filePath = root;
      filePath += L"\\";
      filePath += path;
      std::filesystem::path fpath(path);
      
      auto rootItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().GetFirstRootItem();
      if (!rootItem) return;

      std::string xPathRoot = rootItem->_text;
      std::string relativeXPath = FormatPathA(ZW_W2UTF(path));
      
      std::string fullXPath = xPathRoot + "/" + relativeXPath;

      switch (type)
      {
      case DirectoryChange_Created:
      case DirectoryChange_Modified:
      {
          auto item = (element_ui::FileDirTreeItem*)FindItemXPath(fullXPath);
          if (!item && PathFileExists(filePath.c_str()))
          {
              // Item does not exist in tree, add it
              std::vector<std::string> parts;
              SplitString(fullXPath, "/", parts);
              if (parts.size() < 2) return;

              std::string fileName = parts.back();
              std::string parentXPath = parts[0];
              for (size_t i = 1; i < parts.size() - 1; ++i) {
                  parentXPath += "/";
                  parentXPath += parts[i];
              }

              auto parentItem = (element_ui::FileDirTreeItem*)FindItemXPath(parentXPath);
              if (parentItem) {
                  element_ui::FileDirTreeItem* pNewItem =
                      (element_ui::FileDirTreeItem*)_treeData.GetOriginTree()->InsertNewItemAfter(parentItem,
                          sizeof(element_ui::FileDirTreeItem) + fileName.length());

                  pNewItem->Init(fileName.c_str(), _treeView->GetItemHeight());
                  if (PathIsDirectory(filePath.c_str()))
                  {
                      pNewItem->SetType(element_ui::FileDirTreeItemType_Dir);
                      element_ui::TreeBaseItem::SetExpanded(pNewItem, FALSE, FALSE);
                  }

                  element_ui::TreeBaseItem* insertItem = pNewItem;
                  if (_treeView->IsDisplayReferTree())
                  {
                      auto referParentItem = (element_ui::FileDirTreeItem*)FindItemXPath(parentXPath, true);
                      if (referParentItem)
                      {
                          insertItem = _treeData.GetReferTree()->InsertReferChain(pNewItem);
                      }
                  }
                  _treeView->Invalid();
              }
          }
          break;
      }
      case DirectoryChange_Deleted:
      {
          auto item = (element_ui::FileDirTreeItem*)FindItemXPath(fullXPath);
          if (item) {
              element_ui::TreeBaseItem* referItem = nullptr;
              if (_treeView->IsDisplayReferTree()) {
                  referItem = FindItemXPath(fullXPath, true);
              }

              _treeView->GetOriginTree()->DeleteItem(item);
              if (referItem) {
                  _treeView->GetReferTree()->DeleteItem(referItem);
              }
              _treeView->Invalid();
          }
          break;
      }
      }
  }

  void FileDirTreeApp::OnFileDirectoryRename(const wchar_t* root, const std::wstring& oldPath, const std::wstring& newPath)
  {
      auto rootItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().GetFirstRootItem();
      if (!rootItem) return;

      std::string xPathRoot = rootItem->_text;
      std::string oldRelativeXPath = FormatPathA(ZW_W2UTF(oldPath));
      std::string newRelativeXPath = FormatPathA(ZW_W2UTF(newPath));

      std::string fullOldXPath = xPathRoot + "/" + oldRelativeXPath;
      std::string fullNewXPath = xPathRoot + "/" + newRelativeXPath;

      auto item = (element_ui::FileDirTreeItem*)FindItemXPath(fullOldXPath);
      if (item) {
          std::vector<std::string> newParts;
          SplitString(fullNewXPath, "/", newParts);
          if (newParts.empty()) return;

          std::string newFileName = newParts.back();

          GetView()->PostTask([this, fullOldXPath, newFileName]() {
              auto itemToRename = (element_ui::FileDirTreeItem*)FindItemXPath(fullOldXPath);
              if (itemToRename) {
                  int newTextLen = newFileName.length();
                  if (newTextLen > strlen(itemToRename->_text)) {
                      auto* pNewItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().UpdateReallocItem(
                          itemToRename, sizeof(element_ui::FileDirTreeItem) + newTextLen);
                      if (pNewItem) {
                          strcpy(pNewItem->_text, newFileName.c_str());
                          _treeView->InvalidateItemWidth(pNewItem);
                          element_ui::TreeBaseItem* referItem = nullptr;
                          if (_treeView->IsDisplayReferTree()) {
                              referItem = FindItemXPath(fullOldXPath, true);
                              if (referItem) {
                                  referItem->SetReferItem(pNewItem);
                              }
                          }
                          _treeView->Invalid();
                      }
                  } else {
                      strcpy(itemToRename->_text, newFileName.c_str());
                      _treeView->InvalidateItemWidth(itemToRename);
                      _treeView->Invalid();
                  }
              }
          });
      } else {
          // If the old item wasn't found (maybe we just started monitoring), treat it as a newly created item
          OnFileDirectoryChange(DirectoryChange_Created, root, newPath);
      }
  }

  std::vector<std::wstring> FileDirTreeApp::GetDragPaths()
  {
      _dragOutPaths.clear();
      std::vector<std::wstring> paths;
      if (nullptr == _treeView) return paths;

      std::vector<element_ui::TreeBaseItem*> items;
      _treeView->GetNoReferSelectItems(items);   // resolves refer items to the real ones

      auto* rootItem = GetOriginTreeData().GetFirstRootItem();
      for (auto* item : items) {
          // The root row stands for the whole watched folder, which is never moved.
          if (nullptr == item || item == rootItem) continue;
          ZwStringW buffer;
          GetOriginTreeData().GetFullPathW(item, '\\', TRUE, buffer);
          if (PathFileExists(buffer.c_str())) {
              paths.push_back(buffer.StdString());
          }
      }
      // Remembered for OnDragFinished: after a move the rows whose file is gone must go, and
      // the directory watcher cannot be relied on for that (it is pumped from OnIdle, which
      // does not run while the OLE drag loop or another window holds the message queue).
      _dragOutPaths = paths;
      return paths;
  }

  element_ui::TreeBaseItem* FileDirTreeApp::GetDropTargetItem(
      element_ui::TreeBaseItem* hitItem, const std::vector<std::wstring>& paths)
  {
      // Rows of the filtered (search) tree are not laid out by folder, so a drop has no
      // meaningful target there.
      if (nullptr == hitItem || _treeView->IsDisplayReferTree()) return nullptr;

      auto* realItem = (element_ui::FileDirTreeItem*)hitItem->GetRealItem();

      element_ui::TreeBaseItem* dirItem = hitItem;
      if (element_ui::FileDirTreeItemType_Dir != realItem->GetType()) {
          dirItem = realItem->_ppParentItem;   // a file row means "into its folder"
      }
      if (nullptr == dirItem) return nullptr;

      ZwStringW buffer;
      GetOriginTreeData().GetFullPathW(dirItem->GetRealItem(), '\\', TRUE, buffer);
      const std::wstring dir(buffer.StdString());

      // Everything already lives in this folder: the drop would be skipped, so the cursor shows
      // "forbidden" instead of offering an operation that does nothing.
      if (AreAllInFolder(paths, dir)) return nullptr;

      // A folder cannot be moved into itself or into one of its own children.
      for (const auto& path : paths) {
          if (!PathIsDirectory(path.c_str())) continue;
          std::wstring src(path);
          while (!src.empty() && (src.back() == L'\\' || src.back() == L'/')) {
              src.pop_back();
          }
          if (_wcsicmp(dir.c_str(), src.c_str()) == 0) return nullptr;
          if (dir.size() > src.size() && 0 == _wcsnicmp(dir.c_str(), src.c_str(), src.size()) &&
              dir[src.size()] == L'\\') {
              return nullptr;
          }
      }
      return dirItem;
  }

  element_ui::TreeBaseItem* FileDirTreeApp::FindItemByPath(const std::wstring& path)
  {
      auto* rootItem = (element_ui::FileDirTreeItem*)GetOriginTreeData().GetFirstRootItem();
      if (nullptr == rootItem || path.empty()) return nullptr;

      ZwStringW rootW;
      GetOriginTreeData().GetFullPathW(rootItem, '\\', TRUE, rootW);
      const std::wstring root(rootW.StdString());
      if (path.size() <= root.size() + 1) return nullptr;

      const std::string rel = FormatPathA(ZW_W2UTF(path.substr(root.size() + 1)));
      return FindItemXPath(std::string(rootItem->_text) + "/" + rel);
  }

  void FileDirTreeApp::RescanFolder(element_ui::TreeBaseItem* folderItem)
  {
      if (nullptr == folderItem || nullptr == _localFileSrc || nullptr == _treeView) return;
      auto* realItem = folderItem->GetRealItem();
      if (nullptr == realItem) return;

      ZwStringW pathW;
      GetOriginTreeData().GetFullPathW(realItem, '\\', TRUE, pathW);
      if (pathW.IsEmpty()) return;

      // The selection is dropped first: its rows go away with the rebuild and a stale
      // pointer would be dereferenced by the next selection change.
      _treeView->ClearSelectItem(FALSE);

      const bool wasExpanded = FALSE != realItem->IsExpanded();
      element_ui::TreeBaseItem::SetExpanded(realItem, FALSE);
      realItem->DelAllChildItem();

      // SetRootPath only feeds the finder's queue, which DoFindEx drains; _rootPath itself
      // is informational (the copy-relative-path command reads it), so it is restored
      // directly instead of queueing a second scan.
      const std::wstring savedRoot(_localFileSrc->_rootPath);
      _localFileSrc->SetRootPath(pathW.c_str(), realItem);
      _localFileSrc->_fileFind.DoFindEx();
      _localFileSrc->_rootPath = savedRoot;

      if (wasExpanded) element_ui::TreeBaseItem::SetExpanded(realItem, TRUE);
      _treeView->Invalid();
  }

  bool FileDirTreeApp::OnDropFiles(element_ui::TreeBaseItem* targetDirItem,
                                   const std::vector<std::wstring>& paths, bool move)
  {
      if (nullptr == targetDirItem || nullptr == _treeView) return false;

      ZwStringW buffer;
      GetOriginTreeData().GetFullPathW(targetDirItem->GetRealItem(), '\\', TRUE, buffer);
      const std::wstring dir(buffer.StdString());
      if (dir.empty()) return false;

      if (!MoveOrCopyFiles(paths, dir, GetView()->GetHostWindow(), move)) return false;

      // The rows are updated here instead of waiting for the directory watcher: the watcher
      // reports a move inside the root as a rename, which only rewrites the caption and
      // would leave the row under its old parent.
      auto* targetReal = targetDirItem->GetRealItem();
      bool  rescan     = false;

      for (const auto& path : paths) {
          if (move) {
              auto* item = FindItemByPath(path);
              if (nullptr == item) {
                  // Already gone (or never shown): let the watcher/rescan settle it.
                  rescan = true;
                  continue;
              }
              auto* taken = element_ui::TreeBaseItem::TakeItem(item);
              if (nullptr == taken) {
                  rescan = true;
                  continue;
              }
              element_ui::TreeBaseItem::AddChildItem(taken, targetReal, nullptr, FALSE);
          }
          else if (PathIsDirectory(path.c_str())) {
              // A copied folder has no rows yet; its subtree has to be read from disk.
              rescan = true;
          }
      }

      if (rescan) {
          RescanFolder(targetDirItem);
      }
      element_ui::TreeBaseItem::SetExpanded(targetReal, TRUE);
      _treeView->DoSelectItem(targetDirItem, TRUE);
      _treeView->Invalid();
      return true;
  }

  void FileDirTreeApp::OnDragFinished(unsigned long effect)
  {
      if (nullptr == _treeView) {
          _dragOutPaths.clear();
          return;
      }

      // A move performed by an external target (the desktop, Explorer) took the files out of
      // this tree. The watcher reports it eventually, but not while the drag loop or another
      // window owns the message queue, so the rows are dropped here right away. A copy leaves
      // every path in place, and a cancelled drag does not touch them either.
      if (DROPEFFECT_MOVE == effect) {
          for (const auto& path : _dragOutPaths) {
              if (PathFileExists(path.c_str())) continue;
              // Rows are looked up by path: the file is gone, but the tree row is still there.
              if (auto* item = FindItemByPath(path)) {
                  _treeView->GetOriginTree()->DeleteItem(item);
              }
          }
          _treeView->Invalid();
      }
      _dragOutPaths.clear();
  }

std::any FileDirTreeApp::GetCmd(EditorAppGetCmd cmd)
  {
    switch (cmd) {
    case EditorAppGetCmd_GetFilePath:
        return std::wstring(_currentRootPath);
        break;
    }
    return std::any();
     
  }

  }
