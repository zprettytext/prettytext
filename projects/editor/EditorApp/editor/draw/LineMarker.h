#pragma  once

namespace editor_app {
  class LineMarker
  {
  public:
    LineMarker(EditorView* pParentView);
    float GetWidth();
    void  SetMaxLineNumber(int nLineNumber);
    //inline void SetWidth(int width){_width = width;}
    void DrawLineMarker(TextDrawContext& drawContext, editor_model::LogicLine& startDrawLogicLine, rect startLineRegion);
  private:
    EditorView* _editView = nullptr;
    float            _lineNumberWidth = 50;
    //DRAWTEXTPARAMS  _drawPara;
    int             _lineDigits = 0;
  };
}