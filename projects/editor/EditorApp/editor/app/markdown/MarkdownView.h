#pragma once
#include "PrettyUtils/ui/markdown/MarkdownContext.h"

#include <functional>
#include <memory>

namespace editor_app {

class MarkdownApp;

// Native Direct2D/DirectWrite markdown render view, hosted by the elements
// framework. Owns a MarkdownContext (the Tinta-derived layout/draw state) and
// bridges the elements scroller_base scroll model to the context's
// pixel-based scroll offsets.
class MarkdownView : public scroller_base
{
  public:
    MarkdownView(view* v, MarkdownApp* app);
    ~MarkdownView();

    // Bind the borrowed device factories and build the DWrite text formats.
    // Idempotent; the host may call it early so the first layout does not have
    // to pay for it as well.
    void EnsureInitialized();

    // Parse + lay out UTF-8 markdown for the current region (resets scroll).
    bool SetMarkdown(const std::string& source, const std::string& path);

    // Incremental update from the model's text: re-parse + re-render without
    // resetting the scroll position.
    void UpdateMarkdown(const std::string& source);

    bool HasContent() const { return _ctx.root != nullptr; }

    // Source-editor selection sync: map a source byte range onto the rendered
    // text, highlight it, and scroll it into view.
    void SetSourceSelection(size_t sourceStart, size_t sourceEnd);
    void ClearSourceSelection();

    // Scroll sync with the source editor.
    void SetScrollChangedCallback(std::function<void()> fn) { _onScrollChanged = std::move(fn); }
    // Notified when the USER changes the selection inside the preview (not for
    // programmatic sets via SetSourceSelection).
    void SetSelectionChangedCallback(std::function<void()> fn) { _onSelectionChanged = std::move(fn); }
    float ScrollY() const { return _ctx.scrollY; }
    void ScrollToY(float y);
    float DocYForSource(size_t sourceOffset);
    size_t SourceOffsetAtTopY();

    // element / scroller_base overrides
    void OnIdle(int64_t idleCnt);
    void draw(context const& ctx) override;
    void discard_device_resources() override;
    point get_doc_range() override;
    view_limits limits(context const& ctx) const override;
    int mouse_interact() const override;
    std::any get_cmd(get_cmd_id cmd) const override;
    void set_region(const rect& val) override;
    bool click(context const& ctx, mouse_button btn) override;
    void drag(context const& ctx, mouse_button btn) override;
    bool key(context const& ctx, key_info k) override;
    bool text(context const& ctx, text_info info) override;
    // Puts the IME candidate window at the preview caret.
    bool get_ime_input_pos(context const& ctx, point& pos) override;
    bool cursor(context const& ctx, point p, cursor_tracking status,
                cursor_type& cursorType) override;

    MarkdownContext& Context() { return _ctx; }

    // Copy the preview's current selection to the clipboard as plain text.
    void copySelection();

  private:
    void relayout();
    void relayoutFull();
    void scheduleRelayout();
    void on_scroll(point p, bool h, bool v);
    void scheduleLayoutChunk();
    void showContextMenu(point pos);
    void setTheme(int index);
    void openLink(const std::string& url);
    void selectAll();
    void ScrollToDocOffset(size_t docOffset);
    void RefreshKeywordHighlight();
    void NotifySelectionChanged();

    view*         _view = nullptr;
    MarkdownApp*  _app = nullptr;
    MarkdownContext _ctx;
    std::string   _source;
    std::string   _path;
    bool          _initialized = false;
    bool          _initFailureLogged = false;
    int64_t       _relayoutTask = -1;
    // Chunked-layout continuation guard: keeps the pending UI task from
    // touching a destroyed view.
    std::shared_ptr<bool> _alive;
    bool          _layoutChunkQueued = false;
    bool          _detailsPress = false;  // press consumed by a <details> toggle
    bool          _keywordDirty = true;
    uint64_t      _caretBlinkTick = 0;
    std::function<void()> _onScrollChanged;
    std::function<void()> _onSelectionChanged;
};

} // namespace editor_app
