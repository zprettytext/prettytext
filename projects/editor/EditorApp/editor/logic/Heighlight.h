#pragma  once
#include "editor/utils/FindStringMmTrie.h"

namespace editor_app {
  struct TextDrawContext;
  class Highlight
  {
  public:
    Highlight(EditorModel* _pModel);
    BOOL Reset();

    ~Highlight()
    {

    }

    int  UnHeightlightText(unsigned char* pText, int len, int nType, BOOL forceRepaint = FALSE);
    void GetHeightlightInfo(TextDrawContext& drawContext);
    int  HeightlightSelectText(const unsigned char* pText, int len, int heightType = ZW_FINDSTR_ATTRI_SELECT);
    int  HeightlightText(const ZwStringA& text);
    BOOL GetCaretTextInHeightlight(const ZwPoint& ptLineCol, ZwStringA* pText = NULL);
    void SetIsCase(bool isCase) { _findStringMemTrie.SetIsCase(isCase); }
  public:
    EditorModel* _pModel;
    FindStringMmTrie      _findStringMemTrie;
    unsigned char* _pSingleSelText;
    int                     _singeSelTextLen;
  };
}