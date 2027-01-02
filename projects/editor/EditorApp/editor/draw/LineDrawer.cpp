#include "stdafx.h"
#include "LineDrawer.h"
#include "Syntax.h"
#include "TerminalBuiltinGlyphs.h"
#include "editor/app/search/ViewSearchApp.h"
#include "editor/app/file_search/FileContentSearchApp.h"

namespace editor_app {
LineDrawer::LineDrawer(EditorModel *app, rect &rcDisPlay, TextDrawContext &drawContext) : _startDrawLogicLine(app)
{
  /*_pHightLight = &_pModel->_highLight;
  _pSelection  = &hParentView->_selection;
  _pSearchItem = _pModel->_searViewItem.get();
  _editConfig  = hParentView->GetConfig();
  */
  _drawContext              = &drawContext;
  drawContext.displayRegion = rcDisPlay;
  _isConsole = drawContext._editorModel->GetStatus().GetStatus(ZwModel_Attri_Console);
}

void LineDrawer::StartDraw(TextDrawContext &drawContext)
{
  _startDrawLogicLine = drawContext.logicLine;
  _startLineRegion    = drawContext.lineRegion;

  // Warm the highlight cache for the whole visible block in one tree-sitter
  // query. ApplyInProcSyntax then reads the cached runs per line instead of
  // issuing one query per line while scrolling. The window matches the maximum
  // the drawer can display (MAX_DRAW_LINE_LEN), so the per-line requests it makes
  // later are covered and do not re-query.
  if (!_isConsole && drawContext._editorModel != nullptr && drawContext.szChar.y > 0) {
    // Wrapped lines get their own visible-span window first: it covers the whole
    // line for this frame, so the block prefetch below sees them as known.
    PrefetchWrappedLines(drawContext);

    const int firstLine = drawContext.logicLine.GetLineNumber();
    const int visibleLines =
        static_cast<int>(drawContext.displayRegion.height() / drawContext.szChar.y) + 1;
    drawContext._editorModel->PrefetchHighlightRange(firstLine, firstLine + visibleLines,
                                                     MAX_DRAW_LINE_LEN);
  }

  drawContext._defaultLineTokenizer.StartDrawNewLine(drawContext.logicLine);

  ViewSearchApp::GetSearchAppContext(drawContext);
  FileContentSearchApp::GetSearchAppContext(drawContext);
}

// A wrapped logical line is drawn as one subline per visual row, each covering a
// different character window of the same line. The per-line highlight cache keeps
// a single window, so querying those windows one by one evicts the previous window
// on every repaint: a long wrapped line ends up costing one tree-sitter query per
// visible row, on every frame. Ask for the covering span of each visible wrapped
// line once instead; the rows drawn afterwards all hit the cache.
void LineDrawer::PrefetchWrappedLines(TextDrawContext &drawContext)
{
  if (drawContext._editorModel == nullptr || drawContext.szChar.y <= 0) return;

  const int rows =
      static_cast<int>(drawContext.displayRegion.height() / drawContext.szChar.y) + 1;
  editor_model::LogicLine line(drawContext.logicLine);

  int lineNumber = -1;
  int startChar  = 0;
  int endChar    = 0;

  const auto flush = [&]() {
    if (lineNumber >= 0 && endChar > startChar) {
      drawContext._editorModel->EnsureHighlightRange(lineNumber, lineNumber, startChar, endChar);
    }
    lineNumber = -1;
  };

  for (int i = 0; i < rows; ++i) {
    if (i > 0 && !line.GoNextLogicLine()) break;

    if (line._wrapperInfo == nullptr) {
      // Unwrapped rows are covered by the block prefetch in StartDraw.
      flush();
      continue;
    }

    const int currentLine = line.GetLineNumber();
    const int rowStart    = line._ch_offset;
    const int rowEnd      = rowStart + SublineCharCount(line);
    if (currentLine != lineNumber) {
      flush();
      lineNumber = currentLine;
      startChar  = rowStart;
      endChar    = rowEnd;
    }
    else if (rowEnd > endChar) {
      endChar = rowEnd;
    }
  }
  flush();
}

// Characters drawn on one subline; the drawer never paints more than
// MAX_DRAW_LINE_LEN per row, so longer segments are clipped to that.
int LineDrawer::SublineCharCount(const editor_model::LogicLine &line)
{
  int chars = utf8_ch_number(line._p_data, line._str_len);
  if (chars > MAX_DRAW_LINE_LEN) chars = MAX_DRAW_LINE_LEN;
  if (chars < 1) chars = 1;
  return chars;
}

void LineDrawer::StartDrawLine(TextDrawContext &drawContext)
{
  drawContext.iteror.attach(&drawContext.logicLine);
  if (drawContext.lineRegion.top == drawContext.ptCaretScreen.y) {
    /* ::SetBkColor(_hDC, _editView->_theme->crCaretBack);
     ExtTextOut(_hDC, 0, 0, ETO_OPAQUE, &drawContext.lineRegion, NULL, 0, NULL);*/
  }
  memset(drawContext._drawItemInfos, 0, sizeof(drawContext._drawItemInfos));
}

bool LineDrawer::StepNextLine(TextDrawContext &drawContext)
{
  int line = drawContext.logicLine.GetLineNumber();

  if (!drawContext.logicLine.GoNextLogicLine())
    return false;

  drawContext.lineRegion = drawContext.lineRegion.move(0, drawContext.szChar.y);

  if (line != drawContext.logicLine.GetLineNumber()) {
    drawContext._defaultLineTokenizer.StartDrawNewLine(drawContext.logicLine);
  }

  return true;
}

void LineDrawer::EndDraw(TextDrawContext &drawContext)
{
  drawContext._editorView->_lineMarker.DrawLineMarker(drawContext, _startDrawLogicLine, _startLineRegion);
  /* if (!drawContext.colSelModeRegion.IsRectEmpty() && _editView->_selection.InSelect()) {
     InvertRect(_hDC, drawContext.colSelModeRegion);
   }*/
}

void LineDrawer::DrawLine(TextDrawContext &drawContext)
{
  drawContext.leftStartDrawPos = drawContext.lineRegion.left;
  if (drawContext.logicLine._str_len > 0) {

    if (!GetLeftDrawPos(drawContext)) {
      return;
    }

    GetNomalDrawInfo(drawContext);
    ApplyInProcSyntax(drawContext);
    DrawHttplink(drawContext);
    // Bracket match is applied before the selection/search overlay so a text
    // selection (and the search highlight) always wins over it.
    drawContext._editorView->GetCaret().GetBracketMatchInfo(
        drawContext._drawItemInfos, drawContext.logicLine.GetLineNumber(),
        static_cast<int>(drawContext.iteror._chPos));
    DrawSelectSearchHightlight(drawContext);
    PaintLineToScreen(drawContext);
  }
}

void LineDrawer::DrawHttplink(TextDrawContext &drawContext)
{
  editor_model::p_line_wrap_info *p = drawContext.logicLine.GetHttpItem();
  if (nullptr == p) {
    return;
  }

  int endDrawCh   = drawContext.iteror._chPos + drawContext.drawCharCount;
  int startDrawCh = drawContext.iteror._chPos;

  for (size_t i = 0; i < p->line_count; i++) {
    if (p->wrap_item[i].start_char_pos > endDrawCh
        || p->wrap_item[i].start_char_pos + p->wrap_item[i].str_len < startDrawCh) {
      continue;
    }

    int offset = 0;
    for (int j = 0; j < drawContext.drawCharCount; j++) {
      offset = j + startDrawCh;
      if (offset >= p->wrap_item[i].start_char_pos
          && offset < p->wrap_item[i].start_char_pos + p->wrap_item[i].str_len) {
          if (drawContext._drawItemInfos[j].sem_color != ZWSYNTAX_ATTI_CUSTOM_COLOR)
          {
              drawContext._drawItemInfos[j].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorVariable);
          }
          else
          {
              drawContext._drawItemInfos[j].fgColor = drawContext.themeColors[(int)pretty_theme::ColorId::EditorVariable];
          }
        
      }
    }
  }
}

void LineDrawer::DrawSelectSearchHightlight(TextDrawContext &drawContext)
{
  auto &h = _drawContext->_editorModel->GetHighLight();
  if (!_drawContext->_editorView->GetSelection()._selSatus.GetStatus(ZWSELECT_SATAUS_PROCESSING)
      || h._findStringMemTrie._maxBranchLen < 256) {
    h.GetHeightlightInfo(drawContext);
  }

  if (_drawContext->searchApp)
    _drawContext->searchApp->TokenizerHostApp(drawContext);

  if (_drawContext->contentSearchApp)
    _drawContext->contentSearchApp->TokenizerHostApp(drawContext);

  auto &selection = _drawContext->_editorView->GetSelection();
  if (selection.IsColummnMode()) {
    selection.GetSelectInfoInColumnMode(drawContext._drawItemInfos, drawContext.drawCharCount,
      drawContext.leftTabAdjustWidth,
      static_cast<double>(drawContext.logicLine.GetLogicLine()) * drawContext.szChar.y,
      drawContext.szChar.y);
  } else if (drawContext.colSelModeRegion.is_empty()) {
    selection.GetSelectInfo(drawContext._drawItemInfos,
      drawContext.logicLine.GetLineNumber(), drawContext.iteror._chPos, drawContext.drawCharCount);
  }
  /* else {
     if (!_pSelection->_selSatus.GetStatus(ZWSELECT_SATAUS_PROCESSING) &&
       drawContext.lineRegion.top >= drawContext.colSelModeRegion.top && drawContext.lineRegion.bottom <=
   drawContext.colSelModeRegion.bottom) { int index = 0; int curPos = drawContext.leftStartDrawPos;

       for (; index < drawContext.drawCharCount; index++) {
         if (curPos >= drawContext.colSelModeRegion.left)
           break;
         curPos += drawContext._drawItemInfos[index].chWide;
       }

       for (; index < drawContext.drawCharCount; index++) {
         if (curPos + drawContext._drawItemInfos[index].chWide > drawContext.colSelModeRegion.right)
           break;

         drawContext._drawItemInfos[index].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::SelectionFront);
         curPos += drawContext._drawItemInfos[index].chWide;
       }
     }
   }*/
}

void LineDrawer::PaintLineToScreen(TextDrawContext &drawContext)
{
  editor_model::TEXTATTRIBUTE ta; // for custom draw

  rect rcAttrDraw                         = drawContext.lineRegion;
  editor_model::TEXTATTRIBUTE *pTextAttri = NULL;

  rcAttrDraw.left  = drawContext.leftStartDrawPos;
  rcAttrDraw.right = rcAttrDraw.left;
  drawContext._drawItemInfos[drawContext.drawCharCount].sem_color
    = 255; // menu set it to 255 so the last text will be draw

  int indexLen = 0;
  if (drawContext._drawItemInfos[0].width > 0) {
    indexLen++;
    rcAttrDraw.right += drawContext._drawItemInfos[0].width;
  }

  bool clearBack = true;
  bool drawIconFont = true;
  for (int i = 1; i <= drawContext.drawCharCount; i++) {
    DrawItemInfo &prevItem = drawContext._drawItemInfos[i - 1];
    DrawItemInfo &curItem  = drawContext._drawItemInfos[i];

    if ((prevItem.isDrawSeparate)
        || curItem != prevItem) {
      pTextAttri = nullptr;
      if (prevItem.sem_color == ZWSYNTAX_ATTI_CUSTOM_COLOR) {
        ta.crBack    = prevItem.bgColor;
        ta.crFront   = prevItem.fgColor;
        ta.nDrawMode = ZwTextDrawMode_Opaque;
        pTextAttri   = &ta;
      }
      else {
        const auto cid = static_cast<pretty_theme::ColorId>(prevItem.sem_color);
        ta.crFront   = drawContext.themeColors[(int)cid];
        if (pretty_theme::HasBackground(cid))
        {
            ta.crBack    = drawContext.themeColors[(int)pretty_theme::BackgroundOf(cid)];
            ta.nDrawMode = ZwTextDrawMode_Opaque;
        }
        else
        {
            ta.nDrawMode = ZwTextDrawMode_None;
        }
        pTextAttri   = &ta;
      }

      if (pTextAttri->nDrawMode & ZwTextDrawMode_Opaque) {
          if (clearBack)
          {
              rect rcTmp(rcAttrDraw);
              if (prevItem.isDrawSeparate 
                  && prevItem.realWidth > prevItem.width + 2.f
                  && !is_space(prevItem.uniCode) && is_space(curItem.uniCode)) {
                  rcTmp.right += rcTmp.width();
                  clearBack = false;
                  drawIconFont = false;
                  curItem.isDrawSeparate = true;
              }

              // A background equal to the view's default needs no fill.
              if (pTextAttri->crBack !=
                  drawContext.themeColors[(int)pretty_theme::ColorId::EditorBack]) {
                  drawContext._context.canvas.SetColor(FromColor(pTextAttri->crBack));
                  rcTmp.bottom += 0.5;
                  rcTmp.right += 0.5;

                  drawContext._context.canvas.FillRect(rcTmp);
              }
          }
          else
          {
              clearBack = true;
          }
      }

      drawContext._context.canvas.SetColor(FromColor(pTextAttri->crFront));

      if (!(prevItem.flags & ZWSYNTAX_ATTI_ICOFONT)) {

        if (!(prevItem.flags
              & (ZWSYNTAX_ATTI_ENTER | ZWSYNTAX_ATTI_TABLE | ZWSYNTAX_ATTI_SAPCE | ZWSYNTAX_ATTI_CTROL))) {

          if (prevItem.font) {
            DwriteFontFace *p = prevItem.font;
            rect rcTemp = rcAttrDraw;
           
           
            
            // Terminal-style builtin glyphs (box drawing / blocks / powerline):
            // Prefer vector rendering to avoid font inconsistencies.
            if (prevItem.isDrawSeparate)
            {
                if (terminal_builtin_glyphs::IsBuiltinGlyph((char32_t)prevItem.uniCode))
                {
                    auto fg = FromColor(pTextAttri->crFront);
                    terminal_builtin_glyphs::DrawBuiltinGlyph(drawContext._context.canvas, rcTemp,
                        (char32_t)prevItem.uniCode, fg);
                }
                else
                {
                    if (!clearBack)
                    {
                        prevItem.width = prevItem.realWidth;
                    }
                    p->DrawGlyphRun(drawContext._context, {rcAttrDraw.left, rcAttrDraw.bottom},
                        drawContext._drawItemInfos, i - indexLen, indexLen);
                }
            }
            else
            {
              p->DrawGlyphRun(drawContext._context, {rcAttrDraw.left, rcAttrDraw.bottom },
                drawContext._drawItemInfos, i - indexLen, indexLen);
            }
          }
        }
      }
      else {
          if (drawIconFont)
          {
              float leftOffset = 0.f;
              float topOffset  = 0.f;
              if (drawContext._drawItemInfos[i - indexLen].uniCode == 11) {
                  leftOffset = 4.f;
                  topOffset  = -1.f;
              }
              auto rc = rcAttrDraw.move(leftOffset, topOffset + prevItem.yOffset);
              DrawIconFont(rc, &drawContext._drawItemInfos[i - indexLen], indexLen);
          }
          drawIconFont = true;
      }

      rcAttrDraw.left = rcAttrDraw.right;
      indexLen        = 0;
    }
    if (curItem.width > 0) {
      indexLen++;
      rcAttrDraw.right += curItem.width;
    }
  }
}

void LineDrawer::GetNomalDrawInfo(TextDrawContext &drawContext)
{
  editor_model::LineIterator it = drawContext.iteror;
  float strartDrawPos           = drawContext.leftStartDrawPos;
  int startDrawStr              = (int)it.StrPos();
  int drawCharCount             = 0;

  editor_model::p_line_collapse_item *pCollapse =
      drawContext.logicLine.IsLastWrapperLine() ? drawContext.logicLine.GetCollapseInfo()
                                                : nullptr;

  float widthForAdjustTab = drawContext.leftTabAdjustWidth;
  while (1) {
    // A collapsed line hides its own line break: the fold icon and the greyed
    // closing line replace it visually, so never draw the trailing enter glyph.
    if (pCollapse != nullptr && it.IsEnter())
      break;

    DrawItemInfo &drawItemInfo = drawContext._drawItemInfos[drawCharCount];
    GetDrawCharInfo(drawContext, drawItemInfo, it, widthForAdjustTab);
    widthForAdjustTab += drawItemInfo.width;
    strartDrawPos += drawItemInfo.width;
    drawCharCount++;
    if (strartDrawPos > drawContext.displayRegion.right)
      break;

    if (!it.seg_step_next())
      break;
  }

  // A collapsed region shows a fold icon glyph followed by its (greyed out)
  // closing line. Both are draw-only: they never enter the model, so editing,
  // caret and selection math are unaffected.
  if (pCollapse != nullptr) {
    // Fold symbol, drawn with the icon font (like the wrapped/collapsed
    // marker) instead of an ellipsis character.
    if (drawCharCount < MAX_DRAW_LINE_LEN - 1) {
      DrawItemInfo &iconItem = drawContext._drawItemInfos[drawCharCount];
      GetDrawItemInfo(L' ', widthForAdjustTab, iconItem);
      iconItem.uniCode = 11;
      iconItem.yOffset = 1.5f;
      iconItem.flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_COLLAPSE;
      iconItem.sem_color =
          static_cast<unsigned short>(pretty_theme::ColorId::EditorLineNumberActive);
      iconItem.width = drawContext.szChar.x * 2.f;
      widthForAdjustTab += iconItem.width;
      drawCharCount++;
    }

    // The hidden closing line is shown greyed out to signal it is collapsed.
    unsigned char *p = editor_model::CollapseTailText(pCollapse);
    unsigned char *pEnd = p + pCollapse->tailPos;
    while (p < pEnd && drawCharCount < MAX_DRAW_LINE_LEN - 1) {
      int chLen = 0;
      const int uniCode = uft8_to_unicode(p, chLen);
      if (chLen <= 0) break;
      DrawItemInfo &drawItemInfo = drawContext._drawItemInfos[drawCharCount];
      GetDrawCharInfo(drawContext, drawItemInfo, uniCode, widthForAdjustTab);
      drawItemInfo.sem_color =
          static_cast<unsigned short>(pretty_theme::ColorId::TextDisabled);
      widthForAdjustTab += drawItemInfo.width;
      drawCharCount++;
      p += chLen;
    }
  }

  drawContext.drawCharCount = drawCharCount;
  drawContext.drawStrCount  = (int)it.StrPos() - (int)drawContext.iteror.StrPos();
  if (!drawContext._editorView->GetEditorApp()->TokenizerLine(drawContext)) {
    drawContext._defaultLineTokenizer.TokenizerLine(drawContext);
  }
}

bool LineDrawer::GetLeftDrawPos(TextDrawContext &drawContext)
{
  if (drawContext.displayRegion.right <= drawContext.markWidth)
    return false;

 /* bool inTokenLine                = drawContext.inTokenLine;
  bool forceDrawLine              = false;*/

  LONG   col = 0;
  double docx                      = 0.;
  
  drawContext.logicLine.DocToCol(-drawContext.lineRegion.left, col, docx, drawContext.iteror);

  /*while (1) {
    GetDrawItemInfo(drawContext.iteror._value, widthForAdjustTab, drawItemInfo);

    if (leftStartDrawPos + drawItemInfo.width >= drawContext.displayRegion.left)
      break;

    if (inTokenLine && drawContext.iteror.IsEnter()
        && drawContext.tokenTree->_tokenIter.IsWrapperAbleLine(drawContext.logicLine.GetLineNumber())) {
      forceDrawLine = true;
      break;
    }

    leftStartDrawPos += drawItemInfo.width;
    widthForAdjustTab += drawItemInfo.width;

    if (!drawContext.iteror.seg_step_next())
      break;
  }*/

  // judge line is too short,no need draw
 /* if (!forceDrawLine
      && (drawContext.iteror.is_go_seg_end()
          || leftStartDrawPos + drawItemInfo.width < drawContext.displayRegion.left))
    return false;*/

  drawContext.leftStartDrawPos   = drawContext.lineRegion.left + docx;
  drawContext.leftTabAdjustWidth = docx;
  return true;
}

void LineDrawer::ApplyInProcSyntax(TextDrawContext &drawContext)
{
  const int lineNumber    = drawContext.logicLine.GetLineNumber();
  const int leftStartChar = static_cast<int>(drawContext.iteror._chPos);
  const int maxLen        = drawContext.drawCharCount;

  // Compute only the visible column window for this line. A folded region makes
  // the drawn lines non-contiguous, so each line is ensured here (cheap once the
  // window is covered).
  const editor_model::SyntaxHighlightData &data = drawContext._editorModel->GetHighlightData();
  if (!data.IsLineCovered(lineNumber, leftStartChar, leftStartChar + maxLen)) {
    drawContext._editorModel->EnsureHighlightRange(lineNumber, lineNumber, leftStartChar,
                                                   leftStartChar + maxLen);
  }

  const std::vector<editor_model::SyntaxHighlightRun> &runs = data.Line(lineNumber);
  if (runs.empty()) {
    return;
  }

  // Runs are sorted by column, so start at the first one that can intersect the
  // visible window and stop once past it. Without this, every frame scanned all
  // runs of a minified (very long) line even though only a few are visible.
  auto it = std::lower_bound(
      runs.begin(), runs.end(), leftStartChar,
      [](const editor_model::SyntaxHighlightRun &run, int startChar) {
        return run.endChar <= startChar;
      });
  for (; it != runs.end(); ++it) {
    const editor_model::SyntaxHighlightRun &run = *it;
    int start = run.startChar - leftStartChar;
    int end   = run.endChar - leftStartChar;
    if (start >= maxLen) break;
    if (end <= 0) continue;
    if (start < 0) start = 0;
    if (end > maxLen) end = maxLen;
    for (int i = start; i < end; i++) {
      drawContext._drawItemInfos[i].sem_color = static_cast<unsigned short>(run.semColor);
    }
  }
}

void LineDrawer::DrawIconFont(rect &rcDraw, DrawItemInfo *fontItemInfo, int len)
{
  rect rc(rcDraw);
  int nOffset   = 0;
  auto &fontMgr = DWriteFontMgr::Singleton();

  for (int i = 0; i < len; i++) {
    rc.right = rc.left + fontItemInfo[i].width;
    fontMgr.DrawIcoFont(_drawContext->_context, {rc.left - 3.f, rc.bottom}, fontItemInfo[i].uniCode);

    rc.left = rc.right;
  }
}

void LineDrawer::GetDrawCharInfo(TextDrawContext &drawContext, DrawItemInfo &item, const editor_model::LineIterator& it,
    double widthForAdjustTab)
{
    GetDrawCharInfo(drawContext, item, it._value, widthForAdjustTab);
    if (_isConsole)
    {
        item.width *= it.GetCharCount();
    }
}

void LineDrawer::GetDrawCharInfo(TextDrawContext &drawContext, DrawItemInfo &item, int charValue,
    double widthForAdjustTab)
{
    GetDrawItemInfo(charValue, widthForAdjustTab, item);

    switch (charValue) {
    case 0x0d:
    case 0x0a:
        item.sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorWhitespace);
        item.flags |= ZWSYNTAX_ATTI_ENTER;
        if (drawContext.showSapce)
            item.flags |= ZWSYNTAX_ATTI_ICOFONT;
        break;
    case 0x09:
        item.sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorWhitespace);
        item.flags |= ZWSYNTAX_ATTI_TABLE;
        if (drawContext.showSapce)
            item.flags |= ZWSYNTAX_ATTI_ICOFONT;
        break;
    case 0x20:
        item.sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorWhitespace);
        item.flags |= ZWSYNTAX_ATTI_SAPCE;
        if (drawContext.showSapce)
            item.flags |= ZWSYNTAX_ATTI_ICOFONT;
        break;
    default:
        if (fast_is_control(charValue)) {
            item.flags |= ZWSYNTAX_ATTI_CTROL;
        }
        break;
    }
}

TextDrawContext::TextDrawContext(EditorModel *model, context const &context_)
  : logicLine(model), _context(context_), _editorModel(model)
{
}

TextDrawContext::~TextDrawContext() {}

bool LineDrawer::GetDrawItemInfo(int unicodeChar, double baseWidth, DrawItemInfo &drawItemInfo)
{
  drawItemInfo.uniCode = unicodeChar;
  return _drawContext->_editorModel->GetFontProfile()->GetDrawItemInfo(
      {(unsigned)unicodeChar, baseWidth, false, _isConsole,
       _drawContext->_editorModel->GetTabSize()},
      drawItemInfo);
}
} // namespace editor_app
