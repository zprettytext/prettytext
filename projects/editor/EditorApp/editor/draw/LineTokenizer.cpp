#include "stdafx.h"
#include "LineTokenizer.h"
#include "LineDrawer.h"

namespace editor_app {
namespace {
// DrawItemInfo::sem_color stores a ColorId value; the legacy tokenizer only
// distinguishes plain text, numbers and strings.
constexpr int TOK_TEXT   = static_cast<int>(pretty_theme::ColorId::EditorFront);
constexpr int TOK_NUMBER = static_cast<int>(pretty_theme::ColorId::EditorNumber);
constexpr int TOK_STRING = static_cast<int>(pretty_theme::ColorId::EditorString);
}  // namespace
constexpr int max_token_line_len = 512*1024; //512k
void LineTokenizer::TokenizerLine(TextDrawContext &drawContext)
{
    if (!_isValid) {
        return;
    }
    int endDrawCh = drawContext.iteror._chPos + drawContext.drawCharCount;
    int curDrawCh = drawContext.iteror._chPos;
    int offset    = curDrawCh;

    if (curDrawCh < _curTokenEndChPos) {
        if (_tokenType != TOK_TEXT) {
            while (curDrawCh <= _curTokenEndChPos && curDrawCh <= endDrawCh) {
                drawContext._drawItemInfos[curDrawCh - offset].sem_color = _tokenType;
                curDrawCh++;
            }
        }
        else {
            curDrawCh = _curTokenEndChPos + 1;
        }
    }
    if (curDrawCh > endDrawCh)
        return;

    int findState = -1;

    BOOL hex         = FALSE;
    BOOL firstZero   = FALSE;
    BOOL includeLast = FALSE;

    for (int i = (int)iter.ChPos();;) {
        switch (_currenState) {
        case TOK_TEXT:
            if (fast_isdigit(iter._value)) {
                if (preCharIsBound) {
                    findState    = TOK_TEXT;
                    includeLast  = FALSE;
                    _currenState = TOK_NUMBER;
                    hex          = FALSE;
                    firstZero    = (iter._value == '0');
                }
            }
            else if (iter._value == '"') {
                findState    = TOK_TEXT;
                includeLast  = FALSE;
                _currenState = TOK_STRING;
            }
            else {
                preCharIsBound = is_word_boundary(iter._value);
            }
            break;

        case TOK_NUMBER: {
            BOOL isDigit = TRUE;
            if (hex) {
                if (!fast_is_hex(iter._value)) {
                    isDigit = FALSE;
                }
            }
            else {
                if (!fast_isdigit(iter._value)) {
                    if (firstZero && (iter._value == 'x' || iter._value == 'X')) {
                        hex = TRUE;
                    }
                    else {
                        isDigit = FALSE;
                    }
                }
            }
            if (!isDigit) {
                if (iter._value == '"') {
                    findState    = TOK_TEXT;
                    includeLast  = FALSE;
                    _currenState = TOK_STRING;
                }
                else if (is_word_boundary(iter._value)) {
                    preCharIsBound = TRUE;
                    findState      = TOK_NUMBER;
                    includeLast    = FALSE;
                    _currenState   = TOK_TEXT;
                }
                else {
                    _currenState   = TOK_TEXT;
                    findState      = TOK_TEXT;
                    includeLast    = TRUE;
                    preCharIsBound = FALSE;
                }
            }
        } break;

        case TOK_STRING:
            if (iter._value == '\\' && iter.RightLen() > 0) {
                if (*(iter._cur_data + 1) == '"') {
                    i++;
                    iter.step_next();
                }
            }
            else {
                if (iter._value == '"') {
                    preCharIsBound = TRUE;
                    findState      = TOK_STRING;
                    _currenState   = TOK_TEXT;
                    includeLast    = TRUE;
                }
            }
            break;

        default: break;
        }

        BOOL goEnd = !iter.step_next();
        if (goEnd && _currenState == TOK_NUMBER) {
            findState = TOK_NUMBER;
        }
        if (findState >= 0 || goEnd) {
            if (goEnd) {
                if (findState < 0 && _currenState == TOK_STRING) {
                    findState = TOK_TEXT;
                }
                includeLast = TRUE;
            }

            if (findState >= 0) {
                if (findState != _tokenType) {
                    _curTokenStartChPos = _curTokenEndChPos + 1;
                }

                _curTokenEndChPos = i - (1 - includeLast);
                _tokenType        = findState;

                if (curDrawCh <= _curTokenEndChPos) {
                    if (_tokenType != TOK_TEXT) {
                        while (curDrawCh <= _curTokenEndChPos && curDrawCh <= endDrawCh) {
                            drawContext._drawItemInfos[curDrawCh - offset].sem_color = _tokenType;
                            curDrawCh++;
                        }
                    }
                    else {
                        curDrawCh = _curTokenEndChPos + 1;
                    }
                }
                findState = -1;

                if (curDrawCh > endDrawCh)
                    break;
            }
        }

        i++;
        if (goEnd) {
            break;
        }
    }
}

void LineTokenizer::StartDrawNewLine(editor_model::LogicLine &logicLine)
{
    _isValid = true;
    if (logicLine.GetLength() > max_token_line_len) {
        _isValid = false;
        return;
    }
    if (logicLine.IsValid()) {
        iter.attach(&logicLine);
        iter.go_start();
    }
    _curTokenEndChPos   = -1;
    _curTokenStartChPos = -1;
    _currenState = _tokenType = TOK_TEXT;
    preCharIsBound            = true;
}
} // namespace editor_app