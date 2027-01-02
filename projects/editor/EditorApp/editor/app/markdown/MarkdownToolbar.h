#pragma once
#include <elements/element/composition_layer.h>
#include <elements/element/tile.hpp>

#include <functional>
#include <string>

namespace editor_app {

// Commands emitted by the toolbar buttons.
enum MarkdownToolbarCmd {
    MarkdownToolbarCmd_None = 0,
    MarkdownToolbarCmd_Copy,
    MarkdownToolbarCmd_Bold,
    MarkdownToolbarCmd_Italic,
    MarkdownToolbarCmd_Strike,
    MarkdownToolbarCmd_Code,
    MarkdownToolbarCmd_Link,
};

class MarkdownToolbar;

// Floating markdown-editing toolbar. A NON-modal composition_layer, the same
// mechanism menus and AppsPlane use: view::hit_test only lets it consume
// clicks inside its own region, so it never blocks the editor underneath.
// The whole bar is moved by its grip; once the user has moved it, later
// ShowAt() calls keep the user's position instead of re-anchoring.
class MarkdownToolbar : public composition_layer
{
  public:
    static constexpr float kGripWidth  = 18.f;
    static constexpr float kButtonSize = 30.f;
    static constexpr float kBarHeight  = 32.f;
    static constexpr float kPadding    = 6.f;
    static constexpr float kGap        = 8.f;   // gap from the anchor
    // Width for buttons whose label is a word rather than a single glyph.
    static constexpr float kTextButtonWidth = 48.f;

    using action_function = std::function<void(int cmd)>;

    MarkdownToolbar(view* view_);
    ~MarkdownToolbar();

    void AddButton(int cmd, std::string label, float width = kButtonSize);

    // Show relative to `anchor` (a rect in view coordinates, e.g. the
    // selection's first line): the bar is centered over the anchor and placed
    // just above it, flipping below when there is no room. Once the user has
    // dragged the bar, the anchor is ignored so a user-chosen position is not
    // fought over by new selections.
    void ShowAt(const rect& anchor);
    void Hide();
    bool IsShown() const { return _shown; }

    float barWidth() const;
    float barHeight() const;

    // Bounds the bar is clamped into. The host supplies the preview pane's
    // region so the bar never spills onto the source pane; without it the
    // whole view is used.
    void boundsProvider(std::function<rect()> fn) { _boundsProvider = std::move(fn); }

    // Called by the grip while dragging.
    void MoveTo(const point& topLeft, context const& ctx);

    void action(action_function fn) { _action = std::move(fn); }
    void InvokeAction(int cmd) { if (_action) _action(cmd); }

    int  mouse_interact() const override;

  private:
    rect clampBounds() const;

    h_layout* _layout = nullptr;
    std::function<rect()> _boundsProvider;
    action_function _action;
    float _buttonsWidth = 0.f;
    point _pos = {};
    bool  _shown = false;
    bool  _userMoved = false;
};

// Drag grip: moves the whole toolbar (same technique as dialog_title_bar).
class ToolbarGrip : public element
{
  public:
    explicit ToolbarGrip(MarkdownToolbar* bar) : _bar(bar) {}

    int  mouse_interact() const override { return mouse_click | mouse_no_impact_focus; }
    bool click(context const& ctx, mouse_button btn) override;
    void drag(context const& ctx, mouse_button btn) override;
    void draw(context const& ctx) override;

    view_limits limits(context const& ctx) const override
    {
        return {{MarkdownToolbar::kGripWidth, MarkdownToolbar::kBarHeight},
                {MarkdownToolbar::kGripWidth, MarkdownToolbar::kBarHeight}};
    }

  private:
    MarkdownToolbar* _bar = nullptr;
    point _startMouse = {};
    point _startPos = {};
};

// Fixed-size toolbar button: invokes the toolbar action on a left click.
class ToolbarButton : public element
{
  public:
    ToolbarButton(MarkdownToolbar* bar, int cmd, std::string label, float width)
        : _bar(bar), _cmd(cmd), _label(std::move(label)), _width(width) {}

    int  mouse_interact() const override { return mouse_click | mouse_no_impact_focus; }
    bool click(context const& ctx, mouse_button btn) override;
    bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType) override;
    void draw(context const& ctx) override;

    view_limits limits(context const& ctx) const override
    {
        return {{_width, MarkdownToolbar::kBarHeight},
                {_width, MarkdownToolbar::kBarHeight}};
    }

  private:
    MarkdownToolbar* _bar = nullptr;
    int         _cmd = 0;
    std::string _label;
    float       _width = MarkdownToolbar::kButtonSize;
    bool        _hilite = false;
};

} // namespace editor_app
