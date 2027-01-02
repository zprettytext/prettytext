#pragma  once
//#include "assist/ZwTextParser.h"
//#include "syntax/ZwSyntax.h"

//#define  IS_NEWLINE_CHAR(ch) ((ch) == 0x0a || (ch) == 0x0d)
#define  MAX_LINE_LEN 0x3fffffff
//union KeyState
//{
//  LPARAM lparam;
//  struct
//  {
//    unsigned nRepeatCount : 16;
//    unsigned nScanCode : 8;
//    unsigned nExtended : 1;
//    unsigned nReserved : 4;
//    unsigned nContext : 1;
//    unsigned nPrev : 1;
//    unsigned nTrans : 1;
//  };
//};

//typedef struct _tagDrawRegionCtx {
//  ZwEditorView*        _editView;
//  Selection*         _pSelection;
//  ZwSearchViewItem*   _pSearchItem;
//  Highlight*         _pHeight;  
//  int                  _search_str_len;
//} DRAWREGIONCTX;

namespace editor_app {
  class LineHandler
  {
  public:
    static bool _sGlobalCopyLine;
    static uint32_t _sCrcGlobalCopyLine;
  public:
    LineHandler(EditorModel* editorModel, EditorView* editorView);
    ~LineHandler();
    bool HandleText(context const& ctx, text_info info_);
    void OnBackspaceKey();
    void OnEnterKey();
    void OnDeleteKey();
    void OnTabKey(int modifiers = 0);
    void OnPasteCmd(bool useHtml);
    void WrapperLine(editor_model::TextLine& textLine, bool wrapperByChar);
    void OnCopyCmd();
    void OnHeightLightCmd();
    void OnUnHeightLightCmd();
    void OnCutCmd();
    void OnCmdAutoWrapper();
    bool HandleKey(context const& ctx, key_info k);
    void WrapperAllLine(bool force = false);
    void DelLineWrapperAll();
    void IndentSelectRegion(BOOL bAddIndent);
    void draw(context const& ctx);
    void UpdateHScrollOnVScrollChange();
    void AddNote(BOOL bAdd);
    void InsertTextAtCaret(const ZwStringA& text, bool deleteSelection, editor_model::AbstractObject *obj = nullptr);
  public:
    EditorModel* _editorModel = nullptr;
    EditorView*  _editorView = nullptr;
    float  _wrapper_width = 0.f;
  private:
    BOOL   _getFirstLine(rect rcDisplay, editor_model::LogicLine& logicDrawLine, rect& rcLine);
    // Shift+Tab without a selection: unindent the caret line.
    void   UnindentCaretLine();
    // Removes one indent level from the line and returns the removed char count.
    int    UnindentLine(EditorModel *model, editor_model::TextLine &textLine, int line,
                        editor_model::AbstractObject *modifyGroup);
  };
}