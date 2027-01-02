#pragma  once
#include "PrettyUtils/ui/theme/ThemeTypes.h"

namespace editor_app {
  struct TextDrawContext;

  class LineTokenizer
  {
  public:
    void TokenizerLine(TextDrawContext& drawContext);
    void StartDrawNewLine(editor_model::LogicLine& logicLine);

  private:
    editor_model::LineIterator iter;
    int _curTokenEndChPos = -1;
    int _curTokenStartChPos = -1;
    int _tokenType = static_cast<int>(pretty_theme::ColorId::EditorFront);
    int _currenState = static_cast<int>(pretty_theme::ColorId::EditorFront);
    bool preCharIsBound = true;
    bool _isValid       = false;
  };
}