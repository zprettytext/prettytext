#pragma once
#include "LineTokenizer.h"
#include "editor/model/EditorModelDefine.h"
#include "PrettyUtils/ui/theme/ThemeTypes.h"

namespace editor_app
{
#define MAX_DRAW_LINE_LEN 1024
class ViewSearchApp;
class FileContentSearchApp;

struct TextDrawContext {
    TextDrawContext(EditorModel *app, context const &_context);
    ~TextDrawContext();
    editor_model::TextLineTrait *trait = nullptr;
    float markWidth                    = 0;
    double leftStartDrawPos             = 0;
    double leftTabAdjustWidth           = 0;
    int drawCharCount                  = 0;
    int drawStrCount                   = 0;

    point szChar;
    const pretty_theme::Style* themeStyle = nullptr;
    const pretty_theme::Color *themeColors       = nullptr;
    editor_model::LogicLine logicLine;
    editor_model::LineIterator iteror;
    rect lineRegion;
    rect displayRegion;
    rect colSelModeRegion;
    ZwPoint ptCaretScreen;
    FontProfile* fontSlot = nullptr;
    DrawItemInfo _drawItemInfos[MAX_DRAW_LINE_LEN];
    LineTokenizer _defaultLineTokenizer;
    EditorView *_editorView                      = nullptr;
    EditorModel *_editorModel                    = nullptr;
    ViewSearchApp *searchApp               = nullptr;
    FileContentSearchApp *contentSearchApp = nullptr;
    std::unique_ptr<SearchAppContext> searchAppContext;
    context const &_context;
    bool showSapce   = false;
};
class LineDrawer
{
public:
    LineDrawer(EditorModel *app, rect &rcDisPlay, TextDrawContext &drawContext);
    void StartDraw(TextDrawContext &drawContext);
    void StartDrawLine(TextDrawContext &drawContext);
    void DrawLine(TextDrawContext &drawContext);
    void DrawHttplink(TextDrawContext &drawContext);
    bool StepNextLine(TextDrawContext &drawContext);
    void EndDraw(TextDrawContext &drawContext);

private:
    void GetDrawCharInfo(TextDrawContext& drawContext, DrawItemInfo& item, const editor_model::LineIterator& it, double widthForAdjustTab);
    void GetDrawCharInfo(TextDrawContext &drawContext, DrawItemInfo &item, int charValue,double widthForAdjustTab);
    void DrawSelectSearchHightlight(TextDrawContext& drawContext);
    void PaintLineToScreen(TextDrawContext &drawContext);
    void GetNomalDrawInfo(TextDrawContext &drawContext);
    bool GetLeftDrawPos(TextDrawContext &drawContext);
    void ApplyInProcSyntax(TextDrawContext &drawContext);
    void PrefetchWrappedLines(TextDrawContext &drawContext);
    static int SublineCharCount(const editor_model::LogicLine &line);
    void DrawIconFont(rect &rcDraw, DrawItemInfo *fontItemInfo, int len);
    bool GetDrawItemInfo(int unicodeChar, double baseWidth, DrawItemInfo &drawItemInfo);

public:
    TextDrawContext *_drawContext;
    editor_model::LogicLine _startDrawLogicLine;
    rect _startLineRegion;
    bool _isConsole = false;
};
} // namespace editor_app