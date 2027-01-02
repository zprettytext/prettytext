#pragma once

// Posted to the main window to run the real exit path (save prompt, then stop).
// Closing the window only hides it to the notification area, so exit requests
// that originate in a dialog post this instead of quitting in place.
#define PRETTYTEXT_WM_EXIT (WM_APP + 0x51)

enum PrettyTextId : uint32_t {
    PrettyText_Start = id_start_main_app,
    PrettyText_MainMenuFile,  //main menu
    PrettyText_MainMenuApp,
    PrettyText_MainMenuTool,
    PrettyText_MainMenuHelp,

    PrettyText_SubMenuRecentFile, 
    PrettyText_SubMenuConsoleApps,

    PrettyText_CmdNewFile, // file
    PrettyText_CmdOpenFile, 
    PrettyText_CmdOpenUrl,
    PrettyText_CmdSaveFile,
    PrettyText_CmdSaveAsFile,
    PrettyText_CmdHideSearch,
    PrettyText_CmdExit,
    PrettyText_CmdHome,

    PrettyText_CmdLockScreen, // Tools
    PrettyText_SubMenuSecondaryDisplay,
    PrettyText_CmdSecondaryDisplayDdcCi,
    PrettyText_CmdSecondaryDisplayDetach,
    PrettyText_CmdColorPicker,
    PrettyText_CmdScreenCapture,
    PrettyText_CmdRepairClipboard,
    PrettyText_CmdCustom,
    PrettyText_SubMenuChineseConvert,
    PrettyText_CmdToTraditional,
    PrettyText_CmdToSimplified,

    PrettyText_CmdConsole, // app
    PrettyText_CmdCloneConsole,
    PrettyText_CmdCopyTerminalPath,

    PrettyText_CmdQuickOpen, // Quick Open
    PrettyText_CmdCloseGlobalSearch,
    PrettyText_CmdSetting, // Setting
    PrettyText_CmdVersion,
    PrettyText_CmdReaderApp,
    PrettyText_CmdTaskManager,
    PrettyText_CmdGifRecorder,
    PrettyText_CmdTodoApp,
    PrettyText_CmdExplorer, // Explorer
    PrettyText_CmdCalendar,
    PrettyText_CmdImageViewer,
    PrettyText_CmdFileUnlock,
    PrettyText_CmdDiskCleanup,
    PrettyText_CmdOpenLogFile,
    PrettyText_CmdExitIndexService,
    PrettyText_IdBottomTabHeader,
    PrettyText_IdBottomConsolePlaceHolder,
    PrettyText_IdBottomConsole,
};