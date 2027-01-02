#pragma  once
#ifdef  ELEMENTUI_EXPORTS
#define ELEMENTUI_API		extern "C"  __declspec(dllexport)
#define ELEMENTUI_CLASS	__declspec(dllexport)
#else
#define ELEMENTUI_API    extern "C"  __declspec(dllimport)
#define ELEMENTUI_CLASS   __declspec(dllimport)
#endif

enum ElementUI_MessageBoxType
{
  ElementUI_MessageBoxType_Yes     = 1 << 0,
  ElementUI_MessageBoxType_No      = 1 << 1,
  ElementUI_MessageBoxType_Cancel  = 1 << 2,
  ElementUI_MessageBoxType_All     = ElementUI_MessageBoxType_Yes + ElementUI_MessageBoxType_No + ElementUI_MessageBoxType_Cancel,
};

enum EUiNotify : uint32_t {
    EuiNotify_Start = id_start_elementui,
    EuiNotify_Yoga_Normal_Tab_Click,
    EuiNotify_Yoga_Start_Tab_Click,
    EuiNotify_Yoga_Tab_Drag,
    EuiNotify_Yoga_CloseTab,
    EuiNotify_Yoga_CloseOtherTab,
    EuiNotify_Yoga_CopyFilePath,
    EuiNotify_Yoga_OpenFolderAndSeclectFile,
    EuiNotify_Yoga_CopyUrl,
    EuiNotify_CmdStart,
    EuiNotify_CmdEnd = EuiNotify_CmdStart + 32,
    EuiNotify_Yoga_AddToApps,
};

enum EuiMenuNotify : uint32_t {
    EuiMenuNotify_Start = id_start_elementui + 1000,
    EuiMenuNotify_YogaTab,
};

enum EuiTabNotify : uint32_t {
    EuiTabNotify_Start = id_start_elementui + 1500,
    EuiTabNotify_FileDirTree,
    EuiTabNotify_FileSearch,
};

enum EuiListViewNotify: uint32_t {
    EuiListViewNotify_Start = id_start_elementui + 1600,
    EuiListViewNotify_LButtonDoubleClick,
    EuiListViewNotify_RButtonClick,
    EuiListViewNotify_LButtonClick,
};
enum ElementUIId : uint32_t {
    ElementUIId_Start = id_start_elementui + 1700,
    ElementUIId_DialogEdit,
    ElementUIId_DocTabFileMenu,
    ElementUIId_DocTabAppMenu,
    ElementUIId_DocTabAddMenu,
    ElementUIId_DocTabBar,
    ElementUIId_BottomTabBar,
    ElementUIId_BottomTabMenu,
    ElementUIId_DocTabWebMenu,
    ElementUIId_DocTabCmdMenu,
};