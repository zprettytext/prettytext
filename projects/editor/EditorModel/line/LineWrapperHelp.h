#pragma  once
#include <vector>
#include "TextLine.h"

namespace editor_model
{
  class EDITOR_MODEL_EXPORT LineWrapperHelp
  {
  public:
    LineWrapperHelp(TextModel *textTree,float wrapper_width = -1);
    BOOL DoLineWrapper(TextLine &textline,bool wrapperByChar);
    ~LineWrapperHelp()
    {

    }
  public:
    unsigned char* _pSyntaxBuf = nullptr;
    float               _wrapper_width;
    int               _AdjustChPos;
    std::vector<p_line_wrap_item>_wrapperItems;
    std::unique_ptr<TextDrawContext>_textDrawContext = nullptr;
    TextModel* _textTree = nullptr;
  private:
    bool getNextLogicLineByWord(LineIterator& lineIt, bool bIsLineHasWrapper);
    bool getNextLogicLineByChar(LineIterator& lineIt, bool bIsLineHasWrapper);
  };
}