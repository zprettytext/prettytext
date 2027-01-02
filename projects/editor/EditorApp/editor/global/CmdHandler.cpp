#include "stdafx.h"
#include <Shellapi.h>
#include "CmdHandler.h"
//#include "PrettyUtils/base/io/ZwPipeOpen.h"
#include "editor/app/search/ViewSearchApp.h"

namespace editor_app {

  void OnCommandCopy(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnCopyCmd();
  }

  void OnCommandHeight(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnHeightLightCmd();
  }

  void OnCommandUnHeight(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnUnHeightLightCmd();
  }

  void OnCommandPaste(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnPasteCmd(false);
  }
  void OnCommandCut(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnCutCmd();
    //ZwCaretTrace::SingleInstance().BackwardCaret();
  }
  void OnCommandSelectAll(EditorApp* editorApp)
  {
    editorApp->GetEditView()->GetSelection().SelectAll();
  }

  void OnCommandSave(EditorApp *editorApp)
  {
      editorApp->Invoke(EditorAppCmd_Savefile, {});
  }

  void OnCommandSelectStart(EditorApp* editorApp)
  {
    editorApp->GetEditView()->GetSelection().OnSetSelStart();
  }

  void OnCommandPasteHtml(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnPasteCmd(true);
  }

  void OnCommandEnableAutoReload(EditorApp *editorApp)
  {
    editorApp->GetEditView()->_viewAttri.SetStatus(EditorAppAttri_AutoReload);
  }

  void OnCommandDisableAutoReload(EditorApp *editorApp)
  {
    editorApp->GetEditView()->_viewAttri.UnSetStatus(EditorAppAttri_AutoReload);
  }


  void OnCommandStepForward(EditorApp* editorApp)
  {
    editorApp->GetEditModel()->ForwardRestoreOneEditRecord();
  }

  void OnCommandStepBackward(EditorApp* editorApp)
  {
    editorApp->GetEditModel()->BackwardRestoreOneEditRecord();
  }

  void OnCommandAutoWrapper(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnCmdAutoWrapper();
  }

  void OnCommandUnAutoWrapper(EditorApp* editorApp)
  {
    editorApp->GetEditView()->_lineHandler.OnCmdAutoWrapper();
  }

  void OnCommandSearchPrev(EditorApp* editorApp)
  {
    //ZwEditorSearchServiceImpl::GetBackForwardViewSearch().SearchPrev(editorApp, ZwEditorImpl::SingleInstance()._editorClient->GetSearchText(),0);
  }


  void OnCommandSearchNext(EditorApp* editorApp)
  {
    //ZwEditorSearchServiceImpl::GetBackForwardViewSearch().SearchNext(editorApp, ZwEditorImpl::SingleInstance()._editorClient->GetSearchText(),0);
  }

  void OnCommandReloadFile(EditorApp* editorApp)
  {
    editorApp->GetEditModel()->ReloadFile(editor_model::FILE_ENCODE_NONE);
  }


  void OnCommandBackwardCaret(EditorApp* editorApp)
  {
    //ZwCaretTrace::SingleInstance().BackwardCaret();
  }

  void OnCommandForwardCaret(EditorApp* editorApp)
  {
    //ZwCaretTrace::SingleInstance().ForwardCaret();
  }

  void OnAddTabIntent(EditorApp* editorApp)
  {
    //editorApp->_textlines.IndentSelectRegion(FALSE);
  }

  void OnDecTabIntent(EditorApp* editorApp)
  {
    //editorApp->_textlines.IndentSelectRegion(TRUE);
  }

  void OnConcelSearchDisplay(EditorApp* editorApp)
  {
      auto app = dynamic_cast<editor_app::ViewSearchApp*>(editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
      if (nullptr != app)
      {
          app->CancelSearch();
      }
  }

  void OnSearchSelectText(EditorApp* editorApp)
  {
    if (nullptr != editorApp) {
      editorApp->SearchSelectText();
    }
  }

  void OnCommandReplace(EditorApp* editorApp)
  {
    if (nullptr == editorApp) {
      return;
    }
    auto app = dynamic_cast<editor_app::ViewSearchApp*>(
        editor_app::AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
    if (nullptr != app) {
      app->ShowSearchPlane(editorApp->GetEditorView()->get_region(), editorApp->GetEditorView()->GetId());
      // from_code: focus for typing without opening the suggestion list (only
      // from_click emits get_focus). A real click on the box reports get_focus
      // itself (search_editbox::click).
      editorApp->GetView()->set_focus(EditorAppControlId_ViewSearch, element::from_code);
    }
  }

  void OnCommandAddNote(EditorApp* editorApp)
  {
    //editorApp->_textlines.AddNote(TRUE);
  }

  void OnCommandDelNote(EditorApp* editorApp)
  {
    //editorApp->_textlines.AddNote(FALSE);
  }


  void OnCommandCompile(EditorApp* editorApp)
  {
    //editorApp->_pModel->_editLanguage.OnCommandCompile();
  }

  void OnCommandRun(EditorApp* editorApp)
  {
    //editorApp->_pModel->_editLanguage.OnCommandRun();
  }

  static BOOL ExecFormatViewCmd(EditorApp* editorApp, wchar_t* command, ZwBuffer& bufferStdout)
  {
    /*editorApp->_pModel->SaveToFile(NULL);
    ZwPipeOpen pipOpen;
    pipOpen.SetCommand(command);


    ZwBuffer bufferStdErrOut(8192);
    DWORD processExitCode = 0;

    if (!pipOpen.CreateChildProcessReadPipe(bufferStdout, bufferStdErrOut, processExitCode) ||
        processExitCode != 0) {
      ZwEditorImpl::SingleInstance()._editorClient->SendTextToGenerateOutput(bufferStdErrOut.GetData(), bufferStdErrOut.GetLength());
      return FALSE;
    }*/

    return TRUE;
  }


  static BOOL NodejsPipeFormatView(EditorApp* editorApp, PrettyBuffer& out_buffer)
  {
    //PrettyBuffer base_buffer;
    ////editorApp->_pModel->SaveToBuffer(base_buffer);

    //ZwNamePipe pipe;
    //ZwStringA langName(editorApp->_pModel->_editLanguage.GetLanguage());


    //if (!pipe.Open(L"\\\\.\\pipe\\mypipe", TRUE)) {
    //  return 0;
    //}

    //int outLen    = 0;
    //int readBytes = 0;

    //pipe.Write(langName.GetBuffer(), (int)langName.GetLength());
    //pipe.Write("pzqawescasev", 12);
    //pipe.Write(base_buffer, base_buffer.Size() - 1);

    //readBytes = pipe.Read((char *)out_buffer + outLen, out_buffer.Size() - outLen);
    //if (readBytes > 0)
    //{
    //  int len = 0;
    //  ExScanfA(out_buffer,"{%d}",&len);  
    //  if (len > 0)
    //  {
    //    out_buffer.Init(len*2 + 12);
    //  }
    //}
    //while (1) {
    //  readBytes = pipe.Read((char *)out_buffer + outLen, out_buffer.Size() - outLen);
    //  if (readBytes <= 0) {
    //    break;
    //  }
    //  outLen += readBytes;
    //}
    //out_buffer.SetSize(outLen);

    //if (outLen > 12) {
    //  char temp[13];
    //  memcpy(temp, out_buffer, 12);
    //  temp[12] = 0;
    //  if (strcmp(temp, "pzqawescasev") != 0) {
    //    ZwEditorImpl::SingleInstance()._editorClient->SendTextToGenerateOutput(out_buffer, out_buffer.Size());
    //    return FALSE;
    //  }
    //}

    return TRUE;
  }

  void OnCommandFormat(EditorApp* editorApp)
  {
      editorApp->GetEditModel()->Format();
    /*wchar_t buffer[4096];
    if (editorApp->_pModel->_editLanguage.GetFormatCommand(buffer,4096)) {
      ZwEditorLanguageMgr::SingleInstance()._tokenSync.CheckEndSyncThreadForce();
      intptr_t fileLen = editorApp->_pModel->_block_list._file_size + 1024 * 10;
      PrettyBuffer out_buffer;
      ZwBuffer bufferStdout((int)fileLen);
      ZwGroupLineModify groupModify(editorApp);
      ZwTextLineModify lineop(&groupModify);

      if (wcscmp(buffer, L"nodejs_pipe") != 0) {
        if (!ExecFormatViewCmd(editorApp, buffer, bufferStdout)) {
          return 0;
        }

        lineop._textParser._len  = bufferStdout.GetLength();
        lineop._textParser._pTxt = (unsigned char *)bufferStdout.GetData();
      } else {
        if (!NodejsPipeFormatView(editorApp, out_buffer)) {
          return 0;
        }

        lineop._textParser._len  = out_buffer.Size() - 12;
        lineop._textParser._pTxt = 12 + (unsigned char *)out_buffer;
      }

      int op_flags = LINE_NOMAKECARET_VISIABLE;

      editorApp->DeleteLines(ZwPoint(0,0),ZwPoint(MAX_POSITIVE_INT, editorApp->_pModel->_block_list._lines - 1),op_flags,groupModify);

      ZwEditorModel *pModel     = editorApp->_pModel;
      TextLineTrait *pLineTrait = &pModel->_block_list._trait;

      lineop.StartFromCaret(pLineTrait);
      lineop._flags = op_flags;
      lineop.InsertTextBlock();
    }*/
  }

  void OnCommandVimPaste(EditorApp* editorApp)
  {
    editorApp->HandleCommand(ZWEDITCMD_VIM_PASTE);
  }

  void OnCommandClearScreen(EditorApp *editorApp)
  {
      editorApp->HandleCommand(ZWEDITCMD_CLEAR_SCREEN);
  }

  void OnCommandClearScreenAndSend(EditorApp *editorApp)
  {
      editorApp->HandleCommand(ZWEDITCMD_CLEAR_SCREEN_SEND_CLS);
  }

  void OnCommandInsertTime(EditorApp* editorApp)
  {
      time_t t = time(NULL);
      struct tm* tm_info = localtime(&t);
      char buffer[32];
      strftime(buffer, sizeof(buffer), "%H:%M:%S", tm_info);
      editorApp->GetEditView()->_lineHandler.InsertTextAtCaret(buffer, true);
  }

  void OnCommandInsertDate(EditorApp* editorApp)
  {
      time_t t = time(NULL);
      struct tm* tm_info = localtime(&t);
      char buffer[32];
      strftime(buffer, sizeof(buffer), "%Y-%m-%d", tm_info);
      editorApp->GetEditView()->_lineHandler.InsertTextAtCaret(buffer, true);
  }

  static EditCommandItem base_cmd_items[] =
  {
     {ZWEDITCMD_COPY,           CTRLKEY_STATE_CTRL + 'C', PR_STR_CMD_COPY,   OnCommandCopy}
    ,{ZWEDITCMD_SAVE,           CTRLKEY_STATE_CTRL + 'S', PR_STR_COMMON_SAVE,   OnCommandSave}
    ,{ZWEDITCMD_HEIGHTLIGHT,    CTRLKEY_STATE_CTRL + 'H', PR_STR_CMD_HIGHLIGHT,   OnCommandHeight}
    ,{ZWEDITCMD_UNHEIGHTLIGHT,  CTRLKEY_STATE_CTRL + CTRLKEY_STATE_SHIFT + 'H', PR_STR_CMD_CANCEL_HIGHLIGHT,OnCommandUnHeight}
    ,{ZWEDITCMD_PASTE,          CTRLKEY_STATE_CTRL + 'V', PR_STR_CMD_PASTE,   OnCommandPaste}
    ,{ZWEDITCMD_VIM_PASTE, 0, PR_STR_CMD_VIM_PASTE, OnCommandVimPaste}
    ,{ZWEDITCMD_CLEAR_SCREEN,  CTRLKEY_STATE_CTRL + CTRLKEY_STATE_ALT+ 'Z', PR_STR_CMD_CLEAR_SCREEN, OnCommandClearScreen}
    ,{ZWEDITCMD_CLEAR_SCREEN_SEND_CLS, 0, PR_STR_CMD_CLEAR_SCREEN_SEND_CLS, OnCommandClearScreenAndSend}
    ,{ZWEDITCMDEX_PASTEHTML,    CTRLKEY_STATE_CTRL + CTRLKEY_STATE_SHIFT + 'H', PR_STR_CMD_PASTE_HTML,   OnCommandPasteHtml}
    ,{ZWEDITCMD_CUT,            CTRLKEY_STATE_CTRL + 'X', PR_STR_CMD_CUT,   OnCommandCut}
    ,{ZWEDITCMD_INSERT_TIME,    CTRLKEY_STATE_CTRL + 'T', PR_STR_CMD_INSERT_TIME,   OnCommandInsertTime}
    ,{ZWEDITCMD_INSERT_DATE,    CTRLKEY_STATE_CTRL + 'D', PR_STR_CMD_INSERT_DATE,   OnCommandInsertDate}
    ,{ZWEDITCMD_SELECTALL,      CTRLKEY_STATE_CTRL + 'A', PR_STR_CMD_SELECT_ALL,   OnCommandSelectAll}
    ,{ZWEDITCMD_CANCEL_SEARCH_DISPLAY,      CTRLKEY_STATE_CTRL + CTRLKEY_STATE_SHIFT + 'F', PR_STR_CMD_CANCEL_SEARCH,   OnConcelSearchDisplay}
    ,{ZWEDITCMD_SEARCH,      CTRLKEY_STATE_CTRL + 'F', PR_STR_CMD_SEARCH,   OnSearchSelectText}
    ,{ZWEDITCMD_REPLACE,      0, PR_STR_CMD_REPLACE,   OnCommandReplace}
    ,{ZWEDITCMD_SELECT_START, 0, PR_STR_CMD_SELECT_START, OnCommandSelectStart}
    ,{ZWEDITCMD_SELECT_END, 0, PR_STR_CMD_SELECT_END, OnCommandSelectStart}
    ,{ZWEDITCMD_ENABLE_AUTO_RELOAD, 0,    PR_STR_CMD_ENABLE_AUTO_RELOAD, OnCommandEnableAutoReload}
    ,{ZWEDITCMD_DISENABLE_AUTO_RELOAD, 0, PR_STR_CMD_DISABLE_AUTO_RELOAD, OnCommandDisableAutoReload}
    ,{ZWEDITCMD_WRAPPERLINE,    CTRLKEY_STATE_CTRL + 'W', PR_STR_CMD_AUTO_WRAPPER, OnCommandAutoWrapper}
    ,{ZWEDITCMD_UNWRAPPERLINE,  CTRLKEY_STATE_CTRL + 'W', PR_STR_CMD_CANCEL_AUTO_WRAPPER, OnCommandAutoWrapper}
    ,{ZWEDITCMD_STEPFORWARD,    CTRLKEY_STATE_CTRL + 'Y', PR_STR_CMD_STEP_FORWARD, OnCommandStepForward}
    ,{ZWEDITCMD_STEPBACKWARD,   CTRLKEY_STATE_CTRL + 'Z', PR_STR_CMD_STEP_BACKWARD, OnCommandStepBackward}
      
    ,{ZWEDITCMD_ADD_TAB_INDENT,    0, 0, OnAddTabIntent}
    ,{ZWEDITCMD_DEC_TAB_INDENT,   0, 0,  OnDecTabIntent}
    ,{ZWEDITCMD_COMPILE,        CTRLKEY_STATE_CTRL + 'H', PR_STR_CMD_COMPILE,    OnCommandCompile}
    ,{ZWEDITCMD_RUN,            CTRLKEY_STATE_CTRL + 'J', PR_STR_CMD_RUN,    OnCommandRun}
    ,{ZWEDITCMD_FORMAT,         0, PR_STR_CMD_FORMAT,    OnCommandFormat}
    ,{ZWEDITCMD_STEPFORWARD,    VK_F3, PR_STR_CMD_SEARCH_PREV, OnCommandSearchPrev}
    ,{ZWEDITCMD_STEPFORWARD,    VK_F4, PR_STR_CMD_SEARCH_NEXT, OnCommandSearchNext}
    ,{ZWEDITCMD_ADD_NOTE,    0, 0, OnCommandAddNote}
    ,{ZWEDITCMD_DEL_NOTE,   0, 0,  OnCommandDelNote}
    ,{ZWEDITCMD_RELOAD_MODIFY,  0, PR_STR_CMD_RELOAD_FILE,OnCommandReloadFile}
    ,{ZWEDITCMD_BACKFORWARD_CARET,  0, 0,OnCommandBackwardCaret}
    ,{ZWEDITCMD_FORFORWARD_CARET,0, 0,OnCommandForwardCaret}
    ,{ZWEDITCMDEX_CLEARVIEW,    0, PR_STR_CMD_CLEAR_VIEW,nullptr}
    ,{ZWEDITCMDEX_CollapseAll,  0, PR_STR_CMD_COLLAPSE_ALL,nullptr}
    ,{ZWEDITCMDEX_UnCollapseAll,  0, PR_STR_CMD_UNCOLLAPSE_ALL,nullptr}
    ,{ZwSettingApp_LoadDefaultSetting,  0, PR_STR_CMD_LOAD_DEFAULT_SETTING,nullptr}
    ,{NULL,NULL,NULL,NULL}
  };

  BOOL CmdHandler::AddCommandMenu(basic_menu* menu, int cmd, EditCommandItem* pCmdItems, bool enable, int icon_id)
  {
    BOOL bRet = FALSE;
    if (pCmdItems == nullptr) pCmdItems = _pEditorCommandItem;

    for (EditCommandItem* pEditComannd = pCmdItems; pEditComannd->type != NULL; pEditComannd++)
    {
      if (pEditComannd->type == cmd)
      {
        auto sk = shortcut_key{ (key_code)(pEditComannd->keycode & 0xff), 0 };
        if (pEditComannd->keycode & CTRLKEY_STATE_CTRL)
        {
          sk.mods |= mod_control;
        }
        if (pEditComannd->keycode & CTRLKEY_STATE_ALT)
        {
          sk.mods |= mod_alt;
        }
        if (pEditComannd->keycode & CTRLKEY_STATE_SHIFT)
        {
          sk.mods |= mod_shift;
        }

        auto menuItem = new basic_menu_item(cmd, PR_STR(pEditComannd->nameId));
        menuItem->enabled(enable);
        menuItem->shortcut = sk;
        menuItem->icon_id(icon_id);

        menu->addChild(menuItem);
        break;
      }
    }
    return bRet;
  }

  CmdHandler::CmdHandler()
  {
    _pEditorCommandItem = base_cmd_items;
  }

  BOOL CmdHandler::ProcCommand(EditorApp* editorApp, int cmd, EditCommandItem* pCmdItems)
  {
    BOOL bRet = FALSE;

    if(editorApp->HandleCommand(cmd))
    {
      return TRUE;
    }

    if (pCmdItems == nullptr) pCmdItems = _pEditorCommandItem;
    for (EditCommandItem* pEditComannd = pCmdItems; pEditComannd->type != NULL; pEditComannd++)
    {
      if (pEditComannd->type == cmd)
      {
        if (pEditComannd->proc)
        {
          pEditComannd->proc(editorApp);
          bRet = TRUE;
        }
        break;
      }
    }
    if (!bRet && pCmdItems != _pEditorCommandItem)
    {
      for (EditCommandItem* pEditComannd = _pEditorCommandItem; pEditComannd->type != NULL; pEditComannd++)
      {
        if (pEditComannd->type == cmd)
        {
          if (pEditComannd->proc)
          {
            pEditComannd->proc(editorApp);
            bRet = TRUE;
          }
          break;
        }
      }
    }

    return bRet;
  }


  BOOL CmdHandler::ProcShutcutKey(EditorApp* editorApp, EditCommandItem* pCmdItems, const key_info& k)
  {
    DEBUG_OUTPUT_POS;

    BOOL bRet = FALSE;
  
    auto keycode = (int)k.key;
    if (k.modifiers & mod_control)
    {
      keycode |= CTRLKEY_STATE_CTRL;
    }
    if (k.modifiers & mod_alt)
    {
      keycode |= CTRLKEY_STATE_ALT;
    }

    if (k.modifiers & mod_shift)
    {
      keycode |= CTRLKEY_STATE_SHIFT;
    }

    if (pCmdItems == nullptr) pCmdItems = _pEditorCommandItem;

    if (pCmdItems)
    {
      for (EditCommandItem* pEditComannd = pCmdItems; pEditComannd->type != NULL; pEditComannd++)
      {
        if (pEditComannd->keycode == keycode)
        {
          if (!editorApp->HandleCommand(pEditComannd->type))
          {
            pEditComannd->proc(editorApp);
          }
          bRet = TRUE;
          break;
        }
      }
    }

    /*if (!bRet && editorApp->ProcessShutKey(ctrlKeyState, wparam)) return TRUE;
    if (!bRet && pCmdItems != _pEditorCommandItem)
    {
        for (EditCommandItem *pEditComannd = _pEditorCommandItem;
            pEditComannd->type != NULL; pEditComannd++)
        {
            if (pEditComannd->keycode == keycode)
            {
                pEditComannd->proc(editorApp, NULL, pEditComannd->type, 0, 0);
                bRet = TRUE;
                break;
            }
        }
    }*/

    return bRet;
  }
}