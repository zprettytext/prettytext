#pragma  once
namespace editor_app {
  class CmdHandler
  {
  public:
    CmdHandler();
    ~CmdHandler()
    {

    }
    BOOL AddCommandMenu(basic_menu* menu, int cmd, EditCommandItem* pCmdItems, bool enable,int icon_id = 0);
    BOOL ProcCommand(EditorApp* pCurView, int cmd, EditCommandItem* pCmdItems);
    BOOL ProcShutcutKey(EditorApp* pCurView, EditCommandItem* pCmdItems, const key_info& k);
  private:
    EditCommandItem* _pEditorCommandItem;
  private:

  };
}