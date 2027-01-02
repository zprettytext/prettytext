#pragma once
#include "mvc/EditorApp.h"
#include "MarkdownView.h"

#include <memory>
#include <string>

namespace editor_app {

class MarkdownToolbar;

// Markdown editor: hosts the source EditorView (left) and the rendered
// MarkdownView (right) in a split layout, sharing one EditorModel. The text
// editor is the source of truth (editing + undo/redo); MarkdownView re-renders
// from the model's text on every change.
class MarkdownApp : public EditorApp
{
  public:
    MarkdownApp(view* view_);
    ~MarkdownApp();
    std::string GetName() override { return "markdown"; }

    bool Create(const EditorAppInitParas& paras) override;
    void OnFileReloaded(const EditorAppInitParas& paras) override;
    element* GetEditorView() override;
    element* GetTabView() override;
    // The preview is edited in place, so it takes the focus on its own.
    void CollectFocusableViews(std::vector<element*>& views) override;
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;
    void OnViewReady() override;
    void OnIdle(int64_t idleCnt) override;
    void OnThemeChanged() override;

    std::wstring GetTitle() const;
    std::wstring GetFilePath() const;

    // Split layout: both panes / source only / preview only.
    void SetMarkdownViewMode(int mode) override;
    int  GetMarkdownViewMode() const override { return _viewMode; }

    // In-place preview editing: the preview forwards committed text and
    // editing keys to the source editor's pipeline (the shared EditorModel is
    // the single source of truth for insert / undo / line splitting).
    bool ForwardPreviewText(context const& ctx, text_info info);
    bool ForwardPreviewKey(context const& ctx, key_info k);

  private:
    void BuildSplitView();
    void ApplyMarkdownColors();
    void RefreshMarkdown();
    void DoRefreshMarkdown();
    void SyncSelectionToMarkdown();
    void DoSyncSelectionToMarkdown();
    void OnMarkdownSelectionChanged();
    void OnEditorScrolled();
    void OnMarkdownScrolled();
    void EndScrollSync();
    void UpdatePreviewCaret();
    void EnsureToolbar();
    void RegisterShortcuts();
    bool OnShortcut(int cmd);
    void OnToolbarAction(int cmd);
    void ApplyInlineMarkup(const std::string& left, const std::string& right);
    void InsertLink();

    MarkdownView* _markdownView = nullptr;
    MarkdownToolbar* _toolbar   = nullptr;
    // The toolbar is a view-level layer, so it floats above every tab. Take it
    // down while this tab is in the background and restore it on return.
    bool          _toolbarSuspended = false;
    rect          _toolbarAnchor    = {};
    element*      _splitLayout  = nullptr;
    element*      _hdrag        = nullptr;
    // Markdown documents open in preview-only mode.
    int           _viewMode     = MarkdownSplit_PreviewOnly;
    std::wstring  _filePath;
    std::wstring  _title;
    // Global shortcut handles (Ctrl+B/I/Shift+X/E/L), released in the dtor.
    uint64_t      _shortcutBold   = 0;
    uint64_t      _shortcutItalic = 0;
    uint64_t      _shortcutStrike = 0;
    uint64_t      _shortcutCode   = 0;
    uint64_t      _shortcutLink   = 0;

    int64_t       _refreshTask = -1;
    int64_t       _scrollSyncTask = -1;
    bool          _syncingScroll = false;
    // Set while the preview drives a programmatic source selection: the
    // caret's auto-scroll must not feed back into the preview.
    bool          _suppressSourceScrollSync = false;
};

} // namespace editor_app
