#pragma once
#include "PrettyUtils/ui/theme/ThemeTypes.h"
#include "editor/logic/LineHandler.h"
#include "editor/logic/Caret.h"
#include "editor/draw/LineMarker.h"
#include "editor/logic/Selection.h"

#include <string>

namespace editor_app {

  class EditorView :public scroller_base
  {
  public:
    EditorView(EditorApp* editorApp, EditorModel* editApp);
    virtual ~EditorView();
    //virtual bool Create(HWND hParentWnd, const PrettyTextAppInitParas& paras);
    virtual int  ProcessDragDrop();
   

    //virtual editor_model::TEXTATTRIBUTE *TransateLineSyntax(EditorDrawItemInfo *fontItemInfo) { return NULL; }
    virtual BOOL ProcessShutKey(int bCtrlFlag, intptr_t key) { return FALSE; }
    //virtual intptr_t Notify(EditorApp_Cmd cmd, const NotifyParas& notifyParas);
    virtual void OnBecomeBackground(bool bBackground);

    void FileStatusChanged(editor_model::FileStatus status);
    void InvalidScreenRegion(const rect& rcScreen);
    void InvalidFull(BOOL includeLeftFix);
    void InvalidTextRegion(const ZwRect& rcTextRegion, bool includeLeftFix);
    void InvalidDocRegion(const rect& docRegion, bool includeLeftFix);
    void InvalidTextRegionAfterLineCol(const ZwPoint& startLineCol, BOOL includeLeftFix);
    void SetTheme(const std::string &theme);
    //void LoadFont(const editor_model::Font &fontInfo, EditConfig &kEditConfig);
    //int GetLogicLine(int docPos);
    void GotoLine(int lineNumber);
    float GetFixLeftWidth() { return _lineMarker.GetWidth() + _padding; }
    float GetScrollBarWidth();
    void GetBaseViewContextMenu(basic_menu* menu, const LinePointInfo& linePointInfo);
    int GetLogicLine(float docPos);
    int QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState);
    BOOL DocToLineCol(const point& ptDoc, ZwPoint& ptLineCol, point& outDocPos);
    BOOL LineColToDoc(const ZwPoint& ptLineCol, point& ptDoc);
    //void MakeCollapseLineVisable(const ZwPoint &ptLineCol);
    BOOL LineColToLogicLineCol(const ZwPoint& ptLineCol, ZwPoint& ptDoc);
    BOOL LogicLineColToLineCol(const ZwPoint& ptDoc, ZwPoint& ptLineCol);
    void ScreenToDocPos(const point& ptScreen, point& ptDoc);
    void DocToScreenPos(const point& ptDoc, point& ptScreen);
    void DocToScreenRegion(const rect& docRegion, BOOL includeLeftFix, rect& screenRegion);
    void TextToScreenRegion(const ZwRect& textRegion, BOOL includeLeftFix, rect& screenRegion);

    BOOL ScreenToDocLineCol(const point& ptScreen, point& ptDoc, ZwPoint& ptLineCol);

    int GetVScrollLines() const;
    double GetVScrollRange() const;
    double GetVScrollPos();
    double GetHScrollPos();
    double GetDocHeight() const;
    double GetDisplayDocWidth() const;
    double GetTextContentWidth();

    void SetVScrollLine(int line);
    void on_scroll(point p, bool h, bool v);
    void SetVScroll(double pos);
    void SetHScroll(double pos);
    void SetAllowHScroll(bool allow);
    // Tab stops changed: rebuild wrap info, the horizontal range and the
    // caret's cached document position before repainting.
    void OnTabSizeChanged();

    void Reset();
    void OnSwitchForeground(bool isForeground);
    void OnLoadData(const EditorAppInitParas& initParas);

    // Hides `collapsLines` lines after `lineNumber`. `tail` is draw-only text
    // (e.g. `...` + the closing tag) shown after the collapsed line.
    int  CollapseLine(int lineNumber, int collapsLines, const std::string& tail = std::string());
    int  UnCollapseLine(int lineNumber);
    // Expands any collapsed fold hiding `lineNumber` so the line becomes visible.
    void MakeCollapseLineVisible(int lineNumber);
    void HandleCollapseLine(const LinePointInfo& linePointInfo);
    // Derived from the elements view's focused-control id (element::get_view
    // -> view::get_context().focus_id).
    bool HasFocus();

    //overwrite element
    view_limits limits(context const& ctx) const override;
    void draw(context const& ctx) override;
    int mouse_interact() const override;
    // Accepts file drops so the app under the cursor decides what a dropped file means,
    // instead of the window-level fallback asking the active document tab.
    int get_event_ability() override;
    bool click(context const& ctx, mouse_button btn) override;
    void drag(context const& ctx, mouse_button btn) override;
    void GetLinePointInfo(const point& pos, LinePointInfo& linePointInfo);
    bool cursor(context const& ctx, point p, cursor_tracking /* status */, cursor_type& cursorType)  override;
    void begin_focus(context const& ctx, focus_request /*req*/)  override;
    bool end_focus(context const& ctx) override;
    std::any  get_cmd(get_cmd_id cmd) const override;
    bool key(context const& ctx, key_info k) override;
    bool text(context const& ctx, text_info info) override;
    bool get_ime_input_pos(context const& ctx, point& pos) override;
    void notify(const event_para& ep, event_out_para& eop) override;
    void set_region(const rect &val) override;
    void set_visible(bool isVisible) override;
    bool scroll(context const& ctx, point dir, point p) override;


    point get_doc_range()  override;
    void OnIdle(int64_t idleCnt);
    void MakeVisable(const point& pos, bool isScreenPos);
    Caret& GetCaret() { return _caret; }
    Selection& GetSelection() { return _selection; }
    void SetScrollChangedCallback(std::function<void()> fn) { _onScrollChanged = std::move(fn); }
    // Optional overlay painted after the text and the scroll bars but still
    // clipped to this view, for controls that belong to the view (e.g. the
    // console's "jump to bottom" chip) and must disappear with it.
    void SetOverlayDrawCallback(std::function<void(context const&)> fn) { _onOverlayDraw = std::move(fn); }
    LineHandler& GetLineHandler() { return _lineHandler; }
    EditorApp* GetEditorApp() { return _editorApp; }
    EditorModel* GetEditorModel() { return _editModel; }
    void SetDisplayDocWidth(double displayDocWidth) {  _displayDocWidth = displayDocWidth; }

  private:
    void ScheduleAutoWrapper();
    Caret  _caret;
  public:
    EditorModel* _editModel = nullptr;
    EditorApp* _editorApp = nullptr;
    ZwStatus _viewAttri;
    LineHandler      _lineHandler;
    LineMarker       _lineMarker;
    Selection        _selection;

  public:
    float  _padding = 3.f;
    const pretty_theme::Style*  _theme = nullptr;
    int _maxLenLine = 0;
    double _displayDocWidth = 0.f;
    int64_t _upScrollTask = -1;
    int64_t _wrapperTask = -1;
    std::function<void()> _onScrollChanged;
    std::function<void(context const&)> _onOverlayDraw;
    ZwPoint _lastClickPos;
  };
}
