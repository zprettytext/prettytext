#pragma once
#ifdef  EDITOR_MODEL_EXPORTS
#define EDITOR_MODEL_API		extern "C"  __declspec(dllexport)
#define EDITOR_MODEL_EXPORT	__declspec(dllexport)
#else
#define EDITOR_MODEL_API    extern "C"  __declspec(dllimport)
#define EDITOR_MODEL_EXPORT   __declspec(dllimport)
#endif
#define DEFAULT_LANGUAGE "Text"
enum LINE_OPERATE_TYPE {
  LINE_OPERATE_CARET_BEFORE_BEGIN = 1 << 3,
  LINE_OPERATE_CARET_BEFORE_END = 1 << 4,
  LINE_OPERATE_CARET_AFTER_BEGIN = 1 << 5,
  LINE_OPERATE_CARET_AFTER_END = 1 << 6,

  LINE_NOMAKECARET_VISIABLE = 1 << 7,
  LINE_OPERATE_BEFORE_SELECT = 1 << 13,
  LINE_OPERATE_INSERTMODE = 1 << 14, // insert
  LINE_OPERATE_SKIP_HIDELINE = 1 << 15, // skip hide line
  LINE_OPERATE_CARET_REGION_VISABLE = 1 << 16, // caret region visiable
  LINE_OPERATE_END_SELECT = 1 << 17,
  LINE_OPERATE_INSERT = 1 << 18,
  LINE_OPERATE_PlayRecord = 1 << 21,
};

enum ZwModel_Attri {
  ZwModel_Attri_RecordModify = 1 << 2,
  ZwModel_Attri_COPY_SKIP_HIDELINE = 1 << 3,
  ZwModel_Attri_InAltBuffer = 1 << 6,
  ZwModel_Attri_BIN = 1 << 7,
  ZwModel_Attri_FILE_BE_MODIFIED = 1 << 8,
  ZwModel_Attri_Console = 1 << 9,
  ZwModel_Attri_NEW_TMPFILE = 1 << 10,
  ZwModel_Attri_CHANGE_TAB_NAME = 1 << 11,
  ZwModel_Attri_UpStatusBar = 1 << 12,
  ZwModel_Attri_MayUseTokenTree = 1 << 13,
  ZwModel_Attri_HasTokenTree = 1 << 14,
  ZwModel_Attri_AutoWrapper = 1 << 18, 
  ZwModel_Attri_AutoWrapperFixWidth = 1 << 19, 
  ZwModel_Attri_AutoWrapperByChar = 1 << 20, 
  ZwModel_Attri_AllowAutoWrapper = 1 << 21,
};

#define ZwModel_Attri_DEFAULT                                                                                \
  (ZwModel_Attri_RecordModify | ZwModel_Attri_CHANGE_TAB_NAME |                                              \
    ZwModel_Attri_UpStatusBar|ZwModel_Attri_AllowAutoWrapper)

enum ZW_PREDEFRESV
{
  ZW_PREDEFRESV_TREE_IGNORE = 24, //�﷨���Ϻ��Ե��ַ�
  ZW_PREDEFRESV_TREE_PREPROCESS = 25, //��ҪԤ�����ַ�
};

enum ZwTextDrawMode {
  ZwTextDrawMode_None   = 0,
  ZwTextDrawMode_Opaque = 1 << 0,
};

enum ZW_LANG_ATTRI
{
  ZW_LANG_ATTRI_KEYWORD_CASE = 1 << 0,
  ZW_LANG_ATTRI_ALL_SPACE = 1 << 1,
  ZW_LANG_ATTRI_ALL_ENTER = 1 << 2,
  ZW_LANG_ATTRI_SEM_ENTER = 1 << 3,
  ZW_LANG_ATTRI_No_CaseVarToPredef = 1 << 4,
  ZW_LANG_ATTRI_NO_SEM = 1 << 5,
  ZW_LANG_ATTRI_NO_FileType = 1 << 6,
  ZW_LANG_ATTRI_SoftTab = 1 << 8,
};
enum ZW_SYNTAX_ATTRI
{
  ZW_SYNTAX_ATTRI_REVERSER = 1 << 0,
  ZW_SYNTAX_ATTRI_CAN_GOBEFORE = 1 << 1,
  ZW_SYNTAX_ATTRI_FOR_MATCH = 1 << 3,
  ZW_SYNTAX_ATTRI_CASE = 1 << 4,
  ZW_SYNTAX_ATTRI_MUTI_OCCUR = 1 << 5,
  ZW_SYNTAX_ATTRI_PREDEFINE = 1 << 6,
  ZW_SYNTAX_ATTRI_SUB_PATTERN = 1 << 7,
  ZW_SYNTAX_ATTRI_SEMANTICS = 1 << 9,
};

enum ZW_SYNTAXTRNODE_ATTRI
{
  ZW_SYNTAXTRNODE_ATTRI_SECOND_SCAN = 1 << 0, //must eq TOKEN_FLAG_SECOND_SCAN
  ZW_SYNTAXTRNODE_ATTRI_ERROR = 1 << 2,
  ZW_SYNTAXTRNODE_ATTRI_CAN_WRAPPER = 1 << 3, //must eq TOKEN_FLAG_CAN_WRAPPER
  ZW_SYNTAXTRNODE_ATTRI_MARK_SYNTAX = 1 << 4, //rem pos
  ZW_SYNTAXTRNODE_ATTRI_EXTERN = 1 << 5,
  ZW_SYNTAXTRNODE_ATTRI_TAIL = 1 << 6,
  ZW_SYNTAXTRNODE_ATTRI_CHECK = 1 << 7,   //use for check end mode,����������������־
  ZW_SYNTAXTRNODE_ATTRI_WRAP_START = 1 << 8,   //wrapper start #if
  ZW_SYNTAXTRNODE_ATTRI_WRAP_END = 1 << 9,   //wrapper end   #endif
  ZW_SYNTAXTRNODE_ATTRI_SEQ_END = 1 << 11,
  ZW_SYNTAXTRNODE_ATTRI_CAN_END_SUB = 1 << 13,
};

enum ZWSYNTAX_ATTI
{
  ZWSYNTAX_ATTI_TABLE = 1 << 0
  , ZWSYNTAX_ATTI_ENTER = 1 << 1
  , ZWSYNTAX_ATTI_UNDERLINE = 1 << 2
  , ZWSYNTAX_ATTI_ICOFONT = 1 << 3
  , ZWSYNTAX_ATTI_SAPCE = 1 << 4
  , ZWSYNTAX_ATTI_CTROL = 1 << 5
  , ZWSYNTAX_ATTI_ERROR = 1 << 6 ////must eq TOKEN_FLAG_ERROR
  , ZWSYNTAX_ATTI_SELECT = 1 << 7
  , ZWSYNTAX_ATTI_HEIGHT = 1 << 8
  , ZWSYNTAX_ATTI_SEARCH = 1 << 9
  , ZWSYNTAX_ATTI_COLLAPSE = 1 << 10,
    ZWSYNTAX_ATTI_CUSTOM_COLOR = 1 << 11,
    ZWSYNTAX_ATTI_DrawSeparate = 1 << 12
};
enum TOKEN_FLAG
{
  TOKEN_FLAG_IGNORE_NEXT_BRACKET = 1 << 2,
  TOKEN_FLAG_CAN_WRAPPER = 1 << 3,

  TOKEN_FLAG_ERROR = 1 << 6, //must eq ZWSYNTAX_ATTI_ERROR

  TOKEN_FLAG_SYTAX_START = 1 << 8,
  TOKEN_FLAG_UNDERLINE = 1 << 10,
};
