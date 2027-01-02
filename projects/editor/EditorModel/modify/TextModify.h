#pragma once
#pragma warning(disable : 4355)

#include "editor/EditorModel/utils/TextLineParser.h"
#include "ModifyGroup.h"

namespace editor_model
{
#define LINE_OPERATE_ADJUST_CARET LINE_OPERATE_CARET_AFTER_BEGIN | LINE_OPERATE_CARET_AFTER_END
enum BLOCK_MOD_INFO {
  BLOCK_MODINFO_IN_START_STRPOS  = 1 << 0,
  BLOCK_MODINFO_IN_END_STRPOS    = 1 << 1,
  BLOCK_MODINFO_OUT_START_STRPOS = 1 << 3,
  BLOCK_MODINFO_OUT_END_STRPOS   = 1 << 4,
  BLOCK_MODINFOSTART_LINE        = 1 << 5,
};

class ModifyGroup;
class TextModel;
class TextModify
{
public:
  TextModify(TextModel *textTree, ModifyGroup *groupLineModify);
  ~TextModify();
  bool ExecuteModify(const TextModifyPara &paras);

  int DeleteTextBlock();
  int InsertTextBlock();
  int GetTextInRegion();
  void AppendTextInNewLine(const unsigned char *data, int len,TextLine &appendline);
  void AppendText(unsigned char* data, int len,int insertFlags);
  int AppendLines(int lines, bool blank = true);
  int DeleteLines(int from, int to);
  int AppendLinesBeforeBegin(int count, bool blank = true);
private:
  void PreProcess();
  void AfterProcess();
  int InsertLines(TextLine &afterLine, int count, bool blank);
  int DeleteLines(TextLine& afterLine, int count, bool fromCurrentLine = false);
  TextLineTrait *GetLineTrait();
  void AdjustCaret();
  int MoveFormTo();
  int MoveForward(int ch_number);
  int MoveBackward(int ch_number);

public:
  ZwStatus _flags;
  ZwPoint _ptStartRowCol;
  ZwPoint _ptEndRowCol;
  ZwPoint _ptOutEndRowCol;
  ZwPoint _ptCaret;
  int _strStart         = 0;
  int _start_logic_line = 0;
  TextLineParser _textParser;
  ModifyGroup *_groupLineModify = nullptr;
  TextModel *_textTree      = nullptr;
#ifndef FINAL_RELEASE
    unsigned          _before_mod_crc = 0;
#endif
private:
};
} // namespace editor_model