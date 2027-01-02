#include "stdafx.h"
#include "ModifyGroup.h"
#include "EditorModel/textbuffer/TextModel.h"

namespace editor_model {

    ModifyGroup::ModifyGroup(TextModel* textTree) :_textTree(textTree)
    {
        _newModifyRecordFlag = true;
        _LogicLinesBeforeMod = _textTree->GetLogicLines();
        _LinesBeforeMod = _textTree->GetLines();
        _modify = false;
        _insertSize = 0;
        _scrollLine = _textTree->GetScrollLine();
    }

    ModifyGroup::~ModifyGroup()
    {
        if (!_modify) {
            return;
        }
        int status = FileStatus_None;
        if (_LogicLinesBeforeMod != _textTree->GetLogicLines()) {
            status |= FileStatus_LogicLines;
            _textTree->SetScrollLine(_scrollLine);
        }

        if (_LinesBeforeMod != _textTree->GetLines()) {
            status |= FileStatus_Lines;
        }

        // Touched lines in the edited document: the change starts at oldStartLine
        // and, after the net line delta, ends at oldEndLine + lineDelta.
        const int lineDelta    = _textTree->GetLines() - _LinesBeforeMod;
        const int newStartLine = _range.oldStartLine;
        int       newEndLine   = _range.oldEndLine + lineDelta;
        if (newEndLine < newStartLine) {
            newEndLine = newStartLine;
        }

        if (_updateHScrollBar)
        {
            _textTree->UpdateHScroll(newStartLine, newEndLine);
        }

        TextLine start_line(_textTree);
        start_line.GotoLine(newStartLine, false);

        int y1 = newStartLine;
        while (y1 <= newEndLine) {
            start_line.RegenHttplinkInfo();
            if (!start_line.NextLine()) {
                break;
            }
            y1++;
        }

        _textTree->FileStatusChanged((FileStatus)status);
        // The editor repaints all visible lines on any invalidate, so a region is
        // not worth computing here; just request a full redraw.
        _textTree->Redraw();

        if (_range.oldStartLine >= 0) {
            _range.lineDelta  = lineDelta;
            // A single op or a delete+insert pair at the same place is one
            // contiguous range; more ops are treated as a full refresh.
            _range.contiguous = _range.contiguous && _modifyOpCount <= 2;
            _textTree->OnModifyGroupCompleted(_range);
        }
    }

    bool ModifyGroup::GetNewRecordFlag(bool clearNewRecFlag)
    {
        bool ret = _newModifyRecordFlag;
        if (_newModifyRecordFlag) {
            _newModifyRecordFlag = false;
        }
        return ret;
    }

    void ModifyGroup::OnEndModify(const ZwPoint& oldStartLineCol, const ZwPoint& oldEndLineCol,
        const ZwPoint& newStartLineCol, const ZwPoint& newEndLineCol, BOOL insert)
    {
        int opOldStart = oldStartLineCol.y;
        int opOldEnd   = oldEndLineCol.y;
        if (opOldStart > opOldEnd) {
            int tmp    = opOldStart;
            opOldStart = opOldEnd;
            opOldEnd   = tmp;
        }
        int opOldStartCol = oldStartLineCol.x;
        int opOldEndCol   = oldEndLineCol.x;
        if (opOldStartCol > opOldEndCol) {
            int tmp       = opOldStartCol;
            opOldStartCol = opOldEndCol;
            opOldEndCol   = tmp;
        }
        if (_range.oldStartLine < 0) {
            _range.oldStartLine = opOldStart;
            _range.oldEndLine   = opOldEnd;
            _range.oldStartCol  = opOldStartCol;
            _range.oldEndCol    = opOldEndCol;
            _range.contiguous   = true;
        }
        else {
            if (opOldStart > _range.oldEndLine + 1 || opOldEnd + 1 < _range.oldStartLine) {
                _range.contiguous = false;
            }
            if (opOldStart < _range.oldStartLine) {
                _range.oldStartLine = opOldStart;
            }
            if (opOldEnd > _range.oldEndLine) {
                _range.oldEndLine = opOldEnd;
            }
            if (opOldStartCol < _range.oldStartCol) {
                _range.oldStartCol = opOldStartCol;
            }
            if (opOldEndCol > _range.oldEndCol) {
                _range.oldEndCol = opOldEndCol;
            }
        }

        // Where the untouched suffix begins in the edited line. Only meaningful
        // for a same-line edit: the last insert's end column, or the delete's
        // start column. Multi-line consumers ignore it.
        _range.newStartCol = insert ? newEndLineCol.x : newStartLineCol.x;
        _modifyOpCount++;
        _newModifyRecordFlag = false;
        _modify = true;
    }

}