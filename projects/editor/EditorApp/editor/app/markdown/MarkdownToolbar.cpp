#include "stdafx.h"
#include "MarkdownToolbar.h"

#include <algorithm>

namespace editor_app {

namespace {
    // Clamp a toolbar top-left so the whole bar stays inside the view.
    point clampTopLeft(point topLeft, const rect& bar, const rect& viewRc)
    {
        const double maxX = std::max(viewRc.left, viewRc.right - bar.width());
        const double maxY = std::max(viewRc.top, viewRc.bottom - bar.height());
        topLeft.x = (float)std::clamp((double)topLeft.x, viewRc.left, maxX);
        topLeft.y = (float)std::clamp((double)topLeft.y, viewRc.top, maxY);
        return topLeft;
    }
}

MarkdownToolbar::MarkdownToolbar(view* view_) : composition_layer(view_, true, false)
{
    // Non-modal (is_model = false): clicks outside the bar fall through to the
    // editor below.
    _layout = new h_layout;
    corner_radius(6.f);
    background(rgba(56, 58, 62, 255));
    paddingLeft(kPadding);
    paddingRight(kPadding);
    paddingTop(kPadding);
    paddingBottom(kPadding);
    addChild(_layout);

    _layout->addChild(new ToolbarGrip(this));
}

MarkdownToolbar::~MarkdownToolbar() {}

void MarkdownToolbar::AddButton(int cmd, std::string label, float width)
{
    _layout->addChild(new ToolbarButton(this, cmd, std::move(label), width));
    _buttonsWidth += width;
}

float MarkdownToolbar::barWidth() const
{
    return kPadding * 2.f + kGripWidth + _buttonsWidth;
}

float MarkdownToolbar::barHeight() const
{
    return kPadding * 2.f + kBarHeight;
}

rect MarkdownToolbar::clampBounds() const
{
    if (_boundsProvider) {
        const rect b = _boundsProvider();
        if (!b.is_empty()) {
            return b;
        }
    }
    return _view ? _view->get_region() : rect{};
}

void MarkdownToolbar::ShowAt(const rect& anchor)
{
    if (nullptr == _view) {
        return;
    }

    if (!_shown) {
        _view->push_layer(this);
        _shown = true;
    }

    const rect viewRc = clampBounds();
    const rect bar    = {0.0, 0.0, barWidth(), barHeight()};

    if (!_userMoved) {
        // Centered over the anchor, just above it; flip below when there is no
        // room above (e.g. the selection sits at the top of the viewport).
        float x = (float)((anchor.left + anchor.right) * 0.5) - (float)bar.width() * 0.5f;
        float y = (float)anchor.top - (float)bar.height() - kGap;
        if (y < viewRc.top) {
            y = (float)anchor.bottom + kGap;
        }
        _pos = {x, y};
    }

    _pos = clampTopLeft(_pos, bar, viewRc);

    const rect rc = {_pos.x, _pos.y, _pos.x + bar.width(), _pos.y + bar.height()};
    set_offset(_pos);
    _view->layout(this, nullptr, rc);
    set_cursor(cursor_type::arrow);
}

void MarkdownToolbar::Hide()
{
    if (!_shown || nullptr == _view) {
        return;
    }
    _view->remove(this);
    _shown = false;
}

void MarkdownToolbar::MoveTo(const point& topLeft, context const& ctx)
{
    _userMoved = true;

    const rect bar = get_region();
    _pos = clampTopLeft(topLeft, bar, clampBounds());

    const rect rc = {_pos.x, _pos.y, _pos.x + bar.width(), _pos.y + bar.height()};
    set_offset(_pos);
    ctx.view.layout(this, nullptr, rc);
}

int MarkdownToolbar::mouse_interact() const
{
    return mouse_click;
}

// --------------------------------------------------------------------------
// Grip
// --------------------------------------------------------------------------

bool ToolbarGrip::click(context const& ctx, mouse_button btn)
{
    if (btn.state == mouse_button::left && btn.down) {
        _startMouse = btn.pos;
        _startPos   = _bar->get_region().top_left();
        return true;
    }
    return false;
}

void ToolbarGrip::drag(context const& ctx, mouse_button btn)
{
    if (btn.state != mouse_button::left) {
        return;
    }
    point delta = {btn.pos.x - _startMouse.x, btn.pos.y - _startMouse.y};
    _bar->MoveTo(_startPos.move(delta.x, delta.y), ctx);
}

void ToolbarGrip::draw(context const& ctx)
{
    const float cx = (float)_region.left + (float)_region.width() * 0.5f;
    const float cy = (float)_region.top + (float)_region.height() * 0.5f;

    ctx.canvas.SetColor(rgba(150, 150, 150, 255));
    for (int i = -1; i <= 1; ++i) {
        const float y = cy + i * 5.f;
        ctx.canvas.FillRect({cx - 1.f, y - 1.f, cx + 1.f, y + 1.f});
    }
}

// --------------------------------------------------------------------------
// Button
// --------------------------------------------------------------------------

bool ToolbarButton::click(context const& ctx, mouse_button btn)
{
    if (btn.state == mouse_button::left && btn.down) {
        _bar->InvokeAction(_cmd);
        return true;
    }
    return false;
}

bool ToolbarButton::cursor(context const& ctx, point p, cursor_tracking status,
                           cursor_type& cursorType)
{
    // view::cursor refreshes the hit element, so just flip the hover state.
    _hilite = (status != cursor_tracking::leaving);
    return false;
}

void ToolbarButton::draw(context const& ctx)
{
    if (_hilite) {
        ctx.canvas.SetColor(rgba(80, 82, 86, 255));
        ctx.canvas.FillRoundRect(_region.inset(2.0, 2.0), 4.f);
    }
    ctx.canvas.SetColor(rgba(214, 214, 214, 255));
    ctx.canvas.FillText(_label.c_str(), _region, align::center | align::middle);
}

} // namespace editor_app
