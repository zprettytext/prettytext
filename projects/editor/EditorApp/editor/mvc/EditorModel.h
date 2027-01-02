#pragma  once
#include "logic/Heighlight.h"

#include <functional>


namespace editor_app {
  class EditorModel :public editor_model::TextModel
  {
  public:
    EditorModel();
    ~EditorModel();
    int GetAppType() const { return _appType; }
    void SetAppType(int val) { _appType = val; }

  public:
    double GetLineHeight() override;
    std::unique_ptr<editor_model::TextDrawContext> CreateTextDrawContext()  override;
    void SetCaretPos(const ZwPoint& ptLineCol, bool makeVisible) override;;
    void MakeCaretPosValid() override;
    void SetSelectRegion(const ZwPoint& startLineCol, const ZwPoint& endLineCol, bool bColumnMode, bool notify = true) override;
    void RedrawDocRegion(rect& region, bool redawLeftLabel)  override;
    void Redraw() override;
    void FileStatusChanged(editor_model::FileStatus status);
    void OnModifyGroupCompleted(const editor_model::ModifyGroupRange& range) override;
    virtual bool GetLineTextAttribute(TextDrawContext& drawContext) { return false; }
    virtual editor_model::TEXTATTRIBUTE* GetTextAttributeItem(editor_model::TextLine* line, DrawItemInfo* fontItemInfo, int offset) { return nullptr; }
    virtual editor_model::TEXTATTRIBUTE* TransateLineSyntax(DrawItemInfo* fontItemInfo) { return nullptr; }
    double GetTextRegionWidth() override;
    bool  IsAutoWrapper() override;
    void  UpdateHScroll(int fromLine, int toLine) override;
    void  OnSetLanguage(const std::string& name) override;
    void  OnHighlightSettled() override;
    int   GetScrollLine() override;
    void  SetScrollLine(int line) override;
    double GetColumnWidth() const override;
    // Tab stop width in space advances. Every width consumer (drawing, caret
    // math, wrapping, horizontal range) reads it through here.
    int   GetTabSize() { return GetLineTrait()->_tab_len; }
    void  OnBeforeReload() override;
    void  OnPoolReset() override;
    bool  IsHostWindowVisible() const override;
  public:
    double GetDocHeight();
    double ColumWidth() const;
    void  LoadNewFile(const EditorAppInitParas& paras);
    //EditorView* GetEditView() { return _editView.get(); }
    bool IsVadlid() { return TextModel::IsValid(); }
    bool IsInSearch();
    void UpdateTabelNameStatus(BOOL bSetModify);
    void OnLoadData();
    void InvalidView();
    void ReloadFile(int codePage);
    // True while the last reload attempt failed: the next file-modify check must
    // retry even if the write stamp is inside the settle window.
    bool HasPendingReload() const { return _reloadPending; }
    void UpdateStatusBar(int index = -1);
    bool SaveToBuffer(PrettyBuffer& buffer);
    void ClearData();
    void FlushBlank();
    void SetEditView(EditorView* editorView) { _editorView = editorView; }
    void SetTextChangedCallback(std::function<void()> fn) { _onTextChanged = std::move(fn); }
    void SetModifyGroupCallback(std::function<void(const editor_model::ModifyGroupRange&)> fn) { _onModifyGroupCompleted = std::move(fn); }
    Highlight& GetHighLight() { return _highLight; }
    std::string GetLanguageName();
    FontProfile* GetFontProfile() { return _fontProfile; }
    void SetFontProfile(FontProfile *fontProfile) { _fontProfile = fontProfile; }
  private:
    EditorView* _editorView = nullptr;
    std::function<void()> _onTextChanged;
    std::function<void(const editor_model::ModifyGroupRange&)> _onModifyGroupCompleted;
    FontProfile *_fontProfile = nullptr;
    Highlight    _highLight;
    int  _appType = 0;
    bool    _reloadPending       = false;
    int64_t _reloadRetryDeadline = 0;

    // Arms (or expires) the retry state after a failed reload attempt.
    void ScheduleReloadRetry(int64_t windowMs);
  };
}