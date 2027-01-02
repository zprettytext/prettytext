#include "stdafx.h"
#include "MarkdownView.h"
#include "MarkdownApp.h"

#include <algorithm>
#include <filesystem>
#include "elements/lib/host/windows/D2DCanvas.h"
#include "elements/element/menu.hpp"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/webservice/AriaDowloadMgr.h"
#include "PrettyUtils/ui/markdown/MarkdownApi.h"
#include "PrettyUtils/ui/markdown/MarkdownDraw.h"
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"

namespace editor_app {

namespace {
    // Must match layoutInlineContent's line height (render_inline.cpp), so
    // line-based scrolling and the scrollbar agree with the rendered lines.
    float markdownLineHeight(const MarkdownContext& ctx) {
        if (ctx.textFormat) {
            return ctx.textFormat->GetFontSize() * 1.7f;
        }
        return 24.0f;
    }
}

MarkdownView::MarkdownView(view* v, MarkdownApp* app)
    : _view(v), _app(app), _alive(std::make_shared<bool>(true))
{
    // Scroller -> authoritative pixel scroll (see on_scroll / draw).
    set_on_scroll([this](point p, bool h, bool v) { on_scroll(p, h, v); });

    // A remote image finished downloading: reflow so it replaces the
    // placeholder. Invoked on the UI thread by the kernel.
    _ctx.onContentChanged = [this]() { scheduleRelayout(); };

    // Remote images: AriaDowloadMgr downloads to a temp file; its completion
    // callback runs on the UI thread. The kernel decodes synchronously inside
    // onDone, after which the temp file is deleted.
    _ctx.downloadImage = [](const std::string& url,
                            std::function<void(bool, const std::wstring&)> onDone) {
        wchar_t tempDir[MAX_PATH] = {};
        if (!GetTempPathW(MAX_PATH, tempDir)) {
            onDone(false, L"");
            return;
        }
        static unsigned long long seq = 0;
        std::hash<std::string> hasher;
        std::wstring path = std::wstring(tempDir) + L"tinta_mdimg_" +
            std::to_wstring(static_cast<unsigned long long>(hasher(url))) + L"_" +
            std::to_wstring(++seq) + L".bin";
        std::string requestId;
        AriaDowloadMgr::getInstance().URLDownloadFile(
            url, path, {}, requestId,
            [onDone, path](const std::string&, const PrettyUtil::HttpResponse& res) {
                onDone(res.errorCode == PrettyUtil::ErrorCode::OK, path);
                DeleteFileW(path.c_str());
            },
            [](const std::string&, int, int) {});
    };
}

MarkdownView::~MarkdownView()
{
    // Invalidate any queued chunk task before this object goes away.
    if (_alive) {
        *_alive = false;
    }
    if (_relayoutTask >= 0) {
        TaskManager::Singleton().CancelDelayTask(_relayoutTask);
        _relayoutTask = -1;
    }
    if (_initialized) {
        MarkdownShutdown(_ctx);
        _initialized = false;
    }
}

void MarkdownView::EnsureInitialized()
{
    if (_initialized) return;

    auto& dd = DirectDeviceFactory::SingleInstance();
    // Only latch once the borrowed factories were actually available: a
    // too-early call (e.g. from Create, before the device exists) must be
    // retried rather than silently leaving the context uninitialized.
    _initialized = MarkdownInitContext(_ctx,
                                       dd.GetD2dFactory().Get(),
                                       dd.GetDWriteFactory().Get(),
                                       dd.GetWICImagingFactory().Get());
}

void MarkdownView::relayout()
{
    if (_region.is_empty() || !_ctx.root) return;
    // Layout only: the parsed tree is unchanged on resize.
    MarkdownRelayout(_ctx, (int)_region.width(), (int)_region.height());
    _keywordDirty = true;
    scheduleLayoutChunk();
}

void MarkdownView::relayoutFull()
{
    if (_region.is_empty() || !_ctx.root) return;
    // Complete the layout now: the final content height is needed immediately
    // so the scrollbar does not jump as chunks fill in (a <details> toggle).
    MarkdownRelayoutFull(_ctx, (int)_region.width(), (int)_region.height());
}

void MarkdownView::on_scroll(point p, bool h, bool v)
{
    // The scroller moved (wheel / scrollbar drag): mirror it into the
    // authoritative pixel scroll.
    float maxX = (std::max)(0.0f, _ctx.contentWidth - (float)_region.width());
    float maxY = (std::max)(0.0f, _ctx.contentHeight - (float)_region.height());
    if (h && maxX > 0.0f) {
        _ctx.scrollX = (float)p.x * maxX;
    }
    if (v && maxY > 0.0f) {
        _ctx.scrollY = (float)p.y * maxY;
    }
    if (v && _onScrollChanged) {
        _onScrollChanged();
    }
}

void MarkdownView::ScrollToY(float y)
{
    if (_region.is_empty()) {
        return;
    }
    const float maxY = (std::max)(0.0f, _ctx.contentHeight - (float)_region.height());
    y = (std::max)(0.0f, (std::min)(y, maxY));
    if (std::abs(y - _ctx.scrollY) < 0.5f) {
        return;
    }
    _ctx.scrollY = y;
    valign(maxY > 0.0f ? (double)(y / maxY) : 0.0);
    if (_view) {
        _view->refresh(_region);
    }
}

float MarkdownView::DocYForSource(size_t sourceOffset)
{
    size_t docStart = 0, docEnd = 0;
    if (!MarkdownDocRangeForSource(_ctx, sourceOffset, sourceOffset, docStart, docEnd)) {
        return 0.0f;
    }
    return MarkdownDocOffsetY(_ctx, docStart);
}

size_t MarkdownView::SourceOffsetAtTopY()
{
    return MarkdownSourceOffsetAtY(_ctx, _ctx.scrollY);
}

void MarkdownView::scheduleLayoutChunk()
{
    // Pump the remaining (off-screen) blocks in ~8ms slices, yielding to the
    // UI message loop between slices so the app stays responsive.
    if (_layoutChunkQueued || _ctx.layoutComplete) {
        return;
    }
    _layoutChunkQueued = true;
    std::weak_ptr<bool> weakAlive = _alive;
    TaskManager::Singleton().PostUITask([this, weakAlive]() {
        auto alive = weakAlive.lock();
        if (!alive || !*alive) {
            return;
        }
        _layoutChunkQueued = false;
        bool done = MarkdownLayoutContinue(_ctx, 8000);
        if (_view) {
            _view->refresh(_region);   // scrollbar grows as layout fills in
        }
        if (!done) {
            scheduleLayoutChunk();      // yield back, then next slice
        }
    });
}

void MarkdownView::scheduleRelayout()
{
    // Coalesce resize reflows: set_region fires many times per second while
    // dragging; re-layout once after the drag settles.
    _relayoutTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _relayoutTask, 200, [this]() {
            _relayoutTask = -1;
            relayout();
            if (_view) {
                _view->refresh(_region);
            }
        });
}

bool MarkdownView::SetMarkdown(const std::string& source, const std::string& path)
{
    EnsureInitialized();
    _source = source;
    _path = path;

    // A document swap invalidates the old document's offsets: drop the
    // selection, the keyword highlight and the mirrored caret before the new
    // text is laid out.
    MarkdownClearSelection(_ctx);
    MarkdownSetCaret(_ctx, SIZE_MAX);
    MarkdownUpdateKeywordHighlight(_ctx, 0, 0);

    // Reset scroll to the top for a fresh document.
    halign(0.0);
    valign(0.0);
    _ctx.scrollX = 0.0f;
    _ctx.scrollY = 0.0f;

    // Parse + lay out now only if the region is already known; otherwise the
    // first set_region parses and lays out (see set_region).
    if (!_region.is_empty()) {
        MarkdownSetSource(_ctx, _source, _path,
                          (int)_region.width(), (int)_region.height());
        _keywordDirty = true;
        scheduleLayoutChunk();
        // See set_region: a completed layout means scheduleLayoutChunk posts
        // nothing, which would leave the first paint waiting for an unrelated
        // event.
        if (_view) {
            _view->refresh(_region);
        }
    }
    return _ctx.root != nullptr;
}

void MarkdownView::UpdateMarkdown(const std::string& source)
{
    // Reload / repeated LoadFile often hand back the text that is already
    // rendered; skip the full re-parse in that case.
    if (_ctx.root && source == _source) {
        return;
    }
    _source = source;
    if (!_initialized || _region.is_empty() || !_ctx.root) {
        return;
    }
    MarkdownUpdateSource(_ctx, _source);
    _keywordDirty = true;
    if (_view) {
        _view->refresh(_region);
    }
}

void MarkdownView::SetSourceSelection(size_t sourceStart, size_t sourceEnd)
{
    if (!_initialized || !_ctx.root) {
        return;
    }
    size_t docStart = 0, docEnd = 0;
    if (!MarkdownDocRangeForSource(_ctx, sourceStart, sourceEnd, docStart, docEnd) ||
        docStart >= docEnd) {
        ClearSourceSelection();
        return;
    }
    _ctx.selecting     = false;
    _ctx.selectionMode = MarkdownContext::SelectionMode::Normal;
    _ctx.selAnchor     = docStart;
    _ctx.selFocus      = docEnd;
    _ctx.hasSelection  = true;
    _keywordDirty      = true;
    ScrollToDocOffset(docStart);
    if (_view) {
        _view->refresh(_region);
    }
}

void MarkdownView::ClearSourceSelection()
{
    if (!_ctx.hasSelection) {
        return;
    }
    _ctx.hasSelection = false;
    _ctx.selAnchor = _ctx.selFocus = 0;
    _keywordDirty = true;
    if (_view) {
        _view->refresh(_region);
    }
}

void MarkdownView::ScrollToDocOffset(size_t docOffset)
{
    if (_region.is_empty()) {
        return;
    }
    const float y     = MarkdownDocOffsetY(_ctx, docOffset);
    const float viewH = (float)_region.height();
    if (y >= _ctx.scrollY && y <= _ctx.scrollY + viewH) {
        return;   // already visible
    }
    const float maxY = (std::max)(0.0f, _ctx.contentHeight - viewH);
    _ctx.scrollY = (std::max)(0.0f, (std::min)(y - viewH * 0.3f, maxY));
    valign(maxY > 0.0f ? (double)(_ctx.scrollY / maxY) : 0.0);
}

point MarkdownView::get_doc_range()
{
    return { _ctx.contentWidth, _ctx.contentHeight };
}

view_limits MarkdownView::limits(context const& /*ctx*/) const
{
    return full_limits;
}

int MarkdownView::mouse_interact() const
{
    return mouse_click | mouse_focus;
}

std::any MarkdownView::get_cmd(get_cmd_id cmd) const
{
    if (get_cmd_id::get_lineheight == cmd) {
        return markdownLineHeight(_ctx);
    }
    if (get_cmd_id::get_vscroll_lines == cmd) {
        float lh = markdownLineHeight(_ctx);
        return int(lh > 0.0f ? (int)(_ctx.contentHeight / lh) : 0);
    }
    if (get_cmd_id::scrolllines == cmd) {
        return 3U;
    }
    if (get_cmd_id::get_colwidth == cmd) {
        return 8.0f;
    }
    if (get_cmd_id::title == cmd && _app) {
        return _app->GetTitle();
    }
    if (get_cmd_id::file_path == cmd && _app) {
        return _app->GetFilePath();
    }
    if (get_cmd_id::app_id == cmd && _app) {
        return _app->GetId();
    }
    return element::get_cmd(cmd);
}

void MarkdownView::set_region(const rect& val)
{
    bool changed = _region != val;
    element::set_region(val);
    if (!changed || !_initialized || _source.empty()) {
        return;
    }

    if (!_ctx.root) {
        // First known region: parse + lay out the first screen now so the
        // document appears without a delay on open; chunk the rest.
        MarkdownSetSource(_ctx, _source, _path,
                          (int)val.width(), (int)val.height());
        _keywordDirty = true;
        scheduleLayoutChunk();
        // scheduleLayoutChunk bails out when the layout is already complete
        // (small documents), so it must not be the only repaint trigger.
        if (_view) {
            _view->refresh(_region);
        }
    } else {
        // Resize: debounce the reflow so dragging stays smooth.
        scheduleRelayout();
    }
}

bool MarkdownView::click(context const& ctx, mouse_button btn)
{
    if (scroller_base::click(ctx, btn)) {
        return true;
    }
    if (btn.state == mouse_button::right) {
        if (btn.down) {
            showContextMenu(btn.pos);
        }
        return true;
    }
    if (btn.state != mouse_button::left) {
        return false;
    }

    float docX = (float)btn.pos.x - (float)_region.left + _ctx.scrollX;
    float docY = (float)btn.pos.y - (float)_region.top + _ctx.scrollY;

    if (btn.down) {
        // <details> summary row: toggle expand/collapse, do not select.
        float oldTop = 0.0f;
        void* handle = MarkdownToggleDetailsAtPoint(_ctx, docX, docY, &oldTop);
        if (handle) {
            _detailsPress = true;   // swallow the matching mouse-up
            // The kernel already re-laid out JUST the toggled block (O(log n)
            // index update; the following blocks keep their relative geometry
            // and only shift via the height index). Anchor the scroll so the
            // summary keeps its screen Y.
            float oldScrollY = _ctx.scrollY;
            float newTop = MarkdownDetailsTop(_ctx, handle);
            if (newTop >= 0.0f) {
                float newMaxY = (std::max)(
                    0.0f, _ctx.contentHeight - (float)_region.height());
                float newScrollY = oldScrollY + (newTop - oldTop);
                newScrollY = (std::max)(0.0f, (std::min)(newScrollY, newMaxY));
                _ctx.scrollY = newScrollY;
                valign(newMaxY > 0.0f ? (double)(newScrollY / newMaxY) : 0.0);
            }
            if (_view) {
                _view->refresh(_region);
            }
            return true;
        }

        // Link: open it instead of starting a selection.
        std::string linkUrl = MarkdownLinkAtPoint(_ctx, docX, docY);
        if (!linkUrl.empty()) {
            openLink(linkUrl);
            return true;
        }

        size_t off = MarkdownOffsetAtPoint(_ctx, docX, docY);

        if (btn.num_clicks >= 2) {
            size_t ws = 0, we = 0;
            MarkdownWordRange(_ctx, off, ws, we);
            if (we > ws) {
                _ctx.selectionMode = MarkdownContext::SelectionMode::Word;
                _ctx.selAnchorRangeStart = ws;
                _ctx.selAnchorRangeEnd = we;
                _ctx.selAnchor = ws;
                _ctx.selFocus = we;
                _ctx.selecting = true;
                _ctx.hasSelection = true;
            }
        } else {
            _ctx.selectionMode = MarkdownContext::SelectionMode::Normal;
            _ctx.selecting = true;
            _ctx.selAnchor = _ctx.selFocus = off;
            _ctx.hasSelection = false;
        }
        _keywordDirty = true;
        NotifySelectionChanged();
        ctx.view.refresh(_region);
        return true;
    }

    // A press consumed by a <details> toggle: swallow its release.
    if (_detailsPress) {
        _detailsPress = false;
        return true;
    }

    // Release: keep the selection alive (highlight persists after mouse up).
    if (!_ctx.selecting) {
        return true;   // press did not start a selection
    }
    _ctx.selecting = false;
    if (_ctx.selectionMode == MarkdownContext::SelectionMode::Word ||
        _ctx.selectionMode == MarkdownContext::SelectionMode::Line) {
        // Word/line ranges were fixed during press/drag.
        _ctx.hasSelection = (_ctx.selAnchor != _ctx.selFocus);
    } else {
        // Normal selection: finalize the focus at the release point.
        size_t off = MarkdownOffsetAtPoint(_ctx, docX, docY);
        _ctx.selFocus = off;
        _ctx.hasSelection = (_ctx.selAnchor != _ctx.selFocus);
    }
    _keywordDirty = true;
    NotifySelectionChanged();
    ctx.view.refresh(_region);
    return true;
}

void MarkdownView::drag(context const& ctx, mouse_button btn)
{
    if (_tracking != none) {
        scroller_base::drag(ctx, btn);
        return;
    }
    if (!_ctx.selecting) {
        return;
    }

    float docX = (float)btn.pos.x - (float)_region.left + _ctx.scrollX;
    float docY = (float)btn.pos.y - (float)_region.top + _ctx.scrollY;
    size_t off = MarkdownOffsetAtPoint(_ctx, docX, docY);

    if (_ctx.selectionMode == MarkdownContext::SelectionMode::Word) {
        // Extend by whole words, but in the direction the cursor moved, so
        // dragging back toward the double-clicked word shrinks the selection
        // instead of only ever growing it.
        size_t ws = 0, we = 0;
        MarkdownWordRange(_ctx, off, ws, we);
        if (we <= _ctx.selAnchorRangeStart) {          // cursor left of the word
            _ctx.selAnchor = ws;
            _ctx.selFocus  = _ctx.selAnchorRangeEnd;
        } else if (ws >= _ctx.selAnchorRangeEnd) {     // cursor right of the word
            _ctx.selAnchor = _ctx.selAnchorRangeStart;
            _ctx.selFocus  = we;
        } else {                                       // inside the word
            _ctx.selAnchor = _ctx.selAnchorRangeStart;
            _ctx.selFocus  = _ctx.selAnchorRangeEnd;
        }
        _ctx.hasSelection = (_ctx.selAnchor != _ctx.selFocus);
    } else {
        _ctx.selFocus = off;
        _ctx.hasSelection = (_ctx.selAnchor != _ctx.selFocus);
    }
    _keywordDirty = true;
    NotifySelectionChanged();
    ctx.view.refresh(_region);
}

bool MarkdownView::cursor(context const& ctx, point p, cursor_tracking status,
                          cursor_type& cursorType)
{
    if (scroller_base::cursor(ctx, p, status, cursorType)) {
        return false;
    }
    if (_region.includes(p)) {
        // Arrow by default; a hand over clickable elements (a <details>
        // disclosure button or a link).
        float docX = (float)p.x - (float)_region.left + _ctx.scrollX;
        float docY = (float)p.y - (float)_region.top + _ctx.scrollY;
        cursorType = MarkdownInteractiveAtPoint(_ctx, docX, docY)
                         ? cursor_type::hand
                         : cursor_type::arrow;
    }
    return false;
}

void MarkdownView::openLink(const std::string& url)
{
    if (url.empty()) return;

    // In-document link (`#anchor`): scroll to the heading, don't open anything.
    if (url[0] == '#') {
        float targetY = MarkdownAnchorY(_ctx, url.substr(1));
        if (targetY >= 0.0f) {
            float maxY =
                (std::max)(0.0f, _ctx.contentHeight - (float)_region.height());
            float newScrollY =
                (std::max)(0.0f, (std::min)(targetY, maxY));
            _ctx.scrollY = newScrollY;
            valign(maxY > 0.0f ? (double)(newScrollY / maxY) : 0.0);
            if (_view) {
                _view->refresh(_region);
            }
        }
        return;
    }

    // External URL: hand it to the shell (default browser / mail client).
    const bool external = url.find("://") != std::string::npos ||
                          url.rfind("mailto:", 0) == 0;
    if (external) {
        std::wstring wide = ZW_UTF2W(url);
        const HINSTANCE result = ::ShellExecuteW(
            nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            LOG(WARNING) << "MarkdownView: cannot open link: " << url;
        }
        return;
    }

    // Local file reference: resolve it against the current document so that
    // relative links work, then ask the app to open it in the editor.
    std::string path = url;
    const bool absolute =
        (!path.empty() && (path[0] == '/' || path[0] == '\\')) ||
        (path.size() > 1 && path[1] == ':');
    if (!absolute && !_path.empty()) {
        std::filesystem::path base = std::filesystem::u8path(_path);
        // u8string() is std::u8string in C++20; keep the UTF-8 bytes.
        const std::u8string resolved =
            (base.parent_path() / std::filesystem::u8path(url))
                .lexically_normal()
                .u8string();
        path.assign(reinterpret_cast<const char*>(resolved.data()),
                    resolved.size());
    }
    if (_view) {
        view* v = _view;
        _view->PostTask([v, path]() {
            event_para ep(EditorAppNotify_OpenFile, 0, -1);
            ep.text = path;
            v->notify(ep);
        });
    }
}

bool MarkdownView::key(context const& ctx, key_info k)
{
    if ((k.action == key_action::press || k.action == key_action::repeat) &&
        (k.modifiers & mod_control)) {
        if (k.key == key_code::c) { copySelection(); return true; }
        if (k.key == key_code::a) { selectAll();    return true; }
    }
    if (scroller_base::key(ctx, k)) {
        return true;
    }
    // Editing keys (arrows, Backspace/Delete, Enter, Tab, ...) run on the
    // source editor's pipeline, which owns insert, undo grouping and line
    // splitting. The text itself still lives in the shared EditorModel.
    return _app ? _app->ForwardPreviewKey(ctx, k) : false;
}

bool MarkdownView::text(context const& ctx, text_info info)
{
    // Typed characters (and committed IME results) go to the same pipeline.
    return _app ? _app->ForwardPreviewText(ctx, info) : false;
}

void MarkdownView::OnIdle(int64_t idleCnt)
{
    (void)idleCnt;
    // Background tabs (and a suspended preview pane) keep their layout for
    // free; blinking there would only invalidate a region nobody paints.
    if (_ctx.caretDocOffset == SIZE_MAX || !isVisible()) {
        return;   // no caret to blink
    }
    // Same cadence as the source editor's caret (Caret::OnIdle).
    if (GetTickCount64() - _caretBlinkTick > 500) {
        _caretBlinkTick   = GetTickCount64();
        _ctx.caretVisible = !_ctx.caretVisible;
        // The caret does not move when it blinks, so repaint only its strip.
        // An off-screen caret needs no repaint at all.
        float l = 0, t = 0, r = 0, b = 0;
        const size_t end = (std::min)(_ctx.caretDocOffset + 1, _ctx.docText.size());
        if (_view && _ctx.caretDocOffset < end &&
            MarkdownDocRangeRect(_ctx, _ctx.caretDocOffset, end, l, t, r, b)) {
            const rect caretRc = {
                (float)_region.left + l - _ctx.scrollX - 2.f,
                (float)_region.top + t - _ctx.scrollY - 2.f,
                (float)_region.left + r - _ctx.scrollX + 2.f,
                (float)_region.top + b - _ctx.scrollY + 2.f};
            const rect dirty = caretRc.intersect(_region);
            if (!dirty.is_empty()) {
                _view->refresh(dirty);
            }
        }
    }
}

bool MarkdownView::get_ime_input_pos(context const& ctx, point& pos)
{
    (void)ctx;
    if (_ctx.caretDocOffset == SIZE_MAX || _ctx.docText.empty()) {
        return false;
    }
    float l = 0, t = 0, r = 0, b = 0;
    const size_t end = (std::min)(_ctx.caretDocOffset + 1, _ctx.docText.size());
    if (!MarkdownDocRangeRect(_ctx, _ctx.caretDocOffset, end, l, t, r, b)) {
        return false;
    }
    // Same convention as EditorView::DocToScreenPos (view coordinates): the
    // host offsets it to the window.
    pos.x = (float)_region.left + l - _ctx.scrollX;
    pos.y = (float)_region.top + t - _ctx.scrollY;
    return true;
}

void MarkdownView::showContextMenu(point pos)
{
    basic_menu* menu = new basic_menu(_view, EditorAppNotify_ViewContextMenu);
    menu->owner_id(GetId());
    menu->set_text_menu(true);

    // Command ids for menu_item_click below.
    enum { CMD_COPY = 1, CMD_SELECT_ALL = 2, CMD_THEME = 3, CMD_VIEW = 4 };
    const int themeBase = 1000;
    const int viewBase  = 100;

    auto* copyItem = menu->add_simple_menu_item(CMD_COPY, PR_STR(PR_STR_CMD_COPY));
    if (copyItem) {
        copyItem->enabled(_ctx.hasSelection);
    }
    menu->add_simple_menu_item(CMD_SELECT_ALL, PR_STR(PR_STR_CMD_SELECT_ALL));
    menu->add_spacer();

    // Theme submenu: one entry per theme, the active one checked.
    auto* themeItem = menu->add_simple_menu_item(CMD_THEME, PR_STR(PR_STR_MD_THEME));
    if (themeItem) {
        const int count = MarkdownThemeCount();
        const int current = MarkdownThemeIndex(_ctx);
        auto* themeMenu =
            new basic_menu(_view, 0, menu_position::bottom_right, false);
        themeMenu->parent_id(themeItem->GetId());
        themeMenu->menu_width(240.f);
        for (int i = 0; i < count; i++) {
            auto* item = themeMenu->add_simple_menu_item(themeBase + i,
                                                         MarkdownThemeName(i));
            if (item && i == current) item->checked(true);
        }
        themeItem->child_menu(themeMenu);
        themeMenu->menu_item_click([this](const event_para& p) {
            setTheme((int)p.lp - 1000);
        });
    }

    // View submenu: split-layout mode (both / source only / preview only).
    auto* viewItem = menu->add_simple_menu_item(CMD_VIEW, PR_STR(PR_STR_MD_VIEW));
    if (viewItem) {
        const int cur = _app ? _app->GetMarkdownViewMode() : MarkdownSplit_Split;
        auto* viewMenu = new basic_menu(_view, 0, menu_position::bottom_right, false);
        viewMenu->parent_id(viewItem->GetId());
        viewMenu->menu_width(160.f);

        auto* itSplit = viewMenu->add_simple_menu_item(viewBase + 0, PR_STR(PR_STR_MD_SPLIT));
        if (itSplit && cur == MarkdownSplit_Split) itSplit->checked(true);
        auto* itSource = viewMenu->add_simple_menu_item(
            viewBase + 1, PR_STR(PR_STR_MD_SOURCE_ONLY));
        if (itSource && cur == MarkdownSplit_SourceOnly) itSource->checked(true);
        auto* itPreview = viewMenu->add_simple_menu_item(
            viewBase + 2, PR_STR(PR_STR_MD_PREVIEW_ONLY));
        if (itPreview && cur == MarkdownSplit_PreviewOnly) itPreview->checked(true);

        viewItem->child_menu(viewMenu);
        viewMenu->menu_item_click([this](const event_para& p) {
            if (_app) _app->SetMarkdownViewMode((int)p.lp - 100);
        });
    }

    basic_menu::show_menu(*_view, menu, pos, 200.f);

    menu->menu_item_click([this](const event_para& p) {
        switch (p.lp) {
        case CMD_COPY:       copySelection(); break;
        case CMD_SELECT_ALL: selectAll();     break;
        default: break;
        }
    });
}

void MarkdownView::setTheme(int index)
{
    const int count = MarkdownThemeCount();
    if (index < 0 || index >= count) return;
    if (index == MarkdownThemeIndex(_ctx)) return;

    MarkdownSetThemeIndex(_ctx, index);
    // The theme drives fonts and all colors, so re-lay-out synchronously.
    relayoutFull();
    if (_view) {
        _view->refresh(_region);
    }
}

void MarkdownView::copySelection()
{
    if (!_ctx.hasSelection) {
        return;
    }
    size_t a = std::min(_ctx.selAnchor, _ctx.selFocus);
    size_t b = std::max(_ctx.selAnchor, _ctx.selFocus);
    std::string text = MarkdownSelectionText(_ctx, a, b);
    if (text.empty()) {
        return;
    }
    std::wstring wide = ZW_UTF2W(text);

    HWND hwnd = _view ? _view->GetHostWindow() : nullptr;
    if (!OpenClipboard(hwnd)) {
        LOG(WARNING) << "MarkdownView: OpenClipboard failed: " << GetLastError();
        return;
    }
    EmptyClipboard();
    size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (nullptr == h) {
        LOG(WARNING) << "MarkdownView: GlobalAlloc failed: " << GetLastError();
        CloseClipboard();
        return;
    }
    void* ptr = GlobalLock(h);
    if (nullptr == ptr) {
        LOG(WARNING) << "MarkdownView: GlobalLock failed: " << GetLastError();
        GlobalFree(h);
        CloseClipboard();
        return;
    }
    memcpy(ptr, wide.c_str(), bytes);
    GlobalUnlock(h);
    if (!SetClipboardData(CF_UNICODETEXT, h)) {
        LOG(WARNING) << "MarkdownView: SetClipboardData failed: " << GetLastError();
        GlobalFree(h);
    }
    CloseClipboard();
}

void MarkdownView::selectAll()
{
    if (_ctx.docText.empty()) {
        return;
    }
    _ctx.selecting = false;
    _ctx.selectionMode = MarkdownContext::SelectionMode::Normal;
    _ctx.selAnchor = 0;
    _ctx.selFocus = _ctx.docText.size();
    _ctx.hasSelection = true;
    if (_view) {
        _view->refresh(_region);
    }
}

void MarkdownView::draw(context const& ctx)
{
    if (!_initialized) {
        EnsureInitialized();
        if (!_initialized && !_initFailureLogged) {
            _initFailureLogged = true;
            LOG(ERROR) << "MarkdownView: markdown device/factories unavailable; the "
                          "preview stays blank";
        }
    }

    // Save the canvas state so ClipRect takes effect (D2DCanvas::ClipRect
    // needs an active save state) and is popped when this draw returns.
    auto st = ctx.canvas.new_state();
    ctx.canvas.ClipRect(_region);

    // Background.
    const auto& bg = _ctx.theme.background;
    ctx.canvas.SetColor(color{bg.r, bg.g, bg.b, bg.a});
    ctx.canvas.FillRect(_region);

    auto* native = ctx.canvas.GetNativeCanvas();
    if (!native) {
        scroller_base::draw(ctx);
        return;
    }
    auto* rt = native->GetRenderTarget();
    if (!rt) {
        scroller_base::draw(ctx);
        return;
    }

    // Authoritative pixel scroll: clamp it and mirror it back to the
    // scroller. Keeping scrollY stable across content-height changes (resize,
    // <details> toggle, chunked layout) avoids vertical jitter.
    float maxX = (std::max)(0.0f, _ctx.contentWidth - (float)_region.width());
    float maxY = (std::max)(0.0f, _ctx.contentHeight - (float)_region.height());
    _ctx.scrollX = (std::max)(0.0f, (std::min)(_ctx.scrollX, maxX));
    _ctx.scrollY = (std::max)(0.0f, (std::min)(_ctx.scrollY, maxY));
    halign(maxX > 0.0f ? (double)(_ctx.scrollX / maxX) : 0.0);
    valign(maxY > 0.0f ? (double)(_ctx.scrollY / maxY) : 0.0);

    if (_keywordDirty) {
        _keywordDirty = false;
        RefreshKeywordHighlight();
    }

    MarkdownDraw(_ctx, rt,
                 (float)_region.left, (float)_region.top,
                 (float)_region.width(), (float)_region.height());

    scroller_base::draw(ctx);
}

void MarkdownView::discard_device_resources()
{
    // Brushes and bitmap uploads are device bound. Decoded pixels are dropped
    // after the first upload, so clear the cache and re-layout to reload images
    // against the new device.
    if (_ctx.brush) {
        _ctx.brush->Release();
        _ctx.brush = nullptr;
    }
    _ctx.brushTarget = nullptr;
    _ctx.renderTarget = nullptr;
    _ctx.deviceContext = nullptr;
    _ctx.releaseImageCache();
    for (auto& b : _ctx.blocks) {
        for (auto& bmp : b.bitmaps) {
            bmp.bitmap.Reset();
        }
    }
    _ctx.layoutBitmaps.clear();
    if (_ctx.root) {
        scheduleRelayout();
    }
}

void MarkdownView::NotifySelectionChanged()
{
    if (_onSelectionChanged) {
        _onSelectionChanged();
    }
}

void MarkdownView::RefreshKeywordHighlight()
{
    if (!_initialized || !_ctx.root) {
        MarkdownUpdateKeywordHighlight(_ctx, 0, 0);
        return;
    }
    if (_ctx.hasSelection && _ctx.selAnchor != _ctx.selFocus) {
        const size_t a = std::min(_ctx.selAnchor, _ctx.selFocus);
        const size_t b = std::max(_ctx.selAnchor, _ctx.selFocus);
        MarkdownUpdateKeywordHighlight(_ctx, a, b);
    } else {
        MarkdownUpdateKeywordHighlight(_ctx, 0, 0);
    }
}

} // namespace editor_app
