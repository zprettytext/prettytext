#include "stdafx.h"
#include "LineWrapperHelp.h"
#include "textbuffer/TextModel.h"

namespace editor_model
{
LineWrapperHelp::LineWrapperHelp(TextModel *textTree,float wrapper_width):_textTree(textTree)
{
  _textDrawContext = _textTree->CreateTextDrawContext();
  _wrapper_width = wrapper_width;
}
BOOL LineWrapperHelp::DoLineWrapper(TextLine &textline, bool wrapperByChar)
{
  _wrapperItems.clear();
  textline.DeleteWrapperInfo();
  textline.DeleteLongLinePosCache();

  /* if (_wrapper_width > _pFontInfo->_wMaxChar * (pLine->_len)) {
      if (!(pLine->_head->_status & TEXTLINE_STATE_HAS_TAB))
        return TRUE;
      if (_wrapper_width > _pFontInfo->_wMaxChar * pLine->GetLogicCharCount(_pTrait) * _pTrait->_tab_len)
        return TRUE;
    }*/

  _AdjustChPos = 0;
  LineIterator lineIt(&textline);

  BOOL bRet = FALSE;
  while (!lineIt.is_go_end()) {
    if (!wrapperByChar) {
      bRet = getNextLogicLineByWord(lineIt, bRet);
    } else {
      bRet = getNextLogicLineByChar(lineIt, bRet);
    }
  }

  auto &lineInfo = textline.LineInfo();
  if (_wrapperItems.size() > 0) {
    const size_t len = sizeof(p_line_wrap_item) * _wrapperItems.size() +
                       sizeof(p_line_wrap_info) + sizeof(p_ex_line_item) - 4;
    // A single line long enough to need a wrap table above the editor's line block limit stays
    // unwrapped: the table grows with the line length (12 bytes per visual row, ~87k rows per
    // MB), and the pool used to die trying to hand out such a block.
    if (len > MAX_BLOCK_LINE_LEN) {
      return FALSE;
    }
    auto pExLine          = (p_ex_line_item *)textline.GetTextLineTait()->_pMemPool->malloc_buffer((int)len);
    if (nullptr == pExLine) {
      return FALSE;
    }
    auto wrap_info        = (p_line_wrap_info *)pExLine->data;
    wrap_info->line_count = _wrapperItems.size();
    memcpy(wrap_info->wrap_item, _wrapperItems.data(), sizeof(p_line_wrap_item) * _wrapperItems.size());

    BufferLine* p = textline.ConvertToBufferLine();
    if (nullptr != p)
    {
       p->AddExLineItem(pExLine, TEXT_LINE_EX_WRAPPERINFO);
       textline.SetSublines(_wrapperItems.size());
    }
  }

  return TRUE;
}

bool LineWrapperHelp::getNextLogicLineByWord(LineIterator &lineIt, bool bIsLineHasWrapper)
{
  bool bFindWord   = false;
  float cur_word_len = 0;

  float line_wide      = 0;
  int strart_str_pos = (int)lineIt.StrPos();
  int strart_ch_pos  = lineIt._chPos + _AdjustChPos;

  int adjustStrPos = 0;
  while (line_wide < _wrapper_width) {
    if (lineIt.is_go_end())
      break;

    if (is_word_boundary(lineIt._value)) {
      bFindWord = false;
    } else if (!bFindWord) {
      bFindWord    = true;
      cur_word_len = 0;
      lineIt.save_pos();
    }

    float chWidth = 0;
    if (!lineIt.IsEnter()) {
      chWidth = _textDrawContext->GetLineCharWidth(lineIt,false);
    }
    if (chWidth + line_wide >= _wrapper_width) {
      if (bFindWord) {
        if (line_wide != 0 && line_wide != cur_word_len) {
          lineIt.restore_pos();
          line_wide -= cur_word_len;
        }
      }
      bIsLineHasWrapper = true;
      break;
    }

    line_wide += chWidth;
    cur_word_len += chWidth;
    lineIt.step_next();
  }

  if (line_wide > 0 && bIsLineHasWrapper) {
    p_line_wrap_item wrapInfo;
    wrapInfo.start_str_pos  = strart_str_pos;
    wrapInfo.start_char_pos = strart_ch_pos;
    wrapInfo.str_len        = (int)lineIt.StrPos() + adjustStrPos - strart_str_pos;
    _wrapperItems.push_back(wrapInfo);
  }

  return bIsLineHasWrapper;
}

bool LineWrapperHelp::getNextLogicLineByChar(LineIterator &lineIt, bool bIsLineHasWrapper)
{
  float line_wide      = 0;
  int strart_str_pos = (int)lineIt.StrPos();
  int strart_ch_pos  = lineIt._chPos;

  while (line_wide < _wrapper_width) {
    if (lineIt.is_go_end())
      break;

    float chWidth = 0;
    if (!lineIt.IsEnter()) {
        chWidth = _textDrawContext->GetLineCharWidth(lineIt, false);
    }
    // Wrap only when the character would overflow. The old `>=` wrapped on
    // equality, so a row that exactly fills the width (a full terminal row of
    // box-drawing characters) was split into two, with the last character alone
    // on the next line.
    if (chWidth + line_wide > _wrapper_width) {
      bIsLineHasWrapper = TRUE;
      break;
    }
    line_wide += chWidth;
    lineIt.step_next();
  }

  // Consumed up to the width with characters left: the rest continues on the
  // next subline, so this segment still needs a wrap item.
  if (!lineIt.is_go_end())
    bIsLineHasWrapper = TRUE;

  if (line_wide > 0 && bIsLineHasWrapper) {
    p_line_wrap_item wrapInfo;
    wrapInfo.start_str_pos  = strart_str_pos;
    wrapInfo.start_char_pos = strart_ch_pos;
    wrapInfo.str_len        = (int)lineIt.StrPos() - strart_str_pos;
    _wrapperItems.push_back(wrapInfo);
  }
  return bIsLineHasWrapper;
}
} // namespace editor_model