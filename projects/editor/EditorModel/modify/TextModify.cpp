#include "stdafx.h"
#include "TextModify.h"
#include "ModifyGroup.h"
#include "EditorModel/textbuffer/TextModel.h"
#include "EditorModel/line/LineWrapperHelp.h"

namespace editor_model
{

#define RECORD_FLAGS TEXT_RECORD_CARET | TEXT_RECORD_SELECT

TextModify::TextModify(TextModel *textTree, ModifyGroup *groupLineModify)
{
  ZWASSERT(textTree);
  ZWASSERT(groupLineModify);
  _textTree        = textTree;
  _groupLineModify = groupLineModify;
}

TextModify::~TextModify()
{
  AfterProcess();
}

bool TextModify::ExecuteModify(const TextModifyPara &paras)
{
  _ptCaret = paras.ptCaret;
  _flags.SetEntireStatus(paras.flags);
  switch (paras.modifyType) {
  case TextModifyType_Insert: {
    _ptStartRowCol = paras.ptStartRowCol;
    PrettyBuffer normalized(paras.text.c_str(), paras.text.GetLength());
    int newLen = NormalizeNewlineToLf(normalized.UCharData(), normalized.Size(), normalized.UCharData());
    normalized.SetSize(newLen);
    _textParser.Attach(normalized.UCharData(), newLen);
    InsertTextBlock();
    return true;
  }
  case TextModifyType_DeleteForwardChar:
    _ptStartRowCol = paras.ptStartRowCol;
    if (MoveForward(paras.charCount) > 0) {
      DeleteTextBlock();
      return true;
    }
    break;
  case TextModifyType_DeleteBackwardChar:
    _ptEndRowCol = paras.ptEndRowCol;
    if (MoveBackward(paras.charCount) > 0) {
      DeleteTextBlock();
      return true;
    }
    break;
  case TextModifyType_DeleteRegion:
    _ptStartRowCol = paras.ptStartRowCol;
    _ptEndRowCol   = paras.ptEndRowCol;
    if (MoveFormTo() >= 0) { //todo check ==0 case
      DeleteTextBlock();
      return true;
    }
    break;
  default: break;
  }

  return false;
}

void TextModify::PreProcess()
{
   
#ifndef FINAL_RELEASE
    _before_mod_crc = _textTree->GetAllTextCrc32();
#endif
  NormalizePoint(_ptStartRowCol,_ptEndRowCol);
  if (!_flags.GetStatus(LINE_OPERATE_INSERT)) {
    GetTextInRegion();
  }
}

void TextModify::AfterProcess()
{
  if (_textTree->IsAutoWrapper() && !_textTree->GetStatus().GetStatus(ZwModel_Attri_Console)) {
    auto width =  _textTree->GetTextRegionWidth();
    if (width > 0) {
      int line_number = _ptStartRowCol.y;
      LineWrapperHelp lineWrapperHelp(_textTree, width);
      TextLine textline(_textTree, line_number, false);
      if (!textline.IsValid())
      {
        return;
      }
      do {
        lineWrapperHelp.DoLineWrapper(textline, false);
        line_number++;
      } while (line_number <= _ptOutEndRowCol.y && textline.NextLine());
    }
  }
  //ZWASSERT(crcVal == _textTree->GetAllTextCrc32());
  AdjustCaret();
  if (_flags.GetStatus(LINE_OPERATE_END_SELECT)) {
      _textTree->SetSelectRegion(_ptStartRowCol, _ptOutEndRowCol, false);
  }
}

void TextModify::AdjustCaret()
{
  int fileLines = _textTree->GetLines();
  if (fileLines == 0)
  {
      return;
  }
 
  if (_flags.GetStatus(LINE_OPERATE_ADJUST_CARET)) {
    int nCaretY = 0;
    if (_flags.GetStatus(LINE_OPERATE_CARET_AFTER_END)) {
      nCaretY = _ptOutEndRowCol.y;

      if (nCaretY >= _textTree->GetLines()) {
        nCaretY = fileLines - 1;
      }
      _textTree->SetCaretPos(ZwPoint(_ptOutEndRowCol.x, nCaretY),true);
    } else {
      nCaretY = _ptStartRowCol.y;
      if (nCaretY >= fileLines) {
        nCaretY = fileLines - 1;
      }
      _textTree->SetCaretPos(ZwPoint(_ptOutEndRowCol.x, nCaretY),true);
    }
  } else if (ComparePoint(_ptStartRowCol, _ptCaret) < 0) {
    ZwPoint newCaretPos(_ptCaret);
    if (_flags.GetStatus(LINE_OPERATE_INSERT)) {
      if (ComparePoint(_ptStartRowCol, _ptCaret) < 0) {
        if (_ptCaret.y > _ptStartRowCol.y) {
          newCaretPos.y += _ptOutEndRowCol.y - _ptStartRowCol.y;
        } else {
          if (_ptOutEndRowCol.y == _ptStartRowCol.y) {
            newCaretPos.x += _ptOutEndRowCol.x - _ptStartRowCol.x;
          } else {
            newCaretPos.x = _ptOutEndRowCol.x;
            newCaretPos.y += _ptOutEndRowCol.y - _ptStartRowCol.y;
          }
        }
      }
    } else {
      if (ComparePoint(_ptEndRowCol, _ptCaret) >= 0) {
        newCaretPos = _ptStartRowCol;
      } else {
        if (_ptEndRowCol.y == _ptCaret.y) {
          if (_ptEndRowCol.y == _ptStartRowCol.y) {
            newCaretPos.x -= _ptEndRowCol.x - _ptStartRowCol.x;
          } else {
            newCaretPos.x -= _ptEndRowCol.x;
          }
        }
        newCaretPos.y -= _ptEndRowCol.y - _ptStartRowCol.y;
      }
    }
    _textTree->SetCaretPos(ZwPoint(newCaretPos.x, newCaretPos.y),true);
  }
  else
  {
      _textTree->MakeCaretPosValid();
  }

  if (!_flags.GetStatus(LINE_NOMAKECARET_VISIABLE)) {
    _groupLineModify->MakeCaretVisable();
  }
  _groupLineModify->SetUpdateHScrollBar();
}

int TextModify::DeleteTextBlock()
{
  DEBUG_OUTPUT_POS
  PreProcess();

  TextLine startLine(_textTree);
  if (!startLine.GotoLine(_ptStartRowCol.y, false)) {
    return -1;
  }

  if (_ptEndRowCol.y == _ptStartRowCol.y) {
    if (_ptStartRowCol.x == 0 && _ptEndRowCol.x == INT_MAX && startLine.PreLine())
    {
      DeleteLines(startLine, 1);
    }
    else
    {
      startLine.DeleteText(_ptStartRowCol.x, _ptEndRowCol.x);
    }
  } else {
    LineIterator line_iter1(&startLine);
    line_iter1.GotoChPos(_ptStartRowCol.x);

    TextLine textLine2(_textTree);
    if (textLine2.GotoLine(_ptEndRowCol.y, false)) {
      LineIterator line_iter2(&textLine2);
      line_iter2.GotoChPos(_ptEndRowCol.x);

      startLine.SetLength((int)line_iter1.StrPos());
      startLine.AppendText(line_iter2.GetCurrentPosData(), textLine2.GetLength() - (int)line_iter2.StrPos());
      int com = 0; //todo fix this code
      if (startLine.GetLength() == 0)
      {
        startLine.PreLine();
        com++;
      }
      DeleteLines(startLine, _ptEndRowCol.y - _ptStartRowCol.y + com);
    }
  }

  _textTree->ChangeFileSize(-_textParser._len);
  _textTree->AddModifyRecord(this);

  _ptOutEndRowCol = _ptStartRowCol;
  _groupLineModify->OnEndModify(_ptStartRowCol, _ptEndRowCol, _ptStartRowCol, _ptOutEndRowCol, FALSE);
  return 0;
}

int TextModify::InsertTextBlock()
{
  DEBUG_OUTPUT_POS;
  if (_textParser._len == 0)
    return 0;

  TextLine startLine(_textTree);
  if (!startLine.GotoLine(_ptStartRowCol.y, false)) {
    return 0;
  }

  _flags.SetStatus(LINE_OPERATE_INSERT);
  _ptEndRowCol = _ptStartRowCol;
  PreProcess();

  TextLineTrait *pTrait = _textTree->GetLineTrait();
  p_line_info firstLine;
  _textParser.GetOneLine(&firstLine);

  if (firstLine._enter_type == EnterMode_Null) {
    int strPos = startLine.StrPos(_ptStartRowCol.x);
    if (strPos >= 0) {
      startLine.Insert(_textParser._pTxt, strPos, (int)_textParser._len);
    }
    _ptEndRowCol.x += utf8_ch_number(_textParser._pTxt, (int)_textParser._len);
  } else {
    p_line_info lineInfo;
    BOOL hasSuffix = FALSE;
    int lines      = _textParser.GetLineNumber();
    _ptEndRowCol.y = _ptStartRowCol.y + lines;
    InsertLines(startLine, lines, false);
    TextLine currentLine(startLine);
    while (_textParser.GetOneLine(&lineInfo)) {
      currentLine.NextLine();
      currentLine.AppendText(lineInfo._text, lineInfo._len);
      if (lineInfo._enter_type == EnterMode_Null) {
        hasSuffix = TRUE;
        break;
      }
    }

    LineIterator lineIt(&startLine);
    lineIt.GotoChPos(_ptStartRowCol.x);
    if (hasSuffix) {
      currentLine.AppendText(lineIt.GetCurrentPosData(), (int)lineIt.RightLen()); //add start line suffix
      _ptEndRowCol.x = utf8_ch_number(lineInfo._text, lineInfo._len);
    } else {
      currentLine.NextLine();
      currentLine.AppendText(lineIt.GetCurrentPosData(), (int)lineIt.RightLen());//add start line suffix
      _ptEndRowCol.x = 0;
    }
    startLine.SetLength((int)lineIt.StrPos());
    startLine.AppendText(firstLine._text, firstLine._len);
  }

  _textTree->AddModifyRecord(this);
  _textTree->ChangeFileSize(_textParser._len);
  _ptOutEndRowCol = _ptEndRowCol;
  /*if (_editView->_pModel->_searViewItem)
    {
      _editView->_pModel->_searViewItem->OnInsertText(_ptStartRowCol, _ptOutEndRowCol);
    }*/
  _groupLineModify->OnEndModify(_ptStartRowCol, _ptStartRowCol, _ptStartRowCol, _ptOutEndRowCol, TRUE);
  return 0;
}

int TextModify::GetTextInRegion()
{
  TextLine textLine(_textTree);
  if (!textLine.GotoLine(_ptStartRowCol.y, false)) {
    return 0;
  }
  _textParser.Reset();

  TextLineTrait *pTrait = _textTree->GetLineTrait();
  intptr_t fileSize     = _textTree->GetFileSize() + ZWSIZE_MB;
  bool isConsole        = _textTree->IsConsoleMode();
  bool isFirstLine      = true;

  _textParser.InitVirtualBuffer((int)fileSize);

  ZwVirtuallLinearMemBuf *pVBuf = _textParser._pVirtualBuf;
  unsigned char *pText          = _textParser._pVirtualBuf->_pAddress;

  if (_ptStartRowCol.y == _ptEndRowCol.y) {
    pVBuf->CheckValidLenAppend(textLine.GetLength() + 2);
    pText += textLine.GetText(_ptStartRowCol.x, _ptEndRowCol.x, pText);
  } else {
    int appendLen = 0;
    for (int i = _ptStartRowCol.y; i <= _ptEndRowCol.y; i++) {
        if (!isFirstLine && isConsole && !textLine.IsComboPreLine())
        {
            pVBuf->CheckValidLenAppend(1);
            memcpy(pText, "\n", 1);
            pText += 1; 
        }
      if (!pVBuf->CheckValidLenAppend(textLine.GetLength() + 2))
        break;
      if (i == _ptStartRowCol.y) {
        appendLen = textLine.GetText(_ptStartRowCol.x, -1, pText);
       
      } else if (i == _ptEndRowCol.y) {
        appendLen = textLine.GetText(0, _ptEndRowCol.x, pText);
      } else {
        appendLen = textLine.GetLength();
        memcpy(pText, textLine.Buffer(), appendLen);
      }

      textLine.NextLine();
      isFirstLine = false;
      pText += appendLen;
    }
  }

  *pText           = 0;
  _textParser._len = (int)(pText - _textParser._pVirtualBuf->_pAddress);

  return 0;
}

TextLineTrait *TextModify::GetLineTrait()
{
  return _textTree->GetLineTrait();
}

// move by start pos and end pos
int TextModify::MoveFormTo()
{
  TextLineTrait *pline_trait = GetLineTrait();

  int x1 = _ptStartRowCol.x;
  int y1 = _ptStartRowCol.y;

  _textParser._len = 0;

  TextLine start_line(_textTree);
  if (!start_line.GotoLine(y1, false))
  {
    return false;
  }
  
  LineIterator line_iter(&start_line);

  int str_pos = 0;

  line_iter.GotoChPos(x1);
  str_pos   = (int)line_iter.StrPos();
  _strStart = str_pos;
  str_pos   = start_line.GetLength() - str_pos;

  while (y1 < _ptEndRowCol.y) {
    _textParser._len += str_pos;

    if (!start_line.NextLine()) {
      break;
    }

    str_pos = 0;
    if (!(_flags.GetStatus(LINE_OPERATE_SKIP_HIDELINE)) || start_line.IsVisiable()) {
      str_pos = start_line.GetLength();
    }

    y1++;
    x1 = 0;
  }

  if (start_line.GetLineNumber() == _ptEndRowCol.y && (x1 < _ptEndRowCol.x)) {
    LineIterator line_iter(&start_line);
    line_iter.GotoChPos(x1);

    while (x1 < _ptEndRowCol.x) {
      x1++;
      _textParser._len += line_iter._ch_len;
      if (line_iter.is_go_end())
        break;
      line_iter.step_next(); // should not failed
    }
  }

  return (int)_textParser._len;
}

// move by logic len and start pos
int TextModify::MoveForward(int ch_number)
{
  TextLineTrait *pline_trait = GetLineTrait();

  TextLine start_line(_textTree);
  start_line.GotoLine(_ptStartRowCol.y, false);
  LineIterator line_iter(&start_line);

  _ptEndRowCol = _ptStartRowCol;
  line_iter.GotoChPos(_ptStartRowCol.x);
  _strStart        = (int)line_iter.StrPos();
  _textParser._len = 0;

  while (ch_number > 0) {
    while (ch_number && !line_iter.is_go_end()) {
      ch_number--;
      _textParser._len += line_iter._ch_len;
      _ptEndRowCol.x++;
      line_iter.step_next();
    }

    if (ch_number > 0) {
      if (!start_line.NextLine())
        break;

      line_iter.attach(&start_line);

      _ptEndRowCol.x = 0;
      _ptEndRowCol.y--;
    }
  }

  if (line_iter.is_go_end()) {
    if (!start_line.NextLine()) {
      // last line last enter should not be delete
      _textParser._len -= start_line.GetEnterLen();
      _ptEndRowCol.x--; // need to be check
    } else {
      // go to next line start
      _ptEndRowCol.y++;
      _ptEndRowCol.x = 0;
    }
  }
  return (int)_textParser._len;
}

int TextModify::MoveBackward(int ch_number)
{
  if (ch_number == 0)
    return 0;
  TextLineTrait *pline_trait = GetLineTrait();

  TextLine start_line(_textTree);
  start_line.GotoLine(_ptEndRowCol.y, false);
  LineIterator line_iter(&start_line);

  _ptStartRowCol = _ptEndRowCol;

  line_iter.GotoChPos(_ptEndRowCol.x);
  _strStart = (int)line_iter.StrPos();

  _textParser._len = 0;
  while (ch_number > 0) {
    while (ch_number && line_iter.prev()) {
      ch_number--;
      _textParser._len += line_iter._ch_len;
      _ptStartRowCol.x--;
    }

    if (ch_number > 0) {
      if (!start_line.PreLine())
        break;

      line_iter.attach(&start_line);

      line_iter.go_end(TRUE, TRUE);
      ch_number--;
      _textParser._len += line_iter._ch_len;

      _ptStartRowCol.y--;
      _ptStartRowCol.x = line_iter._chPos;
    }

    _strStart = (int)line_iter.StrPos();
  }

  return (int)_textParser._len;
}

int TextModify::InsertLines(TextLine &afterLine, int count, bool blank)
{
  ZWASSERT(afterLine.IsValid() && count >= 0);
  if (count <= 0) {
    return 0;
  }

  if (afterLine.InsertLinesAfterNoSkipBlock(count)) {
    return count;
  }

  int addedLines         = 0;
  EditorRBTreeNode *startNode    = afterLine._currentNode;
  EditorRBTreeNode *tailNode = nullptr;

  //spit start node to two node
  if (startNode->customData._itemcount > afterLine._offset + 1) {
    void *buffer = _textTree->GetLineTrait()->_pMemPool->malloc_buffer(sizeof(EditorRBTreeNode));
    tailNode         = new (buffer) EditorRBTreeNode();

    int copyCount = startNode->customData._itemcount - afterLine._offset - 1;
    EditorRBTreeDelta delta;
    _textTree->GetLineMetadata(startNode, afterLine._offset + 1, startNode->customData._itemcount - 1, delta);
    
    memcpy(&tailNode->customData._data[0], &startNode->customData._data[afterLine._offset + 1],
      sizeof(NormalLine) * copyCount);
    // The copied BufferLines still point their _head at startNode; retarget them.
    for (int i = 0; i < copyCount; i++) {
      tailNode->customData._data[i].AdjustBuflintHeaderOnMoveCopy();
    }

    startNode->customData._itemcount -= copyCount;
    tailNode->customData._itemcount = copyCount;
    tailNode->selfDelta             = delta;

    int maxAddLines = TEXT_BLOCK_ITEM_COUNT - afterLine._offset - 1;
    if (maxAddLines > count) {
      maxAddLines = count;
    }

    delta = -delta;
    delta._lines += maxAddLines;
    delta._logicLines += maxAddLines;
    addedLines += maxAddLines;
    startNode->customData._itemcount += addedLines;
    startNode->customData.InitLines(afterLine._offset + 1, addedLines);
    _textTree->UpdateLineMetadata(startNode, delta);
  }

  while (addedLines < count) {
    void *buffer = _textTree->GetLineTrait()->_pMemPool->malloc_buffer(sizeof(EditorRBTreeNode));
    auto node    = new (buffer) EditorRBTreeNode();
    int maxLines = count - addedLines;
    if (maxLines > TEXT_BLOCK_ITEM_COUNT) {
      maxLines = TEXT_BLOCK_ITEM_COUNT;
    }
    node->selfDelta._lines      = maxLines;
    node->selfDelta._logicLines = maxLines;
    node->customData._itemcount = maxLines;
    node->customData.InitLines(0, maxLines);
    _textTree->InsertTextNodeRight(startNode, node);
    startNode = node;
    addedLines += maxLines;
  }
  _textTree->InsertTextNodeRight(startNode, tailNode);

  return addedLines;
}

int TextModify::AppendLinesBeforeBegin(int count, bool blank)
{
  int addedLines = 0;
  TextLine start_line(_textTree);
  start_line.GotoLine(0, false);
  EditorRBTreeNode *p = start_line._currentNode;
  while (addedLines < count) {
    void *buffer = _textTree->GetLineTrait()->_pMemPool->malloc_buffer(sizeof(EditorRBTreeNode));
    auto node    = new (buffer) EditorRBTreeNode();
    int maxLines = count - addedLines;
    if (maxLines > TEXT_BLOCK_ITEM_COUNT) {
      maxLines = TEXT_BLOCK_ITEM_COUNT;
    }
    node->selfDelta._lines      = maxLines;
    node->selfDelta._logicLines = maxLines;
    node->customData._itemcount = maxLines;
    node->customData.InitLines(0, maxLines);
    _textTree->InsertTextNodeRight(p, node);
    p = node;
    addedLines += maxLines;
  }

  if (blank) {
    for (int i = 0; i < count; i++) {
      start_line.NextLine();
      start_line.AppendText((const unsigned char*)"\n", 1);
    }
  }
  return addedLines;
}

// void TextModify::MergeLinesToNextBlock(TextLine &afterLine)
//{
//  ZWASSERT(afterLine.IsValid());
//
//  EditorRBTreeNode *p = afterLine._currentNode;
//
//  int srcCanCopyLines = p->customData._itemcount - afterLine._offset -1;
//  if (srcCanCopyLines == 0)
//  {
//    return;
//  }
//
//  auto tmp            = p->next();
//  if (nullptr != tmp && tmp != EditorRBTreeNode::SENTINEL) {
//    int copyLines = TEXT_BLOCK_ITEM_COUNT - tmp->customData._itemcount;
//    if (copyLines > srcCanCopyLines)
//    {
//      copyLines = srcCanCopyLines;
//    }
//
//    if (copyLines > 0) {
//      EditorRBTreeDelta delta;
//      for (int i = 0; i < copyLines; i++) {
//        delta._lines -= 1;
//        delta._logicLines -= p->customData._data[p->customData._itemcount - copyLines + i].GetLogicLines();
//      }
//
//      memmove(&tmp->customData._data[copyLines], &p->customData._data[0],
//        sizeof(NormalLine) * (tmp->customData._itemcount - copyLines));
//
//      memcpy(&tmp->customData._data[0], &p->customData._data[p->customData._itemcount - copyLines],
//        sizeof(NormalLine) * copyLines);
//
//      tmp->customData._itemcount += copyLines;
//      p->customData._itemcount -= copyLines;
//
//      _textTree->UpdateLineMetadata(p, delta);
//      _textTree->UpdateLineMetadata(tmp, -delta);
//    }
//  }
//}

// void TextModify::MergeLinesToPrevBlock(TextLine &afterLine)
//{
//  ZWASSERT(afterLine.IsValid());
//  EditorRBTreeNode *p = afterLine._currentNode;
//  int srcCanCopyLines = afterLine._offset;
//  if (srcCanCopyLines == 0) {
//    return;
//  }
//
//  auto tmp            = p->prev();
//
//  if (nullptr != tmp && tmp != EditorRBTreeNode::SENTINEL) {
//    int copyLines = TEXT_BLOCK_ITEM_COUNT - tmp->customData._itemcount;
//    if (copyLines > srcCanCopyLines) {
//      copyLines = srcCanCopyLines;
//    }
//    if (copyLines > 0) {
//      EditorRBTreeDelta delta;
//      for (int i = 0; i < copyLines; i++) {
//        delta._lines -= 1;
//        delta._logicLines -= p->customData._data[i].GetLogicLines();
//      }
//
//      memcpy(&tmp->customData._data[tmp->customData._itemcount], &p->customData._data[0],
//        sizeof(NormalLine) * copyLines);
//      memmove(&p->customData._data[0],&p->customData._data[copyLines], sizeof(NormalLine) * copyLines);
//
//      tmp->customData._itemcount += copyLines;
//      p->customData._itemcount += copyLines;
//
//      _textTree->UpdateLineMetadata(p, delta);
//      _textTree->UpdateLineMetadata(tmp, -delta);
//      afterLine._line += delta._lines;
//      afterLine._logicLine += delta._logicLines;
//    }
//  }
//}

int TextModify::DeleteLines(TextLine &afterLine, int count, bool fromCurrentLine)
{
  ZWASSERT(afterLine.IsValid() && count >= 0);

  if (count <= 0) {
    return 0;
  }
 
  int adjustOffset = (fromCurrentLine ? 0 : 1);
  int startIndex   = afterLine._offset + adjustOffset;

  EditorRBTreeNode *startNode = afterLine._currentNode;
  EditorRBTreeDelta delta;

  int deletedLines = startNode->customData._itemcount - afterLine._offset - adjustOffset;
  if (deletedLines > count) {
    deletedLines = count;
  }

  _textTree->GetLineMetadata(startNode, afterLine._offset + adjustOffset, afterLine._offset + adjustOffset + deletedLines - 1, delta);
  delta = -delta;
  if (!delta.IsZero()) {
    int offset = afterLine._offset + adjustOffset;
    // Release the removed lines' owned buffers before their descriptors are
    // overwritten by the shift.
    _textTree->ReleaseLineRange(startNode, offset, offset + deletedLines - 1);
    const int movedLines = startNode->customData._itemcount - offset - deletedLines;
    memmove(&startNode->customData._data[offset], &startNode->customData._data[offset + deletedLines],
      sizeof(NormalLine) * movedLines);
    for (int i = 0; i < movedLines; i++) {
      startNode->customData._data[offset + i].AdjustBuflintHeaderOnMoveCopy();
    }

    startNode->customData._itemcount -= deletedLines;
    _textTree->UpdateLineMetadata(startNode, delta);
  }

  auto tmp = startNode->next();
  if (startNode->customData._itemcount == 0) {
    _textTree->Delete(startNode);
  }
  startNode = tmp;

  while (nullptr != startNode && startNode != EditorRBTreeNode::SENTINEL && deletedLines < count) {
    if (startNode->customData._itemcount + deletedLines > count) {
      break;
    }

    deletedLines += startNode->customData._itemcount;
    auto tmp = startNode->next();
    _textTree->DeleteTextNode(startNode);
    startNode = tmp;
  }

  if (nullptr == startNode || startNode == EditorRBTreeNode::SENTINEL) {
    return deletedLines;
  }

  if (deletedLines < count) {
    int delLines     = count - deletedLines;
    int moveElements = startNode->customData._itemcount - delLines;

    EditorRBTreeDelta delta;
    _textTree->GetLineMetadata(startNode, 0, delLines - 1, delta);

    _textTree->ReleaseLineRange(startNode, 0, delLines - 1);
    memmove(&startNode->customData._data[0], &startNode->customData._data[delLines], sizeof(NormalLine) * moveElements);
    for (int i = 0; i < moveElements; i++) {
      startNode->customData._data[i].AdjustBuflintHeaderOnMoveCopy();
    }
    startNode->customData._itemcount -= delLines;

    _textTree->UpdateLineMetadata(startNode, -delta);
    deletedLines += delLines;
  }

  return deletedLines;
}

int TextModify::DeleteLines(int from, int to) 
{
    TextLine start_line(_textTree);
    ZWASSERT(_ptStartRowCol.y >= 0);
    start_line.GotoLine(from, false);
    ZWASSERT(start_line.IsValid());
    return DeleteLines(start_line, to - from + 1, true);
}

void TextModify::AppendTextInNewLine(const unsigned char *data, int len, TextLine &appendline)
{
  ZWASSERT(data != nullptr && len > 0);

  TextLine start_line(_textTree);
  _ptStartRowCol.y = _textTree->GetLines() - 1;
  ZWASSERT(_ptStartRowCol.y >= 0);
  start_line.GotoLine(_ptStartRowCol.y, false);
  if (start_line.GetLength() > 0) {
    InsertLines(start_line, 1, false);
    start_line.NextLine();
  }
  start_line.SetText(data, len);
  appendline = start_line;
}

void TextModify::AppendText(unsigned char *data, int len, int insertFlags)
{
  ZWASSERT(data != nullptr && len > 0);
  _flags.SetEntireStatus(insertFlags);
  TextLine start_line(_textTree);
  _ptStartRowCol.y = _textTree->GetLines() - 1;
  ZWASSERT(_ptStartRowCol.y >= 0);
  start_line.GotoLine(_ptStartRowCol.y, false);
  if (!start_line.IsEndWithEnter()) {
    _ptStartRowCol.x = start_line.GetCharCount();
  } else {
    _ptStartRowCol.x = 0;
    _ptStartRowCol.y++;
  }
  _textParser.Attach((unsigned char *)data, len);
  InsertTextBlock();
}

int TextModify::AppendLines(int lines, bool blank)
{
  TextLine start_line(_textTree);
  _ptStartRowCol.y = _textTree->GetLines() - 1;
  ZWASSERT(_ptStartRowCol.y >= 0);
  start_line.GotoLine(_ptStartRowCol.y, false);
  ZWASSERT(start_line.IsValid());
  int ret = InsertLines(start_line, lines, blank);
  if (blank) {
    for (int i = 0; i < lines; i++) {
      start_line.NextLine();
      start_line.AppendText((const unsigned char*)"\n", 1);
    }
  }
  return ret;
}

} // namespace editor_model