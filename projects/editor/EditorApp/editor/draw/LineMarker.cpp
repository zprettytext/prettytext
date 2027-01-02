#include "stdafx.h"
#include "LineMarker.h"
#include "LineDrawer.h"

namespace editor_app
{
LineMarker::LineMarker(EditorView *editView)
{
    _editView = editView;
}

float LineMarker::GetWidth()
{
    float ret = 0.f;
    if (_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineNumber))
        ret += _lineNumberWidth;
    if (_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineMarker))
        ret += LINEMARK_WIDTH;
    return ret;
}

void LineMarker::SetMaxLineNumber(int nLineNumber)
{
    int tmp = GetDigitS(nLineNumber);
    if (tmp < 4)
        tmp = 4;
    if (_lineDigits != tmp) {
        _lineDigits      = tmp;
        float w          = _editView->_editModel->GetFontProfile()->GetDigitWidth();
        _lineNumberWidth = w * _lineDigits + 5;
    }
}

void LineMarker::DrawLineMarker(TextDrawContext &drawContext, editor_model::LogicLine &startDrawLogicLine,
    rect startLineRegion)
{
    float markWidth = GetWidth();
    rect rcMarker(drawContext.displayRegion);
    rcMarker.right   = markWidth;
    rcMarker.left    = 0;
    auto &canvas     = drawContext._context.canvas;
    auto lineHeight  = drawContext._editorModel->GetLineHeight();
    auto &fontMgr    = DWriteFontMgr::Singleton();
    auto fontProfile = drawContext._editorModel->GetFontProfile();

    if (!_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineNumber | EditorAppAttri_HasLineMarker)) {
        return;
    }
    canvas.SetColor(FromColor(_editView->_editorApp->get_theme_color(0)));
    canvas.FillRect(rcMarker);
   
    // EditorFontFace* font = _editView->GetDefautFont();
    // EditorFontFace* picFont = EditorFontMgr::SingleInstance().GetFontFace(L"iconfont", font->_fontSize, font->_style);

    if (drawContext.displayRegion.left < markWidth) {
        if (_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineNumber)) {
            canvas.SetColor(rgba(0x62, 0x63, 0x64, 0xff));
            canvas.SetLineWidth(1.f);
            canvas.DrawLine(rcMarker.top_right(), rcMarker.bottom_right());
        }

        if (!startDrawLogicLine.IsValid()) {
            return;
        }

        if (startDrawLogicLine._sublineIndex != 0) {
            startLineRegion = startLineRegion.move(0,
                (startDrawLogicLine.GetLogicLines() - startDrawLogicLine._sublineIndex) * lineHeight);
            if (!startDrawLogicLine.GoNextLine(false))
                return;
        }
        if (rcMarker.top < drawContext.displayRegion.bottom) {
            wchar_t txtLine[64];
            canvas.SetColor(rgba(0x66, 0x66, 0x66, 0xff));

            rect rcDraw(startLineRegion);
            while (rcDraw.top < drawContext.displayRegion.bottom) {
                rcDraw.right = markWidth;
                rcDraw.left  = rcDraw.right - 10.f;
                if (_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineNumber)) {
                    rcDraw.left -= 6.f;
                }

                int clopseIndex = 0;
                if (startDrawLogicLine.IsCollapsed()) {
                    clopseIndex = IcoFontIds::TriangleRight;
                } else if (_editView->_editModel->GetHighlightData().IsFoldStart(
                               startDrawLogicLine.GetLineNumber())) {
                    clopseIndex = IcoFontIds::TriangleDown;
                }

                if (clopseIndex > 0) {
                    fontMgr.DrawIcoFont(drawContext._context, {rcDraw.left + 4.f, rcDraw.bottom}, clopseIndex);
                }

                if (_editView->_viewAttri.GetStatus(EditorAppAttri_HasLineNumber)
                    && !startDrawLogicLine.IsComboPreLine()
                    ) {
                    _itow_s(startDrawLogicLine.GetLineNumber() + 1, txtLine, 10);
                    auto len = (int)wcslen(txtLine);
                    std::wstring text(txtLine);
                    rcDraw.left = rcDraw.right - len * fontProfile->GetDigitWidth();
                    fontMgr.DrawSimpleText(drawContext._context,
                        rcDraw.move(-LINEMARK_WIDTH, 0).bottom_left(), text);

                    // canvas.FillText(ZW_W2UTF(txtLine), rcDraw.move(-LINEMARK_WIDTH,0), align::middle | align::right);
                }

                rcDraw = rcDraw.move(0, startDrawLogicLine.GetLogicLines() * lineHeight);
                if (!startDrawLogicLine.GoNextLine(false))
                    break;
            }
        }
    }
}
} // namespace editor_app