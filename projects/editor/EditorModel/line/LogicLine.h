#pragma once
#include "TextLine.h"

namespace editor_model
{
  class EDITOR_MODEL_EXPORT LogicLine:public TextLine
  {
  public:
    LogicLine():TextLine(nullptr){}
    LogicLine(TextModel *TextTree):TextLine(TextTree) {}
    ~LogicLine() {}
    bool GoNextLogicLine();
    bool GoPreLogicLine();

    bool GoNextLine(bool bLastLogicLine);
    bool GoPreLine(bool bLastLogicLine);

    bool IsLastWrapperLine();
    bool GotoSubLine(int offset);
    bool GotoLogicLine(int logicLine);
    bool GotoLine(int line, bool lastLogicLine);
    bool GotoLineCol(int line, int col);
    bool DocToLine(double docy, LONG& line, double& outDocPos);
    bool DocToCol(double docx, LONG& col, double& outDocPos, LineIterator& lineit);
    bool DocToLineCol(const point& ptDoc, ZwPoint& ptLineCol, point& outDocPos);
    bool LineColToDoc(const ZwPoint& ptLineCol, point& ptDoc);
    bool IsValid() { return TextLine::IsValid() && _p_data != nullptr; }
    int  GetLogicLine() { return  TextLine::GetLogicLine() + _sublineIndex; }
    
    int  GetLogicCharCount();
    int  GetLogicLineLen();
    auto GetData() {return _p_data;}
  public:
    p_line_wrap_info* _wrapperInfo = nullptr;
    unsigned char* _p_data = nullptr;
    int _str_len = 0; // some time,it point to auto wrapper line
    int _ch_offset = 0;
    int _sublineIndex = 0;

  private:
    void _initLogicData(bool bLastLogicLine = FALSE);
  };
}