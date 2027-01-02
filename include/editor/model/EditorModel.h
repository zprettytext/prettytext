#pragma once
#include "EditorModelDefine.h"
#include "editor/EditorModel/common/LineCol.h"
#include "editor/EditorModel/common/Range.h"

namespace editor_model
{
enum FILE_ENCODE_TYPE {
    FILE_ENCODE_NONE      = -999999,
    FILE_ENCODE_ANSI      = 0,
    FILE_ENCODE_SHIFT_JIS = 932, // japan
    FILE_ENCODE_GB18030   = 20936,
    FILE_ENCODE_UTF8      = 65001,
    FILE_ENCODE_UTF16BE   = 65536,
    FILE_ENCODE_UTF16LE,
    FILE_ENCODE_UTF32BE,
    FILE_ENCODE_UTF32LE,
};



typedef enum { EnterMode_Win = 0, EnterMode_Unix, EnterMode_Mac, EnterMode_Null } EnterModeType;

typedef struct _tagEnterMode {
    EnterModeType type;
    int len;
    unsigned char *pText;
    const wchar_t *name;
} EnterMode;

typedef struct _tagFileBom {
    int codePage;
    int len;
    const char *bom;
} FileBom;

typedef struct _tagSearchInputPara {
    std::string searchText;
    int flags = 0; // STR_SEARCH_FLAG_CASE,STR_SEARCH_FLAG_WORDBOUND
    LineCol start;
} SearchInputPara;

typedef struct _tagSearchOutPara {
    LineCol start;
    int len;
} SearchOutPara;

typedef struct _tagAppSearchResult {
    int64_t appid;
    int lineNumber;
    int count;
    LineCol pos[1];
    int GetEndOffset(int index) { return pos[index].GetLine() + pos[index].GetCol(); }
    int GetStartOffset(int index) { return pos[index].GetLine(); }
} AppSearchResult;

// Range info for a committed ModifyGroup. Lines/columns bound the changed area
// in pre-edit coordinates; lineDelta is the total line-count change; for a
// same-line edit newStartCol is where the untouched suffix begins after the
// edit. Lets ViewSearch shift cached match positions without a re-search.
typedef struct _tagModifyGroupRange {
    int  oldStartLine = -1;
    int  oldEndLine   = -1;
    int  oldStartCol  = 0;
    int  oldEndCol    = 0;
    int  newStartCol  = 0;
    int  lineDelta    = 0;
    bool contiguous   = false;
} ModifyGroupRange;

typedef struct _tagFileContentSearchResult {
    int *occurPosInfo = nullptr;
    int resultCount   = 0;
    LineCol *viewPos  = nullptr;
    char *path        = nullptr;
} FileContentSearchResult;

typedef enum {
    SearchLinePrefixType_Null = 0,
    SearchLinePrefixType_PathInfo,
    SearchLinePrefixType_ViewResult,
} SearchLinePrefixType;

typedef struct _tagSearchLinePrefix {
    unsigned type : 2;
    unsigned offset : 20; // result offset
    unsigned len : 8;     // result len
    unsigned displayPrefixLen : 6;
    unsigned displayCharOffset : 28;
    union {
        AppSearchResult *appResult = nullptr;
        FileContentSearchResult *fileCententResult;
    };
} SearchLinePrefix;

class FileInfo
{
public:
    int codePage         = FILE_ENCODE_NONE;
    bool bHasBom         = false;
    EnterMode *enterMode = nullptr;
    std::wstring encodeName;
    std::wstring filePath;
    int fileSize = 0;
    FILETIME lastWriteTime;
    void Clear()
    {
        fileSize  = 0;
        bHasBom   = false;
        codePage  = FILE_ENCODE_NONE;
        enterMode = nullptr;
        encodeName.clear();
        filePath.clear();
        // A cleared file must not keep the stamp of the previous one: the reload
        // check compares against it to detect external modifications.
        lastWriteTime = FILETIME{};
    }
    bool IsValid()
    {
        return fileSize > 0 || !filePath.empty() || codePage != FILE_ENCODE_NONE || enterMode != nullptr;
    }
};

typedef enum {
    TextModifyType_Insert = 0,
    TextModifyType_DeleteRegion,
    TextModifyType_DeleteForwardChar,
    TextModifyType_AppendTextInNewLine,
    TextModifyType_DeleteBackwardChar
} TextModifyType;

typedef enum {
    FileStatus_None       = 0,
    FileStatus_Lines      = 1 << 0,
    FileStatus_LogicLines = 1 << 1,
    FileStatus_Size       = 1 << 2,
    FileStatus_Modify     = 1 << 3,
    FileStatus_SavedToFile = 1 << 4,
} FileStatus;

enum ZW_LANG_ATTRI {
    ZW_LANG_ATTRI_KEYWORD_CASE       = 1 << 0,
    ZW_LANG_ATTRI_ALL_SPACE          = 1 << 1,
    ZW_LANG_ATTRI_ALL_ENTER          = 1 << 2,
    ZW_LANG_ATTRI_SEM_ENTER          = 1 << 3,
    ZW_LANG_ATTRI_No_CaseVarToPredef = 1 << 4,
    ZW_LANG_ATTRI_NO_SEM             = 1 << 5,
    ZW_LANG_ATTRI_NO_FileType        = 1 << 6,
    ZW_LANG_ATTRI_SoftTab            = 1 << 8,
};

typedef struct _tagTextModifyPara {
    TextModifyType modifyType;
    int flags = 0;
    ZwPoint ptStartRowCol;
    ZwPoint ptEndRowCol;
    ZwPoint ptCaret;
    ZwStringA text;
    int charCount = 0;
} TextModifyPara;

class AbstractObject
{
public:
    virtual ~AbstractObject(){};
};

typedef struct _tagCodePages {
    int codePage;
    std::wstring name;
} CodepageInfo;

EDITOR_MODEL_API void Init();
EDITOR_MODEL_API void UnInit();
} // namespace editor_model
#include "editor/EditorModel/line/LineIterator.h"
#include "editor/EditorModel/line/TextLine.h"
#include "editor/EditorModel/line/LogicLine.h"
#include "editor/EditorModel/io/EditorSetting.h"
#include "editor/editormodel/textbuffer/TextModelMgr.h"
#include "editor/EditorModel/io/EditorFile.h"
#include "editor/EditorModel/modify/TextModify.h"
#include "editor/EditorModel/modify/ModifyRecords.h"
#include "editor/editormodel/textbuffer/TextModel.h"
#include "editor/EditorModel/line/BufferLine.h"
#include "editor/EditorModel/core/EditorRBTree.h"
#include "editor/EditorModel/textbuffer/TextMemPool.h"
#include "editor/EditorModel/utils/EditorModelUtils.h"
#include "editor/EditorModel/line/LineWrapperHelp.h"
