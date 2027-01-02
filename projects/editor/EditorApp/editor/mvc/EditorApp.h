#pragma  once
#include "BaseApp.h"
namespace editor_app
{
  class  EditorModel;
  class  EditorView;
  struct TextDrawContext;
  struct LinePointInfo;

  class EditorApp :public BaseApp
  {
  public:
    EditorApp(view* _view);
    ~EditorApp();
    element* GetEditorView() override;
    std::string GetName() override { return "editor"; }
   
    void OnIdle(int64_t idleCnt) override;
    void OnThemeChanged() override;
    void LoadSetting()  override;
    virtual bool TokenizerLine(editor_app::TextDrawContext& drawContext) { return false; }
    virtual bool click(context const& ctx, const mouse_button& btn, LinePointInfo& linePointInfo) { return false; }
    virtual bool key(context const& ctx, key_info k) { return false; }
    virtual bool cursor(context const &ctx, point p, LinePointInfo& linePointInfo) { return false; }
    virtual bool text(context const& ctx, text_info info){ return false; }
    virtual bool scroll(context const& ctx, point dir, point p) { return false; }
    virtual uint32_t get_theme_color(int index);
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;
    std::any        GetCmd(EditorAppGetCmd cmd) override;
    bool Create(const EditorAppInitParas& paras)  override;
    void OnFileReloaded(const EditorAppInitParas& paras) override;
    editor_app::EditorView* GetEditView();
    // Adds _editView on top of the base views: composite apps (MarkdownApp)
    // return a layout from GetEditorView(), while the focus sits inside it.
    void CollectFocusableViews(std::vector<element*>& views) override;
    // Called by the view's destructor; keeps _editView from dangling when the
    // host destroys the view before the app.
    void ClearEditView(editor_app::EditorView* view);
    editor_app::EditorModel* GetEditModel();
    std::wstring GetAliasPath();
    // Markdown preview/split layout mode. Only markdown apps support it; the
    // default is "unsupported" so the base-view menu can hide the entry.
    virtual void SetMarkdownViewMode(int mode) {}
    virtual int  GetMarkdownViewMode() const { return -1; }
  public:
    void SearchSelectText();
    // showPlane=false runs the search (highlight + result panel) without opening
    // the search plane, used for a selection that fits in one line.
    void SearchText(editor_model::SearchInputPara& searchPara, bool upSearchText, bool showPlane = true);
    void ReplaceCurrent(const editor_model::SearchInputPara& searchPara, const std::string& replaceText);
    void ReplaceAllText(const editor_model::SearchInputPara& searchPara, const std::string& replaceText);
    // Converts the selected text, or the whole document when nothing is
    // selected, between Simplified and Traditional Chinese.
    void ConvertChinese(bool toTraditional);
    // Forward a committed contiguous edit to the ViewSearch app so its cached
    // match positions can be shifted without a full re-search.
    void OnModifyGroupCompleted(const editor_model::ModifyGroupRange& range);
  protected:
    editor_app::EditorView* _editView = nullptr;
    std::unique_ptr<editor_app::EditorModel> _editorModel;
  };
}