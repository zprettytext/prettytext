#include "stdafx.h"
#include <codecvt>
#include "LineHandler.h"
#include "editor/draw/LineDrawer.h"
#include "elements/element/dialog.hpp"

namespace editor_app {
  namespace {
    // Advance of one space, the unit tab stops are expressed in.
    double SpaceWidth(EditorModel *model)
    {
      FontProfile *profile = model->GetFontProfile();
      if (profile == nullptr)
        return 0.0;

      DrawItemInfo info;
      profile->GetDrawItemInfo({(unsigned)' ', 0}, info);
      return info.width;
    }
  }

  bool  LineHandler::_sGlobalCopyLine = false;
  uint32_t  LineHandler::_sCrcGlobalCopyLine = 0;

  LineHandler::LineHandler(EditorModel* editorModel, EditorView* editorView)
    :_editorModel(editorModel), _editorView(editorView)
  {
  }

  LineHandler::~LineHandler() {}

  void LineHandler::DelLineWrapperAll()
  {
    EditorModel *editotModel = _editorView->_editModel;
#ifndef FINAL_RELEASE
    unsigned tt = editotModel->GetAllTextCrc32();
#endif
    if (!editotModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
      return;
    }

    // Removing the wrappers changes the visual line count, so a raw scroll line
    // no longer refers to the same text. Remember the logical position at the
    // top-left and restore that after the line count shrinks.
    ZwPoint ptLineCol;
    const BOOL hasTopLine = _editorView->LogicLineColToLineCol(
        ZwPoint(0, _editorView->get_v_scroll_line()), ptLineCol);

    editor_model::TextLine textline(editotModel, 0, false);
    do {
      textline.DeleteWrapperInfo();
    } while (textline.NextLine());
    editotModel->GetStatus().UnSetStatus(ZwModel_Attri_AutoWrapper);
#ifndef FINAL_RELEASE
    ZWASSERT(tt == editotModel->GetAllTextCrc32());
#endif
    _editorView->SetAllowHScroll(true);

    ZwPoint logicLineCol;
    if (hasTopLine && _editorView->LineColToLogicLineCol(ptLineCol, logicLineCol)) {
      _editorView->SetVScroll(logicLineCol.y * editotModel->GetLineHeight());
    }
    _editorView->set_h_position(0.f);
    _editorView->InvalidFull(TRUE);
  }

  BOOL LineHandler::_getFirstLine(rect rcDisplay, editor_model::LogicLine& logicDrawLine, rect& rcLine)
  {
    if (_editorModel->GetLogicLines() == 0) {
      return FALSE;
    }

    BOOL bRet = FALSE;
    int line_index = std::round((rcDisplay.top + _editorView->GetVScrollPos()) / _editorModel->GetLineHeight());
    if (line_index < 0)
    {
        return bRet;
    }

    if (logicDrawLine.GotoLogicLine(line_index)) 
    {
      rcLine.left = _editorView->GetFixLeftWidth(); 
      rcLine.right = rcDisplay.right;

      rcLine.top = 0;
      rcLine.bottom = _editorModel->GetLineHeight();
      rcLine = rcLine.move(-_editorView->GetHScrollPos(), 0);
      bRet = TRUE;
    }

    return bRet;
  }

  bool LineHandler::HandleText(context const& ctx, text_info info_)
  {
    if (_editorView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly) || info_.is_control_code)
      return false;

    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
    modifyGroup.reset(_editorView->_editModel->CreateModifyGroup());
    _editorView->_selection.DeleteSelectedText(modifyGroup.get());

    unsigned char data[8] = { 0 };
    int len = 0;
    unsigned char* p = data;
    unsigned key = info_.codepoint;
    UNICODE_TO_UTF8(key, p, len);

    InsertTextAtCaret(ZwStringA((char*)data, len), modifyGroup.get());
    return true;
  }

  void LineHandler::InsertTextAtCaret(const ZwStringA& text, bool deleteSelection,editor_model::AbstractObject* obj)
  {
      if (deleteSelection) {
          _editorView->_selection.DeleteSelectedText(nullptr);
      }

      std::unique_ptr<editor_model::AbstractObject> modifyGroup;
      if (nullptr == obj)
      {
          modifyGroup.reset(_editorView->_editModel->CreateModifyGroup());
          obj = modifyGroup.get();
      }
      editor_model::TextModifyPara paras;
      paras.modifyType    = editor_model::TextModifyType_Insert;
      paras.ptStartRowCol = _editorView->GetCaret()._ptLineCol;
      paras.text          = text;
      paras.flags         = LINE_OPERATE_CARET_BEFORE_BEGIN | LINE_OPERATE_CARET_AFTER_END;
      _editorView->_editModel->ModifyText(paras, obj);
  }

  void LineHandler::OnBackspaceKey()
  {
    if (_editorView->_selection.DeleteSelectedText(nullptr)) {
      return;
    }

    editor_model::TextModifyPara paras;
    paras.modifyType  = editor_model::TextModifyType_DeleteBackwardChar;
    paras.charCount   = 1;
    paras.ptEndRowCol = _editorView->GetCaret()._ptLineCol;
    paras.flags       = LINE_OPERATE_CARET_BEFORE_END | LINE_OPERATE_CARET_AFTER_BEGIN;
    _editorView->_editModel->ModifyText(paras, nullptr);
  }
  void LineHandler::OnTabKey(int modifiers)
  {
    // Ctrl+Tab and Ctrl+Shift+Tab stay reserved for document switching.
    if (modifiers & mod_control)
      return;

    EditorModel *editorModel = _editorView->_editModel;

    if (_editorView->_selection.HasSelectRegion()) {
      IndentSelectRegion(!(modifiers & mod_shift));
      return;
    }

    if (modifiers & mod_shift) {
      UnindentCaretLine();
      return;
    }

    unsigned char data[16] = {0};
    data[0]               = '\x9';
    int len               = 1;

    if (editorModel->GetLineTrait()->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SOFTTAB)) {
      int tabLen = editorModel->GetTabSize();
      if (tabLen < 1)
        tabLen = 1;

      // Insert up to the next tab stop rather than a fixed run of spaces, so
      // the caret lands on the column a hard tab would have produced.
      len = tabLen;
      const double spaceWidth = SpaceWidth(editorModel);
      if (spaceWidth > 0.0) {
        point caretPos;
        if (_editorView->LineColToDoc(_editorView->GetCaret()._ptLineCol, caretPos)) {
          const int column = (int)(caretPos.x / spaceWidth + 0.5);
          const int spaces = tabLen - column % tabLen;
          if (spaces > 0)
            len = spaces;
        }
      }
      if (len > (int)sizeof(data) - 1)
        len = (int)sizeof(data) - 1;
      memset(data, '\x20', len);
    }

    InsertTextAtCaret(ZwStringA((char *)data, len), false);
  }

  void LineHandler::UnindentCaretLine()
  {
    EditorModel *editorModel = _editorView->_editModel;
    Caret &caret              = _editorView->GetCaret();
    const int line            = caret._ptLineCol.y;

    editor_model::TextLine textLine(editorModel, line, false);
    if (!textLine.IsValid())
      return;

    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
    modifyGroup.reset(editorModel->CreateModifyGroup());

    const int removed = UnindentLine(editorModel, textLine, line, modifyGroup.get());
    if (removed <= 0)
      return;

    int col = caret._ptLineCol.x - removed;
    if (col < 0)
      col = 0;

    UpdateCaretInfo updateCaretInfo;
    caret.SetCaretLineCol(ZwPoint(col, line), updateCaretInfo);
  }

  int LineHandler::UnindentLine(EditorModel *model, editor_model::TextLine &textLine, int line,
                                editor_model::AbstractObject *modifyGroup)
  {
    if (!textLine.IsValid())
      return 0;

    unsigned char *pLineData = textLine.Buffer();
    const int lineLen        = textLine.GetLength();
    if (lineLen <= 0 || (pLineData[0] != '\x9' && pLineData[0] != '\x20'))
      return 0;

    // Remove at most one indent level: a run of spaces, or a tab even when
    // spaces precede it (removing only the spaces would leave the indent).
    const int tabLen    = model->GetLineTrait()->_tab_len;
    int       removeLen = 0;
    for (int j = 0; j < tabLen && j < lineLen; j++) {
      if (!fast_issapce(pLineData[j]) || fast_isenter(pLineData[j]))
        break;
      removeLen = j + 1;
      if (pLineData[j] == '\x9')
        break;
    }
    if (removeLen <= 0)
      return 0;

    editor_model::TextModifyPara paras;
    paras.modifyType      = editor_model::TextModifyType_DeleteRegion;
    paras.ptStartRowCol.y = line;
    paras.ptStartRowCol.x = 0;
    paras.ptEndRowCol.y   = line;
    paras.ptEndRowCol.x   = removeLen;
    model->ModifyText(paras, modifyGroup);
    return removeLen;
  }


  void LineHandler::OnEnterKey()
  {
    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
    EditorModel *editorModel = _editorView->_editModel;
    modifyGroup.reset(editorModel->CreateModifyGroup());

    _editorView->_selection.DeleteSelectedText(modifyGroup.get());

    // A tab expands to _tab_len spaces here, so grow the indent on the heap
    // instead of guessing a fixed size: a fixed buffer overflows on deep lines.
    const bool softTab  = editorModel->GetLineTrait()->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SOFTTAB);
    int        tabLen   = editorModel->GetTabSize();
    if (tabLen < 1) tabLen = 1;
    const int  caretCol = _editorView->GetCaret()._ptLineCol.x;

    std::string text("\n");

    editor_model::TextLine textLine(editorModel);
    textLine.GotoLine(_editorView->GetCaret()._ptLineCol.y, false);
    if (textLine.IsValid()) {
      const unsigned char *data = textLine.Buffer();
      const int lineLen         = textLine.GetLength();
      for (int i = 0; i < caretCol && i < lineLen; i++) {
        if (data[i] != '\x20' && data[i] != '\x09')
          break;

        if (data[i] == '\x09' && softTab) {
          text.append(tabLen, ' ');
        } else {
          text.push_back((char)data[i]);
        }
      }
    }

    InsertTextAtCaret(ZwStringA(text.c_str(), (int)text.size()), modifyGroup.get());
  }

  void LineHandler::OnDeleteKey()
  {
    if (_editorView->_selection.DeleteSelectedText(nullptr)) {
      return;
    }

    EditorModel *editorModel = _editorView->_editModel;
    editor_model::TextModifyPara paras;
    paras.modifyType    = editor_model::TextModifyType_DeleteForwardChar;
    paras.charCount     = 1;
    paras.ptStartRowCol = _editorView->GetCaret()._ptLineCol;
    paras.flags         = LINE_OPERATE_CARET_BEFORE_BEGIN | LINE_OPERATE_CARET_AFTER_BEGIN;
    editorModel->ModifyText(paras, nullptr);
  }

  bool LineHandler::HandleKey(context const& ctx, key_info k)
  {
    if (k.action == key_action::release
      || k.action == key_action::unknown
      )
      return false;

    if (k.action == key_action::press || k.action == key_action::repeat)
    {
      // Read-only views (search preview, ...) must not edit through this path;
      // HandleText() carries the same guard.
      if (_editorView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly)
          && (k.key == key_code::enter || k.key == key_code::backspace
              || k.key == key_code::_delete || k.key == key_code::tab)) {
        return true;
      }

      switch (k.key)
      {
      case key_code::enter:
        OnEnterKey();
        break;
      case key_code::backspace:
        OnBackspaceKey();
        break;
      case key_code::_delete:
        OnDeleteKey();
        break;
      case key_code::tab:
        OnTabKey(k.modifiers);
        break;
      case key_code::g:
          if (k.modifiers&& mod_control)
          {
              auto dialog = new basic_dialog(_editorView->GetEditorApp()->GetView());
              dialog->dialog_item_click( [view = _editorView](int64_t btn_id, std::string& text) {
                            if (btn_id == common_control_ok) {
                                int line = std::stoi(text);
                                view->GotoLine(line);
                            }
              });
              basic_dialog::show_dialog(dialog, {button_ok | button_cancel | button_edit, PR_STR(PR_STR_DLG_GOTO_LINE), "", {"", ""}});
              return true;
          }
          break;
      default:
        return false;
      }
    }

    return true;
  }

  void LineHandler::OnHeightLightCmd()
  {
    PrettyBuffer buffer;
    if (_editorView->_selection.IsSingleLineSel() && _editorView->_selection.GetSelectText(buffer)) {
      _editorView->_editModel->GetHighLight().HeightlightSelectText(buffer, buffer.Size(), ZW_FINDSTR_ATTRI_HEIGHTLIGHT);
      _editorView->InvalidFull(false);
    }
  }

  void LineHandler::OnUnHeightLightCmd()
  {
    ZwStringA strText;
    EditorModel *pModel = _editorView->_editModel;
    if (pModel->GetHighLight().GetCaretTextInHeightlight( _editorView->GetCaret()._ptLineCol, &strText)
        || pModel->GetHighLight().GetCaretTextInHeightlight(_editorView->_lastClickPos, &strText)) {
      pModel->GetHighLight().UnHeightlightText((unsigned char *)strText.GetBuffer(), (int)strText.GetLength(),
        ZW_FINDSTR_ATTRI_HEIGHTLIGHT, TRUE);
       _editorView->InvalidFull(false);
    }
  }

  static void LfToCrlf(const PrettyBuffer& in, PrettyBuffer& out)
  {
    const char* src = in.CharData();
    int srcLen      = in.Size();
    int crlfLen     = srcLen;
    for (int i = 0; i < srcLen; i++) {
      if (src[i] == '\n' && (i == 0 || src[i - 1] != '\r')) {
        crlfLen++;
      }
    }

    out.Init(crlfLen, FALSE);
    char* dst = out.CharData();
    for (int i = 0; i < srcLen; i++) {
      if (src[i] == '\n' && (i == 0 || src[i - 1] != '\r')) {
        *dst++ = '\r';
        *dst++ = '\n';
      } else {
        *dst++ = src[i];
      }
    }
    out.SetSize(crlfLen);
  }

  void LineHandler::OnCopyCmd()
  {
     DEBUG_OUTPUT_POS;
     ZwEncoder encoder;
     PrettyBuffer text;

     if (_editorView->_selection.GetSelectText(text)) {
       _sGlobalCopyLine = false;
     } else {
       editor_model::TextLine text_line(_editorView->_editModel, _editorView->GetCaret()._ptLineCol.y, false);
       int lineLen       = text_line.GetLength();
       bool endsWithEnter = text_line.IsEndWithEnter();

       text.Init(lineLen + 1, FALSE);
       if (lineLen > 0) {
         memcpy(text.CharData(), text_line.Buffer(), lineLen);
       }
       int len = lineLen;
       if (!endsWithEnter) {
         text.CharData()[len++] = '\n';
       }
       text.SetSize(len);
       _sGlobalCopyLine = true;
     }

     if (text.Size() > 0) {
       PrettyBuffer crlf;
       LfToCrlf(text, crlf);

       if (_sGlobalCopyLine) {
         _sCrcGlobalCopyLine = crc32_8bytes((unsigned char *)crlf.CharData(), crlf.Size());
       }
       encoder.Utf8ToUnicode((char *)crlf.CharData(), crlf.Size());
     }

     if (encoder.DataLen() > 0) {
         int len = encoder.DataLen();
         std::shared_ptr<wchar_t> data((wchar_t*)encoder.ExchangeData(), [](wchar_t* p) { delete[] p; });
         ZwClipBoard clipBoard(AppImpl::Singleton().GetMainWin());
         clipBoard.CopyToClipBoard(data.get(), len);
     }
  }

  void LineHandler::OnCutCmd()
  {
    if (_editorView->_selection.HasSelectRegion()) {
      OnCopyCmd(); // copy first
      _editorView->_selection.DeleteSelectedText(nullptr);
    } else {
      std::unique_ptr<editor_model::AbstractObject> modifyGroup;
      modifyGroup.reset(_editorView->_editModel->CreateModifyGroup());

      editor_model::TextLine text_line(_editorView->_editModel, _editorView->GetCaret()._ptLineCol.y, false);

      editor_model::TextModifyPara paras;
      paras.modifyType      = editor_model::TextModifyType_DeleteRegion;
      paras.ptStartRowCol   = _editorView->GetCaret()._ptLineCol;
      paras.ptStartRowCol.x = 0;
      paras.ptEndRowCol     = paras.ptStartRowCol;
      if (!text_line.IsEndWithEnter()) {
        paras.ptEndRowCol.x = text_line.GetLength();
      } else {
        paras.ptEndRowCol.y++;
        paras.ptEndRowCol.x = 0;
      }

      paras.flags = LINE_OPERATE_CARET_AFTER_BEGIN;
      _editorView->_editModel->ModifyText(paras, modifyGroup.get());
    }
  }

  void LineHandler::OnCmdAutoWrapper()
  {
    if (_editorModel->GetStatus().GetStatus(ZwModel_Attri_AllowAutoWrapper)) {
      if (_editorModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
        DelLineWrapperAll();
      } else {
        WrapperAllLine();
      }
      UpdateCaretInfo updateCaretInfo;
      updateCaretInfo.forceChange  = TRUE;
      // Re-map the caret for the new wrapping without scrolling it into view:
      // the toggle must keep the scrollbar at the text the user was reading.
      updateCaretInfo.makeVisbale = FALSE;
      _editorView->GetCaret().SetCaretLineCol(_editorView->GetCaret()._ptLineCol, updateCaretInfo);
    }
  }

  void LineHandler::OnPasteCmd(bool useHtml)
  {
      DEBUG_OUTPUT_POS
      ZwClipBoard clipBoard(AppImpl::Singleton().GetMainWin());
    
      wchar_t *clipText = nullptr;
      int lend = clipBoard.GetClipBoardData(&clipText);
      if (0 == lend || nullptr == clipText)
      {
        return;
      }
      ZwStringW clipData(clipText, lend);
    
      if (useHtml) {
        char *p;
        clipBoard.GetClipBoardHtmlData(&p);
        ZwStringA clipText(p);
    
        auto pos1        = (int)clipText.find("<!--StartFragment-->");
        auto pos2        = (int)clipText.find("<!--EndFragment-->");
        auto startOffset = (int)strlen("<!--StartFragment-->");
        clipText        = clipText.substr(pos1 + startOffset, pos2 - pos1 - startOffset);
        clipData        = ZW_UTF2W(clipText);
      }
    
      clipBoard.Close();
      if (lend > 0) {
        _editorView->_selection.DeleteSelectedText(nullptr);
    #pragma warning(disable : 4996)
        std::wstring_convert<std::codecvt_utf8_utf16<int16_t>, int16_t> utf8_ucs2_cvt;
        std::string u8_str_from_ucs2 = utf8_ucs2_cvt.to_bytes((int16_t *)clipData.c_str());
    
        editor_model::TextModifyPara paras;
        paras.modifyType    = editor_model::TextModifyType_Insert;
        paras.ptStartRowCol = _editorView->GetCaret()._ptLineCol;
        paras.flags = LINE_OPERATE_CARET_BEFORE_BEGIN | LINE_OPERATE_CARET_AFTER_END | LINE_NOMAKECARET_VISIABLE;
    
        if (_sGlobalCopyLine) {
          if (_sCrcGlobalCopyLine == crc32_8bytes((unsigned char *)u8_str_from_ucs2.c_str(), u8_str_from_ucs2.length())) {
            paras.ptStartRowCol.x = 0;
          } else {
            _sGlobalCopyLine = false;
          }
        }
    #pragma warning(default : 4996)
        paras.text = ZwStringA(u8_str_from_ucs2.c_str());
        _editorView->_editModel->ModifyText(paras, nullptr);
      }
  }

  void LineHandler::WrapperLine(editor_model::TextLine& textLine, bool wrapperByChar)
  {
    auto width = _editorView->GetTextContentWidth();
    if (width < 80)
    {
       return;
    }
    editor_model::LineWrapperHelp lineWrapperHelp(_editorView->_editModel, _editorView->GetTextContentWidth());
    lineWrapperHelp.DoLineWrapper(textLine, wrapperByChar);
  }

  void LineHandler::WrapperAllLine(bool force)
  {
    float wrapperWidth = _editorView->GetTextContentWidth();
   
    EditorModel* editModel = _editorView->_editModel;
    // A tab size change keeps the width but changes every tab's advance, so the
    // cached wrapper info has to be rebuilt anyway.
    if (wrapperWidth< 80 ||(!force && editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper) && wrapperWidth == _wrapper_width)) {
      return;
    }
    bool wrapperByChar = editModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapperByChar);
#ifndef FINAL_RELEASE
    unsigned tt = editModel->GetAllTextCrc32();
#endif

    // Wrapping changes the visual line count, so remember the logical position
    // at the top-left and restore it once the new wrappers are in place.
    ZwPoint ptLineCol;
    const BOOL hasTopLine = _editorView->LogicLineColToLineCol(
        ZwPoint(0, _editorView->get_v_scroll_line()), ptLineCol);

    editor_model::LineWrapperHelp lineWrapperHelp(editModel, wrapperWidth);
    editor_model::TextLine textline(editModel, 0, false);
    do {
      lineWrapperHelp.DoLineWrapper(textline, wrapperByChar);
    } while (textline.NextLine());

    ZwPoint logicLineCol;
    if (hasTopLine && _editorView->LineColToLogicLineCol(ptLineCol, logicLineCol)) {
      _editorView->SetVScroll(logicLineCol.y * editModel->GetLineHeight());
    }
#ifndef FINAL_RELEASE
    ZWASSERT( tt == editModel->GetAllTextCrc32());
#endif
    editModel->GetStatus().SetStatus(ZwModel_Attri_AutoWrapper);
    _editorView->SetAllowHScroll(false);
    _wrapper_width = wrapperWidth;
    _editorView->set_h_position(0.f);
  }

  void LineHandler::IndentSelectRegion(BOOL bAddIndent)
  {
    unsigned char data[8] = {0};
    data[0]               = '\x9';
    int len               = 1;

    EditorModel *model = _editorView->_editModel;
    auto lineTrait        = model->GetLineTrait();

    if (lineTrait->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SOFTTAB)) {
      len = lineTrait->_tab_len;
      memset(data, '\x20', len);
    }

    if (_editorView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly) || !_editorView->_selection.HasSelectRegion())
      return;

    // A column selection stores document pixels (x and y), not line/column
    // positions: using them as line numbers indents unrelated lines.
    if (_editorView->_selection.IsColummnMode())
      return;

    if (!bAddIndent) {
      BOOL bNeedInsertTab = FALSE;
      editor_model::TextLine text_line(model, _editorView->_selection._ptStartColRow.y, false);
      unsigned char *pLineData = nullptr;

      int start_logic_line = text_line.GetLogicLine();

      editor_model::TextLine tmp_line(text_line);
      int start_y = _editorView->_selection._ptStartColRow.y;
      int end_y = _editorView->_selection._ptEndColRow.y;
      for (int i = start_y; i <= end_y; i++) {
        if (!tmp_line.IsValid())
          break;

        pLineData = tmp_line.Buffer();
        if (tmp_line.GetLength() > 0 && (pLineData[0] == '\x9' || pLineData[0] == '\x20')) {
          bNeedInsertTab = TRUE;
          break;
        }

        tmp_line.NextLine();
      }

      if (bNeedInsertTab) {
        std::unique_ptr<editor_model::AbstractObject> modifyGroup;
        modifyGroup.reset(model->CreateModifyGroup());

        // pModel->_record.AddSelectRecord(&_editorView->_selection, groupModify.GetNewRecordFlag(TRUE),
        //  RECITEM_TRAIT_SELECT_POS_START);
        int start_removed = 0;
        int end_removed   = 0;
        for (int i = start_y; i <= end_y; i++) {
          if (!text_line.IsValid())
            break;

          const int removed = UnindentLine(model, text_line, i, modifyGroup.get());
          if (i == start_y)
            start_removed = removed;
          end_removed = removed;
          text_line.NextLine();
        }

        // Each endpoint sits on its own line: shift it by what was removed from
        // that line, not by the first line's count.
        _editorView->_selection._ptStartColRow.x -= start_removed;
        _editorView->_selection._ptEndColRow.x -= end_removed;
        if (_editorView->_selection._ptStartColRow.x < 0) _editorView->_selection._ptStartColRow.x = 0;
        if (_editorView->_selection._ptEndColRow.x < 0) _editorView->_selection._ptEndColRow.x = 0;

        // pModel->_record.AddSelectRecord(&_editorView->_selection, FALSE, RECITEM_TRAIT_SELECT_POS_END);
        /* ZwUpdateCaretInfo updateCaretInfo;
          _editorView->_caret.SetCaretLineCol(ZwPoint(_editorView->_caret._ptLineCol.x -
          (int)lineop._textParser._len, _editorView->_caret._ptLineCol.y), updateCaretInfo);*/
      }
    } else {
      std::unique_ptr<editor_model::AbstractObject> modifyGroup;
      modifyGroup.reset(model->CreateModifyGroup());

      /*  pModel->_record.AddSelectRecord(&_editorView->_selection, groupModify.GetNewRecordFlag(TRUE),
          RECITEM_TRAIT_SELECT_POS_START);*/

      editor_model::TextLine text_line(model, _editorView->_selection._ptStartColRow.y, false);
      

      int start_y = _editorView->_selection._ptStartColRow.y;
      int end_y = _editorView->_selection._ptEndColRow.y;
      for (int i = start_y; i <= end_y; i++) {
        editor_model::TextModifyPara paras;

        paras.modifyType      = editor_model::TextModifyType_Insert;
        paras.ptStartRowCol.y = i;
        paras.ptStartRowCol.x = 0;
        paras.text            = ZwStringA((char *)data, len);
        model->ModifyText(paras, modifyGroup.get());
        text_line.NextLine();
      }
      _editorView->_selection._ptStartColRow.x += len;
      _editorView->_selection._ptEndColRow.x += len;

      // pModel->_record.AddSelectRecord(&_editorView->_selection, FALSE, RECITEM_TRAIT_SELECT_POS_END);

      UpdateCaretInfo updateCaretInfo;
      auto& caret = _editorView->GetCaret();
      caret.SetCaretLineCol(ZwPoint(caret._ptLineCol.x + len, caret._ptLineCol.y), updateCaretInfo);
    }
  }

  void LineHandler::draw(context const &ctx)
  {
      rect rcDraw = _editorView->get_region();
      rcDraw.right -= _editorView->get_v_scroll_width();
      rcDraw.bottom -= _editorView->get_h_scroll_width();

      auto state = ctx.canvas.new_state();
      ctx.canvas.ClipRect(rcDraw);

      ctx.canvas.Translate(rcDraw.top_left());
      rcDraw = rcDraw.move(-rcDraw.left, -rcDraw.top);
      if (_editorModel->GetLines() > 0) {
          TextDrawContext drawContext(_editorModel, ctx);

          drawContext._editorView = _editorView;
          drawContext.trait       = _editorModel->GetLineTrait();
          drawContext.showSapce   = drawContext.trait->_flags.GetStatus(TEXTLINETRAIT_FLAGS_SHOWSPACE);
          drawContext.szChar      = { _editorModel->GetColumnWidth(), _editorModel->GetLineHeight() };
          drawContext.themeStyle    = _editorView->_theme;
          drawContext.themeColors       = _editorView->_theme->colors.get();
          drawContext.fontSlot    = _editorModel->GetFontProfile();
          LineDrawer lineDrawer(_editorModel, rcDraw, drawContext);

          if (_getFirstLine(rcDraw, drawContext.logicLine, drawContext.lineRegion)) {
              lineDrawer.StartDraw(drawContext);

              while (drawContext.lineRegion.top < rcDraw.bottom) {
                  lineDrawer.StartDrawLine(drawContext);
                  lineDrawer.DrawLine(drawContext);
                  if (!lineDrawer.StepNextLine(drawContext)) {
                      break;
                  }
              }
          }
          lineDrawer.EndDraw(drawContext);
      }
  }

  void LineHandler::UpdateHScrollOnVScrollChange()
  {
      if (!_editorModel || _editorModel->GetLines() <= 0 
          || _editorModel->GetStatus().GetStatus(ZwModel_Attri_Console))
      {
          return;
      }

      if (_editorModel->GetStatus().GetStatus(ZwModel_Attri_AutoWrapper)) {
          return;
      }

      rect rcDraw = _editorView->get_region();
      rcDraw = rcDraw.move(-rcDraw.left, -rcDraw.top);
      editor_model::LogicLine logicLine(_editorModel);

      rect rcLine;
      if (_getFirstLine(rcDraw, logicLine, rcLine))
      {
          auto h = _editorModel->GetLineHeight();
          DrawItemInfo drawItemInfo;
         
          auto fontProfile = _editorModel->GetFontProfile();
          double maxWidth = 0.f;

          for (int i = 0; i * h < rcDraw.height(); i++) 
          {
              double lineWidth = 0;
              editor_model::LineIterator line_iter(&logicLine);

              int charWidth = 0;
              while (1) {
                  drawItemInfo.uniCode = line_iter._value;
                  fontProfile->GetDrawItemInfo(
                      {(unsigned)line_iter._value, lineWidth, false, false, _editorModel->GetTabSize()},
                      drawItemInfo);
                  lineWidth += drawItemInfo.width;
                  if (!line_iter.step_next())
                      break;
              }

              if (lineWidth > maxWidth) {
                  maxWidth = lineWidth;
              }

              if (!logicLine.GoNextLine(false)) {
                  break;
              }
          }
          float pos = _editorView->GetHScrollPos();
          
          _editorView->SetDisplayDocWidth(maxWidth + _editorView->GetFixLeftWidth() + 50.f);
          _editorView->SetHScroll(pos);
          _editorView->GetEditorApp()->GetView()->refresh();
      }
  }

  void LineHandler::AddNote(BOOL bAdd)
  {
    /*if (_editorView->_viewAttri.GetStatus(ZwEditorView_Attri_ReadOnly) || !_editorView->_selection.HasSelectRegion())
      return;*/

      //ZwEditorModel *pModel     = _editorView->_pModel;
      //p_language_item2 *language = pModel->_editLanguage.GetLanguage();
      //if (language->blockNote[0] == 0 && language->lineNote[0] == 0) {
      //  return;
      //}

      //if (bAdd) {
      //  PrettyBuffer buffer;
      //  if (_editorView->_selection.GetSelectText(buffer)) {
      //    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
      //    modifyGroup.reset(_editorView->_pModel->CreateModifyGroup());

      //    // pModel->_record.AddSelectRecord(&_editorView->_selection, groupModify.GetNewRecordFlag(TRUE),
      //    // RECITEM_TRAIT_SELECT_POS_START);

      //    editor_model::TextLine text_line(pModel, _editorView->_selection._ptStartColRow.y, false);

      //    unsigned char *pTxt = text_line.Buffer();
      //    BOOL useBlockInter  = FALSE;
      //    if (language->lineNote[0] == 0) {
      //      useBlockInter = TRUE;
      //    } else {
      //      for (int j = 0; j < text_line.GetLength(); j++) {
      //        if (!fast_issapce(pTxt[j])) {
      //          if (j < _editorView->_selection._ptStartColRow.x) {
      //            useBlockInter = TRUE;
      //          }
      //          break;
      //        }
      //      }
      //    }

      //    if (useBlockInter) {
      //      if (language->blockNote[0] == 0)
      //        return;

      //      const char *blockNoteStart = language->blockNote.c_str();
      //      const char *blockNoteEnd   = language->blockNote.c_str() + strlen(blockNoteStart) + 1;

      //      editor_model::TextModifyPara paras;
      //      paras.modifyType    = editor_model::TextModifyType_DeleteRegion;
      //      paras.ptStartRowCol = _editorView->_selection._ptStartColRow;
      //      paras.ptEndRowCol   = _editorView->_selection._ptEndColRow;
      //      paras.flags         = LINE_OPERATE_CARET_BEFORE_BEGIN | LINE_OPERATE_CARET_AFTER_END;
      //      _editorView->_pModel->ModifyText(paras, modifyGroup.get());

      //      editor_model::TextModifyPara paras2;
      //      paras2.text = blockNoteStart;
      //      paras2.text.append(ZwStringA((char *)buffer, buffer.Size()));
      //      paras2.text.append(blockNoteEnd);

      //      paras2.modifyType    = editor_model::TextModifyType_Insert;
      //      paras2.flags         = LINE_OPERATE_END_SELECT;
      //      paras2.ptStartRowCol = _editorView->_selection._ptStartColRow;
      //      _editorView->_pModel->ModifyText(paras, modifyGroup.get());
      //    } else {
      //      if (language->lineNote[0] == 0)
      //        return;

      //      int firstOffsetX = -1;
      //      for (int i = _editorView->_selection._ptStartColRow.y; i <= _editorView->_selection._ptEndColRow.y; i++) {
      //        pTxt = text_line.Buffer();

      //        for (int j = 0; j < text_line.GetLength(); j++) {
      //          if (!fast_issapce(pTxt[j])) {
      //            if (firstOffsetX < 0)
      //              firstOffsetX = j;
      //            if (j > firstOffsetX)
      //              j = firstOffsetX;

      //            editor_model::TextModifyPara paras2;
      //            paras2.text            = language->lineNote;
      //            paras2.ptStartRowCol.x = j;
      //            paras2.ptStartRowCol.y = i;
      //            paras2.modifyType      = editor_model::TextModifyType_Insert;

      //            _editorView->_pModel->ModifyText(paras2, modifyGroup.get());

      //            break;
      //          }
      //        }
      //        text_line.NextLine();
      //      }
      //      _editorView->_selection._ptEndColRow.x += 2;
      //    }
      //    // pModel->_record.AddSelectRecord(&_editorView->_selection, FALSE, RECITEM_TRAIT_SELECT_POS_END);
      //    // ZwUpdateCaretInfo updateCaretInfo;
      //    //_editorView->_caret.SetCaretLineCol(lineop._ptEndRowCol,updateCaretInfo);
      //  }
      //} else {
      //}
      //return;
  }

  //#if _MSC_VER >= 1900
  //#pragma warning(disable : 4996)
  //std::string utf16_to_utf8(std::u16string utf16_string)
  //{
  //  std::wstring_convert<std::codecvt_utf8_utf16<int16_t>, int16_t> convert;
  //  auto p = reinterpret_cast<const int16_t *>(utf16_string.data());
  //  return convert.to_bytes(p, p + utf16_string.size());
  //}
  //std::u16string utf8_to_utf16(std::string utf8_string)
  //{
  //  std::wstring_convert<std::codecvt_utf8_utf16<int16_t>, int16_t> convert;
  //  auto p   = reinterpret_cast<const char *>(utf8_string.data());
  //  auto str = convert.from_bytes(p, p + utf8_string.size());
  //  std::u16string u16_str(str.begin(), str.end());
  //  return u16_str;
  //}
  //#pragma warning(default : 4996)
  //#else
  //
  //std::string utf16_to_utf8(std::u16string utf16_string)
  //{
  //  std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t> convert;
  //  return convert.to_bytes(utf16_string);
  //}
  //std::u16string utf8_to_utf16(std::string utf8_string)
  //{
  //  std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t> convert;
  //  return convert.from_bytes(utf8_string);
  //}
  //#endif
}