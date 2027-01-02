#pragma once
#include <cstdint>
#include <string>
#ifdef EDITORAPP_EXPORTS
#define EDITOR_APP_API    __declspec(dllexport)
#define EDITOR_APP_CLASS __declspec(dllexport)
#else
#define EDITOR_APP_API    __declspec(dllimport)
#define EDITOR_APP_CLASS __declspec(dllimport)
#endif

enum FileOpenFlags {
  AppOpenFlags_OccurPos     = 1 << 1,
  AppOpenFlags_NewFile      = 1 << 2,
  AppOpenFlags_SetScrollPos = 1 << 3,
  AppOpenFlags_SetCaretPos  = 1 << 4,
  AppOpenFlags_Syntax       = 1 << 5,
  AppOpenFlags_SetFocus     = 1 << 6,
  AppOpenFlags_DisableUri   = 1 << 7,
  AppOpenFlags_ShowBottom   = 1 << 8,
};

enum EditorFontStyle {
  EditorFontStyle_Default   = 0,
  EditorFontStyle_Bold      = 1 << 0,
  EditorFontStyle_Underline = 1 << 1,
  EditorFontStyle_Itac      = 1 << 2
};

enum ZWSELECTION_SATAUS {
  ZWSELECT_SATAUS_PROCESSING           = 1 << 0,
  ZWSELECT_SATAUS_HASSELREGION         = 1 << 1,
  ZWSELECT_SATAUS_MOUSE_OUTOFCLIENT    = 1 << 2,
  ZWSELECT_SATAUS_MOUSE_INSELECTREGION = 1 << 3,
  ZWSELECT_SATAUS_LEFTBUTTON_DOWN      = 1 << 4,
  ZWSELECT_SATAUS_SETTIMER             = 1 << 6,
  ZWSELECT_SATAUS_SINGLE_SEL           = 1 << 7,
  ZWSELECT_SATAUS_SINGLE_SEL_TRACE     = 1 << 8,
  ZWSELECT_SATAUS_SEL_START            = 1 << 10,
  ZWSELECT_SATAUS_COLUMN_MOD           = 1 << 11,
  ZWSELECT_SATAUS_DRAG                 = 1 << 12,
  ZWSELECT_SATAUS_CAN_DRAG             = 1 << 13,
};

enum ViewType { ViewType_1Mul1, ViewType_1Mul2, ViewType_2Mul1, ViewType_2Mul2 };
#define LINEMARK_WIDTH 12

enum EditorAppAttri {
  EditorAppAttri_ReadOnly      = 1 << 0,
  EditorAppAttri_HasLineNumber = 1 << 1,
  EditorAppAttri_HasLineMarker = 1 << 2,
  EditorAppAttri_NoExSpaceView = 1 << 3,
  EditorAppAttri_AutoReload    = 1 << 4,
  EditorAppAttri_ShowInBottom  = 1 << 5,
  EditorAppAttri_ShowCaret     = 1 << 14,
  EditorAppAttri_ChangeCaret   = 1 << 15,
  EditorAppAttri_HasCaret      = 1 << 16,
  EditorAppAttri_AllowCursur   = 1 << 19,
  EditorAppAttri_CutText       = 1 << 21,
  EditorAppAttri_Dragdrop      = 1 << 22,
  EditorAppAttri_Paste         = 1 << 23,
};

#define EditorAppAttri_Default                                                                               \
  (EditorAppAttri_HasLineNumber | EditorAppAttri_HasLineMarker | EditorAppAttri_ShowCaret                    \
    | EditorAppAttri_ChangeCaret | EditorAppAttri_AllowCursur | EditorAppAttri_CutText                       \
    | EditorAppAttri_HasCaret|EditorAppAttri_Paste|EditorAppAttri_Dragdrop|EditorAppAttri_AutoReload)

enum EditorAppType {
  EditorAppType_None = 0,
  EditorAppType_FileEditor = 1,
  EditorAppType_Cmd,
  EditorAppType_LogView,
  EditorAppType_EditAppMax = 1024,
  EditorAppType_ViewSearch,
  EditorAppType_FileContentSearch,
  EditorAppType_FileSearch,
  EditorAppType_WebView,
  EditorAppType_FileDirTree,
  EditorAppType_Notebook,
  EditorAppType_Apps,
  EditorAppType_WebApp,
  EditorAppType_BottomConsoleApp,
  EditorAppType_Setting,
  EditorAppType_Markdown,
  EditorAppType_Explorer,
  EditorAppType_ExplorerSideBar,
  // Native image viewer (WIC + Direct2D). Formats WIC cannot read stay on the web viewer.
  EditorAppType_ImageView,
  // Native Home page. The Web Home stays in the webapp bundle as a fallback.
  EditorAppType_Home,
};

// App types that host the text editor + its status bar / deferred file load.
inline bool IsTextEditorApp(int appType)
{
  return appType == EditorAppType_FileEditor || appType == EditorAppType_Markdown;
}

// Markdown source/preview split layout modes.
enum MarkdownSplitMode {
  MarkdownSplit_Split = 0,
  MarkdownSplit_SourceOnly,
  MarkdownSplit_PreviewOnly,
};

enum ZWCARET_VISABLE {
  CaretVisable_X              = 1 << 0,
  CaretVisable_X_LEFT         = 1 << 1,
  CaretVisable_X_LEFT_PLUS    = 1 << 2,
  CaretVisable_X_MIDDLE       = 1 << 3,
  CaretVisable_X_RIGHT        = 1 << 4,
  CaretVisable_X_RIGHT_BEFORE = 1 << 5,
  CaretVisable_X_MINEST_MOVE  = 1 << 6

  ,
  CaretVisable_Y              = 1 << 16,
  CaretVisable_Y_TOP          = 1 << 17,
  CaretVisable_Y_TOP_PLUS     = 1 << 18,
  CaretVisable_Y_MIDDLE       = 1 << 19,
  CaretVisable_Y_BUTTOM       = 1 << 20,
  CaretVisable_Y_BUTTOM_ABOVE = 1 << 21,
  CaretVisable_Y_MINEST_MOVE  = 1 << 22

  ,
  CaretVisable_FORCE_ADJUST  = 1 << 22,
  CaretVisable_ALLOW_MINUS_X = 1 << 23
};

#define DEFAULT_CARET_FLAG                                                                                   \
  (CaretVisable_X | CaretVisable_Y | CaretVisable_X_MINEST_MOVE | CaretVisable_Y_MINEST_MOVE)

enum ZWEDITCOMMAND {
  ZWEDITCMD_NULL = 0,
  ZWEDITCMD_SAVE,
  ZWEDITCMD_COPY,
  ZWEDITCMD_PASTE,
  ZWEDITCMD_VIM_PASTE,
  ZWEDITCMD_CUT,
  ZWEDITCMD_SELECTALL,
  ZWEDITCMD_STEPFORWARD,
  ZWEDITCMD_STEPBACKWARD,
  ZWEDITCMD_WRAPPERLINE,
  ZWEDITCMD_UNWRAPPERLINE,
  ZWEDITCMD_OPEN_FILEPATH,
  ZWEDITCMD_COMPILE,
  ZWEDITCMD_RUN,
  ZWEDITCMD_FORMAT,
  ZWEDITCMD_SELECT_START,
  ZWEDITCMD_SELECT_END,
  ZWEDITCMD_HEIGHTLIGHT,
  ZWEDITCMD_UNHEIGHTLIGHT,
  ZWEDITCMD_RELOAD_MODIFY,
  ZWEDITCMD_AUTOLOAD_MODIFY,
  ZWEDITCMD_BACKFORWARD_CARET,
  ZWEDITCMD_FORFORWARD_CARET,
  ZWEDITCMD_ADD_TAB_INDENT,
  ZWEDITCMD_DEC_TAB_INDENT,
  ZWEDITCMD_CANCEL_SEARCH_DISPLAY,
  ZWEDITCMD_SEARCH,
  ZWEDITCMD_REPLACE,

  ZWEDITCMD_ENABLE_AUTO_RELOAD,
  ZWEDITCMD_DISENABLE_AUTO_RELOAD,
  
  ZWEDITCMD_ADD_NOTE,
  ZWEDITCMD_DEL_NOTE,
  ZWEDITCMD_INSERT_TIME,
  ZWEDITCMD_INSERT_DATE,
  ZWEDITCMD_CMD_ENABLE_COMBOLINE,
  ZWEDITCMD_CMD_DISENABLE_COMBOLINE,
  ZWEDITCMD_CLEAR_SCREEN,
  ZWEDITCMD_CLEAR_SCREEN_SEND_CLS,
  ZwEditor_EditAppId_Start = 62000

  // cmd app
  ,
  ZWEDITCMDEX_CLEARVIEW = 63000

  // markdown app
  ,
  ZWEDITCMDEX_COPYHTML,
  ZWEDITCMDEX_COPYHTMLBODY,
  ZWEDITCMDEX_PASTEHTML,
  ZWEDITCMDEX_PASTEMARKDOWN,
  ZWEDITCMDEX_BROWSERMARKDOWN

  // file search app
  //,ZWEDITFILESEARCH_OPENFILE
  ,
  ZWEDITCMDEX_CollapseAll,
  ZWEDITCMDEX_UnCollapseAll

  // setting app
  ,
  ZwSettingApp_LoadDefaultSetting
};

enum EditorAppNotify : uint32_t {
  EditorAppNotify_Start = id_start_editorapp,
  EditorAppNotify_OpenFile,
  EditorAppNotify_OpenWebApp,
  EditorAppNotify_ViewContextMenu,
  EditorAppNotify_TitleBarNavMenu,
  EditorAppNotify_SetBottomTabViewSelectItem,
  EditorAppNotify_SetSideTabViewSelectItem,
  // Open a console tab: p.lp = console app index, custom_paras[0] = working
  // directory ("" or absent means "wherever the editor currently is").
  EditorAppNotify_OpenConsole,
  // Open an editor app tab by type: p.lp = EditorAppType.
  EditorAppNotify_OpenApp,
  // Show the right-hand AI pane (the same thing the title-bar toggle does).
  EditorAppNotify_OpenAIPane,
};

enum EditorAppMenu : uint32_t {
  EditorAppMenu_Start = id_start_editorapp + 1000,
  EditorAppMenu_SearchTextHistory,
};

enum EditorAppControlId : uint32_t {
  EditorAppControlId_Start = id_start_editorapp + 2000,
  EditorAppControlId_SearchFileTypeFilter,
  EditorAppControlId_SearchFileNameFilter,
  EditorAppControlId_SearchFileContent,
  EditorAppControlId_SearchPath,
  EditorAppControlId_NoteSearch,
  EditorAppControlId_AppsSearch,
  EditorAppControlId_FileDirSearch,
  EditorAppControlId_GlobalSearch,
  EditorAppControlId_ExplorerAddress,
  EditorAppControlId_ExplorerBox,
  // Search box at the top of the Explorer document tab.
  EditorAppControlId_ExplorerBodySearch,

  EditorAppControlId_ViewSearch,
  EditorAppControlId_ViewSearchNext,
  EditorAppControlId_ViewSearchPrev,
  EditorAppControlId_ViewSearchCase,
  EditorAppControlId_ViewSearchWordBold,
  EditorAppControlId_ViewReplace,
  EditorAppControlId_ViewReplaceButton,
  EditorAppControlId_ViewReplaceAllButton,
  // Element id of the find plane's search history dropdown.
  EditorAppControlId_ViewSearchMenu,
  // Arrow button in the find plane that opens that dropdown.
  EditorAppControlId_ViewSearchHistory,
  

  EditorAppControlId_StatusBarLanguage,
  EditorAppControlId_StatusBarTab,
  EditorAppControlId_StatusBarEnterMode,
  EditorAppControlId_StatusBarEncoding,

  EditorAppBtn_OpenFolder,
  EditorAppBtn_FileSearch,

  EditorAppId_CmdRecentFile,

  // Inline rename editor placed on a notebook tree row.
  EditorAppControlId_NoteRename
};

enum ZWCTRLKEY_STATE {
  CTRLKEY_STATE_CTRL  = 1 << 16,
  CTRLKEY_STATE_ALT   = 1 << 17,
  CTRLKEY_STATE_SHIFT = 1 << 18
};

enum EditorApp_Cmd {
    EditorAppCmd_Loadbuffer = id_start_editorapp + 3000,
    EditorAppCmd_DropFiles,
    EditorAppCmd_OnDragDropText,
    EditorAppCmd_GotoSearchOccurPos,
    EditorAppCmd_LoadFile,
    EditorAppCmd_Savefile,
    EditorAppCmd_SaveAsfile,
    EditorAppCmd_CheckFileModify,
    EditorAppCmd_Search,
    EditorAppCmd_OnAppScroll,
    EditorAppCmd_SwitchForeground,
    EditorAppCmd_SearchNext,
    EditorAppCmd_SearchPrev,
    EditorAppCmd_ReplaceCurrent,
    EditorAppCmd_ReplaceAll,
    EditorAppCmd_Login,
    EditorAppCmd_OnRelayout,
    EditorAppCmd_SetIconData,
    EditorAppCmd_GetIcon,
    EditorAppCmd_SetUrlIcon,
    EditorAppCmd_HidePlane,
    EditorAppCmd_TaggleReplace,
    EditorAppCmd_Focus,
    EditorAppCmd_ConvertToTraditional,
    EditorAppCmd_ConvertToSimplified,
    EditorAppCmd_AddApp,
};

// Scene snapshot of one console tab, captured at shutdown so the Home app can
// restore the same directory and long-running command later.
struct ConsoleSessionSnapshot
{
    int         shell_index = -1;   // index into EditorSetting::_cmd
    std::string session_id;         // WT_SESSION
    std::string uri;                // console://<shell>/<n>
    std::string title;
    std::string shell_name;         // EditorSetting::_cmd item name
    std::string shell_exe;          // EditorSetting::_cmd item value
    std::string cwd;                // startup/last known directory
    std::string command;            // long-running command, if one was active
    bool        running_command = false; // shell had a child process at capture
    int64_t     captured_at = 0;    // ms since epoch
};

enum EditorAppGetCmd {
    EditorAppGetCmd_Unknown = id_start_editorapp + 4000,
    EditorAppGetCmd_GetFilePath,
    EditorAppGetCmd_GetScheme,
    EditorAppGetCmd_GetTitle,
    EditorAppGetCmd_Tooltip,
    EditorAppGetCmd_CanSave,
    EditorAppGetCmd_URI,
    EditorAppGetCmd_IconId,
    EditorAppGetCmd_TabMenu,
    EditorAppGetCmd_HasIcon,
    EditorAppGetCmd_CanSendClearCommand,
    // Status indicator for the document tab's close-button slot: int64_t with
    // the state code in the low byte (see pi_plugin::PiState) and the animation
    // frame above it. 0 = no indicator, the close button wins.
    EditorAppGetCmd_TabBadge,
    // Terminal session id (std::wstring) a pi plugin addresses in its messages.
    // Empty for apps that have no terminal session.
    EditorAppGetCmd_SessionId,
    // ConsoleSessionSnapshot, for apps with EditorAppType_Cmd.
    EditorAppGetCmd_ConsoleSessionState,
    // Optional color of the app's tab icon; apps that return nothing keep the
    // tab bar's default gray.
    EditorAppGetCmd_IconColor,
    // Added at the end on purpose: the values cross a module boundary, so
    // inserting them earlier would renumber every later command.
    EditorAppGetCmd_GetFileInfo,
    EditorAppGetCmd_GetCodepageInfos,
    // URL the page is currently showing (std::string, empty before the first
    // navigation). Unlike URI this follows in-page navigation.
    EditorAppGetCmd_CurrentUrl,
};

enum EditorAppInvokeCmd {
  EditorAppInvokeCmd_Unknown = id_start_editorapp + 4500,
  EditorAppInvokeCmd_OpenSetting,
  EditorAppInvokeCmd_ReportIssue,
};

enum EditorAppNotifyCmd {
  EditorAppNotifyCmd_Unknown = id_start_editorapp + 4600,
  EditorAppNotifyCmd_SizeChanged,
};

enum EditorAppNotifySinkCmd {
  EditorAppNotifySinkCmd_Unknown = id_start_editorapp + 5000,
  EditorAppNotifySinkCmd_FileModifyStatusChanged,
  EditorAppNotifySinkCmd_SavedToFile,
  EditorAppNotifySinkCmd_CloseApp,
  EditorAppNotifySinkCmd_SwitchForground,
  EditorAppNotifySinkCmd_ShowContenSearchOutput,
  EditorAppNotifySinkCmd_ShowViewSearchOutput,
  // The native image viewer could not render the file at runtime. The host reopens it
  // with the web-based viewer; notifyParas.wstrv is the full path, notifyParas.iv the app.
  EditorAppNotifySinkCmd_FallbackToWebViewer,
  // Asks the host to run its shutdown path (save prompt, then exit). Used by
  // helpers without a window of their own, e.g. the updater.
  EditorAppNotifySinkCmd_RequestExit,
};

enum EditorAppStatusBar {
  EditorAppStatusBar_Info     = 0,
  EditorAppStatusBar_FileSize = 1 << 1,
  EditorAppStatusBar_Language = 1 << 2,
  EditorAppStatusBar_Tab      = 1 << 3,
  EditorAppStatusBar_LineCol  = 1 << 4,
  EditorAppStatusBar_Unicode  = 1 << 5,
  EditorAppStatusBar_Enter    = 1 << 6,
  EditorAppStatusBar_Encode   = 1 << 7,
  // Index service (prettytext_srv) state, pushed by ExplorerModel::OnServiceState.
  EditorAppStatusBar_IndexService = 1 << 8,
};

enum EditorAppQueryHostCmd {
  EditorAppQueryHostCmd_Unknown = id_start_editorapp + 5400,
  EditorAppQueryHostCmd_GetCurentEditorApp,
};

struct InvokeParas
{
    int64_t iv = 0;
    void *pv   = nullptr;
    point pt       = {0, 0};
    std::string strv;
    std::wstring wstrv;
    std::vector<std::any> paras;
    InvokeParas() = default;
    InvokeParas(int64_t value) : iv(value) {}
};

struct EditorAppInitParas
{
public:
  EditorAppInitParas(int appType, int flags = 0, int viewType = ViewType_1Mul1)
  {
    _appType         = appType;
    _langIndex       = 0;
    _gotoSearchOccur = -1;
    _gotoLine        = -1;
    _gotoColumn      = -1;
    _flags           = flags;
    _viewType        = viewType;
    _msgPara         = 0;
    _scrollPos       = -1;
  }

public:
  int _appType;
  int _gotoSearchOccur;
  int _gotoLine;
  int _gotoColumn;
  int _flags;
  int _viewType;
  int _langIndex;
  int _msgPara;
  double _scrollPos;
  int _codePage = -999999;
  ZwPoint _caretPos;
  std::wstring _filePath;
  std::string _title;
  // UTF-8 long command captured at the previous exit. Injected into the shell
  // once its first prompt is visible, so Home can restore a terminal scene.
  std::string _initialCommand;
  // The file is only displayed in a floating preview: it must not enter the recent-file
  // list.
  bool _isPreview = false;
};
#include "editor/EditorApp/editor/mvc/BaseApp.h"