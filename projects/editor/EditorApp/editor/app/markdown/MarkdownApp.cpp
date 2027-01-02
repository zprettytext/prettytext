#include "stdafx.h"
#include "MarkdownApp.h"
#include "MarkdownToolbar.h"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/ui/markdown/MarkdownApi.h"

namespace editor_app {

namespace {
    std::wstring fileNameFromPath(const std::wstring& path) {
        auto pos = path.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return path;
        return path.substr(pos + 1);
    }

    // Split the split view's width in half once the container has been
    // measured. Returns false while the width is still unknown.
    bool applyEqualSplit(view* v, element* split, element* hdrag) {
        if (!v || !split || !hdrag) {
            return false;
        }
        const float w = (float)split->get_region().width();
        if (w <= 0.0f) {
            return false;
        }
        hdrag->width(w * 0.5f);
        v->layout(split, false);
        return true;
    }
}

MarkdownApp::MarkdownApp(view* view_) : EditorApp(view_)
{
    _markdownView = new MarkdownView(view_, this);
    RegisterShortcuts();
}

void MarkdownApp::RegisterShortcuts()
{
    // Registered globally (dispatched before the focus chain, so both panes
    // work), but only the foreground markdown tab consumes the key.
    auto& mgr = shortcut_mgr::instance();
    _shortcutBold   = mgr.Register("ctrl+b",       [this]() { return OnShortcut(MarkdownToolbarCmd_Bold); });
    _shortcutItalic = mgr.Register("ctrl+i",       [this]() { return OnShortcut(MarkdownToolbarCmd_Italic); });
    _shortcutStrike = mgr.Register("ctrl+shift+x", [this]() { return OnShortcut(MarkdownToolbarCmd_Strike); });
    _shortcutCode   = mgr.Register("ctrl+e",       [this]() { return OnShortcut(MarkdownToolbarCmd_Code); });
    _shortcutLink   = mgr.Register("ctrl+l",       [this]() { return OnShortcut(MarkdownToolbarCmd_Link); });
}

bool MarkdownApp::OnShortcut(int cmd)
{
    // Several markdown tabs can exist; only the foreground one takes the key,
    // otherwise every open markdown tab would edit itself.
    if (!AppImpl::Singleton().GetAppMgr().IsForegroundApp(this)) {
        return false;
    }
    OnToolbarAction(cmd);
    return true;
}

MarkdownApp::~MarkdownApp()
{
    if (_refreshTask >= 0) {
        TaskManager::Singleton().CancelDelayTask(_refreshTask);
        _refreshTask = -1;
    }
    if (_scrollSyncTask >= 0) {
        TaskManager::Singleton().CancelDelayTask(_scrollSyncTask);
        _scrollSyncTask = -1;
    }

    auto& mgr = shortcut_mgr::instance();
    for (uint64_t h : {_shortcutBold, _shortcutItalic, _shortcutStrike,
                       _shortcutCode, _shortcutLink}) {
        if (h) {
            mgr.Unregister(h);
        }
    }

    if (_toolbar) {
        _toolbar->Hide();
        delete _toolbar;
        _toolbar = nullptr;
    }
}

bool MarkdownApp::Create(const EditorAppInitParas& paras)
{
    // Build the DWrite text formats up front: it is a one-time cost either way,
    // and doing it here keeps it off the first layout's critical path.
    if (_markdownView) {
        _markdownView->EnsureInitialized();
    }

    EditorApp::Create(paras);

    // Match the preview's selection (background + selected text) to the
    // source editor's selection attribute.
    ApplyMarkdownColors();

    _filePath = paras._filePath;
    _title = fileNameFromPath(_filePath);
    if (_title.empty()) {
        _title = L"Markdown";
    }

    BuildSplitView();

    _editorModel->SetTextChangedCallback([this]() { RefreshMarkdown(); });
    _editView->GetSelection().SetSelectionChangedCallback(
        [this]() { SyncSelectionToMarkdown(); });
    _editView->SetScrollChangedCallback([this]() { OnEditorScrolled(); });
    _markdownView->SetScrollChangedCallback([this]() { OnMarkdownScrolled(); });
    _markdownView->SetSelectionChangedCallback([this]() { OnMarkdownSelectionChanged(); });

    // Render immediately on open: the 150ms debounce in RefreshMarkdown only
    // exists to coalesce rapid edit bursts, and there is nothing to coalesce
    // here. (The layout itself still happens once the view's region is known.)
    DoRefreshMarkdown();
    return true;
}

void MarkdownApp::ApplyMarkdownColors()
{
    if (!_editView || !_markdownView) {
        return;
    }
    const auto selBack  = _editView->_theme->Get(pretty_theme::ColorId::EditorSelectionBack);
    const auto selFront = _editView->_theme->Get(pretty_theme::ColorId::EditorSelectionFront);
    MarkdownSetSelectionColor(_markdownView->Context(),
        pretty_theme::ColorR(selBack) / 255.0f, pretty_theme::ColorG(selBack) / 255.0f,
        pretty_theme::ColorB(selBack) / 255.0f, 1.0f);
    MarkdownSetSelectionTextColor(_markdownView->Context(),
        pretty_theme::ColorR(selFront) / 255.0f, pretty_theme::ColorG(selFront) / 255.0f,
        pretty_theme::ColorB(selFront) / 255.0f, 1.0f);

    // Keyword-occurrence highlight uses the editor's highlight color, so it
    // stays distinct from the selection color.
    const auto hiBack = _editView->_theme->Get(pretty_theme::ColorId::EditorHighlightBack);
    MarkdownSetKeywordColor(_markdownView->Context(),
        pretty_theme::ColorR(hiBack) / 255.0f, pretty_theme::ColorG(hiBack) / 255.0f,
        pretty_theme::ColorB(hiBack) / 255.0f, 1.0f);

    // The mirrored caret uses the selection BACKGROUND colour: themes pick it
    // to contrast with the document background, whereas crFront is the colour
    // drawn *on* the selection and is invisible on its own.
    MarkdownSetCaretColor(_markdownView->Context(),
        pretty_theme::ColorR(selBack) / 255.0f, pretty_theme::ColorG(selBack) / 255.0f,
        pretty_theme::ColorB(selBack) / 255.0f, 1.0f);
}

void MarkdownApp::OnFileReloaded(const EditorAppInitParas& paras)
{
    // Reload keeps the existing app type / split view. Refresh only what can
    // change: theme-derived colors and the cached path/title, then re-render
    // the preview (the reload path does not go through Invoke(LoadFile), which
    // is what normally refreshes it).
    EditorApp::OnFileReloaded(paras);
    ApplyMarkdownColors();

    _filePath = paras._filePath;
    _title = fileNameFromPath(_filePath);
    if (_title.empty()) {
        _title = L"Markdown";
    }

    DoRefreshMarkdown();
}

void MarkdownApp::BuildSplitView()
{
    // Idempotent: rebuilding would re-parent _editView (via hdrag_right) and
    // _markdownView, which are already owned by the existing split, tripping
    // Yoga's "child already has a parent" assertion. Create() builds it once;
    // OnFileReloaded() deliberately does not touch it.
    if (_splitLayout != nullptr) {
        return;
    }

    auto split = new h_layout;
   
    auto hdrag = hdrag_right(_editView);
    hdrag->set_cmd(set_cmd_id::min_size, 240.f);
    hdrag->set_cmd(set_cmd_id::max_size, 60.f);
    YGNodeStyleSetFlexShrink(hdrag->node(), 1.0f);
    hdrag->width(420.f);
    split->addChild(hdrag);
    split->addChild(_markdownView);
    YGNodeStyleSetFlexShrink(_markdownView->node(), 1.0f);
    _splitLayout = split;
    _hdrag       = hdrag;
}

void MarkdownApp::EnsureToolbar()
{
    if (_toolbar || !_view) {
        return;
    }
    _toolbar = new MarkdownToolbar(_view);
    // Clamp the bar to the preview pane so it never spills onto the source.
    _toolbar->boundsProvider([this]() {
        return _markdownView ? _markdownView->get_region() : rect{};
    });
    _toolbar->AddButton(MarkdownToolbarCmd_Copy,   PR_STR(PR_STR_MD_COPY),
                        MarkdownToolbar::kTextButtonWidth);
    _toolbar->AddButton(MarkdownToolbarCmd_Bold,   "B");
    _toolbar->AddButton(MarkdownToolbarCmd_Italic, "I");
    _toolbar->AddButton(MarkdownToolbarCmd_Strike, "S");
    _toolbar->AddButton(MarkdownToolbarCmd_Code,   "<>");
    _toolbar->AddButton(MarkdownToolbarCmd_Link,   "L");
    _toolbar->action([this](int cmd) { OnToolbarAction(cmd); });
}

void MarkdownApp::OnToolbarAction(int cmd)
{
    switch (cmd) {
    case MarkdownToolbarCmd_Copy:
        if (_markdownView) {
            _markdownView->copySelection();
        }
        break;
    case MarkdownToolbarCmd_Bold:   ApplyInlineMarkup("**", "**");    break;
    case MarkdownToolbarCmd_Italic: ApplyInlineMarkup("*", "*");      break;
    case MarkdownToolbarCmd_Strike: ApplyInlineMarkup("~~", "~~");    break;
    case MarkdownToolbarCmd_Code:   ApplyInlineMarkup("`", "`");      break;
    case MarkdownToolbarCmd_Link:   InsertLink();                      break;
    default: break;
    }
}

void MarkdownApp::InsertLink()
{
    if (!_view || !_editorModel || !_editorModel->IsValid() || !_editView) {
        return;
    }

    // Offer the selected text as the target when it already looks like a URL.
    std::string prefill;
    {
        ZwPoint start(0, 0), end(0, 0);
        PrettyBuffer sel;
        if (_editView->GetSelection().GetSelectRegion(start, end) &&
            _editView->GetSelection().GetSelectText(sel)) {
            const std::string text((char*)sel.CharData(), sel.Size());
            if (text.rfind("http", 0) == 0) {
                prefill = text;
            }
        }
    }

    // The dialog is modal (a model composition_layer), so the source selection
    // is still the one the user made when the callback runs.
    auto dialog = new basic_dialog(_view);
    dialog->dialog_item_click([this](int64_t btn_id, std::string& text) {
        if (btn_id == common_control_ok && !text.empty()) {
            ApplyInlineMarkup("[", "](" + text + ")");
        }
    });
    basic_dialog::show_dialog(dialog,
        {button_ok | button_cancel | button_edit, PR_STR(PR_STR_MD_INSERT_LINK), PR_STR(PR_STR_MD_URL_LABEL),
         {prefill, "https://"}});
}

bool MarkdownApp::ForwardPreviewText(context const& ctx, text_info info)
{
    return _editView ? _editView->text(ctx, info) : false;
}

bool MarkdownApp::ForwardPreviewKey(context const& ctx, key_info k)
{
    return _editView ? _editView->key(ctx, k) : false;
}

void MarkdownApp::ApplyInlineMarkup(const std::string& left, const std::string& right)
{
    if (!_editorModel || !_editorModel->IsValid() || !_editView) {
        return;
    }
    // Replacing the source selection scrolls the source to it; keep that from
    // yanking the preview (and from dismissing the toolbar) the user is
    // working in. The preview still re-maps the selection on the re-render.
    _suppressSourceScrollSync = true;
    _editView->GetSelection().SurroundSelectRegion(left, right);
    _suppressSourceScrollSync = false;
}

element* MarkdownApp::GetEditorView()
{
    return _splitLayout ? _splitLayout : EditorApp::GetEditorView();
}

element* MarkdownApp::GetTabView()
{
    // The tab describes the document, so use the source editor: the split
    // layout is an h_layout and does not answer the title command.
    return EditorApp::GetEditorView();
}

void MarkdownApp::CollectFocusableViews(std::vector<element*>& views)
{
    if (nullptr != _markdownView)
    {
        views.push_back(_markdownView);
    }
    EditorApp::CollectFocusableViews(views);
}

void MarkdownApp::SetMarkdownViewMode(int mode)
{
    if (!_splitLayout || !_hdrag || !_markdownView) {
        return;
    }
    if (mode < MarkdownSplit_Split || mode > MarkdownSplit_PreviewOnly) {
        return;
    }
    _viewMode = mode;

    const bool showSource  = (mode != MarkdownSplit_PreviewOnly);
    const bool showPreview = (mode != MarkdownSplit_SourceOnly);

    _hdrag->set_visible(showSource);
    _markdownView->set_visible(showPreview);

    // The toolbar only applies to the preview pane.
    if (!showPreview && _toolbar) {
        _toolbar->Hide();
    }

    // Reserve space on the opposite side only in split mode; when only the
    // source is shown the drag box may take the full width (its own clamp
    // otherwise caps it at parent - max_size).
    _hdrag->set_cmd(set_cmd_id::max_size, (showSource && showPreview) ? 60.f : 0.f);

    const float w = _splitLayout->get_region().width();
    if (showSource && w > 0.0f) {
        _hdrag->width(showPreview ? (w * 0.5f) : w);
    }

    if (_view) {
        _view->layout(_splitLayout, true);
        if (showSource) {
            _view->set_focus(_editView, element::focus_request::from_click);
        } else if (showPreview) {
            _view->set_focus(_markdownView, element::focus_request::from_click);
        }
    }
}

void MarkdownApp::OnViewReady()
{
    EditorApp::OnViewReady();

    if (_view && _splitLayout && _hdrag) {
        if (_viewMode == MarkdownSplit_Split) {
            // Equal initial widths: split the available width in half. Do it right
            // now when the container is already measured -- otherwise the preview
            // renders once at the placeholder width and then reflows (200ms
            // debounce). Only defer when the width is still unknown.
            if (!applyEqualSplit(_view, _splitLayout, _hdrag)) {
                _view->PostTask([this]() {
                    applyEqualSplit(_view, _splitLayout, _hdrag);
                });
            }
        } else {
            // Re-apply the single-pane mode now that the width is known.
            SetMarkdownViewMode(_viewMode);
        }
    }

    // The split root is not itself focusable; put the caret where the user can
    // type immediately -- the preview edits in place, so it takes the focus in
    // preview-only mode.
    if (_view) {
        element* focus = (_viewMode == MarkdownSplit_PreviewOnly && _markdownView)
                             ? static_cast<element*>(_markdownView)
                             : _editView;
        if (nullptr != focus) {
            _view->set_focus(focus, element::focus_request::from_click);
        }
    }
}

intptr_t MarkdownApp::Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas)
{
    intptr_t ret = EditorApp::Invoke(cmd, notifyParas);
    if (cmd == EditorAppCmd_LoadFile) {
        // A user-initiated (re)load: render it straight away rather than behind
        // the edit-coalescing delay.
        DoRefreshMarkdown();
    } else if (cmd == EditorAppCmd_SwitchForeground) {
        // The toolbar lives on the view, not on the tab, so it would keep
        // floating over whichever document is in front. Take it down when this
        // tab goes to the background and bring it back when it returns.
        if (0 == notifyParas.iv) {
            if (_toolbar && _toolbar->IsShown()) {
                _toolbarSuspended = true;
                _toolbar->Hide();
            }
        } else if (_toolbarSuspended && _toolbar) {
            _toolbarSuspended = false;
            _toolbar->ShowAt(_toolbarAnchor);
        }
    }
    return ret;
}

void MarkdownApp::RefreshMarkdown()
{
    // Each refresh re-parses and re-lays out the whole document, so the
    // coalescing window trades latency against that cost. Scale it with the
    // document: small files echo within a frame (the preview follows the caret
    // as you type), large ones keep a wide window so typing does not re-render
    // a big document on every key.
    const int64_t bytes = _editorModel ? _editorModel->GetFileSize() : 0;
    int delay = 16;
    if (bytes >= 200 * 1024)      delay = 200;
    else if (bytes >= 20 * 1024)  delay = 60;

    _refreshTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _refreshTask, delay, [this]() {
            _refreshTask = -1;
            DoRefreshMarkdown();
        });
}

void MarkdownApp::OnIdle(int64_t idleCnt)
{
    EditorApp::OnIdle(idleCnt);   // source caret blink, etc.
    if (_markdownView) {
        _markdownView->OnIdle(idleCnt);
    }
}

void MarkdownApp::OnThemeChanged()
{
    EditorApp::OnThemeChanged();
    // The preview keys its selection/keyword/caret colors off the editor theme.
    ApplyMarkdownColors();
}

void MarkdownApp::DoRefreshMarkdown()
{
    if (!_markdownView || !_editorModel->IsValid()) {
        return;
    }

    PrettyBuffer buffer;
    _editorModel->GetTextBuffer(buffer);
    std::string source((char*)buffer.CharData(), buffer.Size());

    std::wstring path = _editorModel->GetFilePath();
    if (path != _filePath) {
        _filePath = path;
        _title = fileNameFromPath(_filePath);
        if (_title.empty()) {
            _title = L"Markdown";
        }
    }

    if (_markdownView->HasContent()) {
        _markdownView->UpdateMarkdown(source);
    } else {
        _markdownView->SetMarkdown(source, ZW_W2UTF(_filePath));
    }

    // Re-apply the current source selection against the freshly laid-out text.
    DoSyncSelectionToMarkdown();
}

void MarkdownApp::SyncSelectionToMarkdown()
{
    // Synchronous: the source -> preview direction used to be coalesced behind
    // a 30ms timer, which made it lag the (immediate) preview -> source
    // direction. The mapping is the same work the preview -> source direction
    // already does per drag step, and SetSourceSelection does not fire the
    // preview scroll callback, so there is no feedback to guard against.
    DoSyncSelectionToMarkdown();
}

void MarkdownApp::DoSyncSelectionToMarkdown()
{
    if (!_markdownView || !_markdownView->HasContent()) {
        return;
    }
    // Column (block) selections are stored as document pixels and have no
    // meaningful preview counterpart.
    if (_editView->GetSelection().IsColummnMode()) {
        _markdownView->ClearSourceSelection();
        UpdatePreviewCaret();
        return;
    }
    ZwPoint start(0, 0), end(0, 0);
    if (!_editView->GetSelection().GetSelectRegion(start, end)) {
        _markdownView->ClearSourceSelection();
        UpdatePreviewCaret();
        return;
    }
    int srcStart = _editorModel->GetByteOffset(start);
    int srcEnd   = _editorModel->GetByteOffset(end);
    if (srcStart < 0 || srcEnd < 0) {
        _markdownView->ClearSourceSelection();
        UpdatePreviewCaret();
        return;
    }
    _markdownView->SetSourceSelection((size_t)srcStart, (size_t)srcEnd);
    UpdatePreviewCaret();
}

void MarkdownApp::UpdatePreviewCaret()
{
    if (!_markdownView || !_editorModel || !_editView) {
        return;
    }
    MarkdownContext& ctx = _markdownView->Context();

    // A real selection already has its highlight; hide the caret then.
    ZwPoint start(0, 0), end(0, 0);
    const bool hasRegion = _editView->GetSelection().GetSelectRegion(start, end) &&
                           !(start.x == end.x && start.y == end.y);
    if (hasRegion) {
        MarkdownSetCaret(ctx, SIZE_MAX);
        return;
    }

    // Collapsed: mirror the source caret so the preview shows where typing
    // will land (the preview-only mode has no source pane to show it).
    const int src = _editorModel->GetByteOffset(_editView->GetCaret()._ptLineCol);
    size_t docStart = 0, docEnd = 0;
    if (src < 0 ||
        !MarkdownDocRangeForSource(ctx, (size_t)src, (size_t)src, docStart, docEnd)) {
        MarkdownSetCaret(ctx, SIZE_MAX);
        return;
    }
    MarkdownSetCaret(ctx, docStart);
}

void MarkdownApp::OnMarkdownSelectionChanged()
{
    if (!_markdownView || !_editorModel->IsValid()) {
        return;
    }
    MarkdownContext& ctx = _markdownView->Context();
    if (!ctx.hasSelection || ctx.selAnchor == ctx.selFocus) {
        // Empty preview selection: dismiss the toolbar.
        if (_toolbar) {
            _toolbar->Hide();
        }
        // The preview keeps focus and forwards input to the source pipeline,
        // so a press changes nothing here. Only a finished click acts (the
        // press that starts a new drag also reports an empty selection, and
        // clearing then would flash the source); it places the source caret
        // and clears the source selection, which is what the preview's
        // in-place caret and the markup shortcuts read. Equal points leave
        // SetSelRegion with just the cancel, and notify=false keeps this from
        // re-entering the sync.
        if (!ctx.selecting) {
            _editorModel->SetSelectRegion(ZwPoint(0, 0), ZwPoint(0, 0), false, false);

            const size_t src = MarkdownSourceOffsetForDoc(ctx, ctx.selFocus);
            ZwPoint caret(0, 0);
            if (src != SIZE_MAX &&
                _editorModel->GetLineColByByteOffset((int)src, caret)) {
                _editorModel->SetCaretPos(caret, false);
            }
            UpdatePreviewCaret();
        }
        return;
    }
    const size_t docA = std::min(ctx.selAnchor, ctx.selFocus);
    const size_t docB = std::max(ctx.selAnchor, ctx.selFocus);

    size_t srcA = 0, srcB = 0;
    if (!MarkdownSourceRangeForDoc(ctx, docA, docB, srcA, srcB)) {
        return;
    }
    ZwPoint start(0, 0), end(0, 0);
    if (!_editorModel->GetLineColByByteOffset((int)srcA, start) ||
        !_editorModel->GetLineColByByteOffset((int)srcB, end)) {
        return;
    }

    // notify=false: this programmatic set must NOT re-enter the source ->
    // preview sync, which would otherwise overwrite the preview selection the
    // user is dragging (a timing-based guard cannot cover a whole drag).
    //
    // Setting the selection also scrolls the SOURCE to the caret, and that
    // scroll is synchronous all the way into OnEditorScrolled. Suppress the
    // scroll sync for its duration so the preview the user is selecting in
    // stays put (the source still scrolls into view as intended).
    _suppressSourceScrollSync = true;
    _editorModel->SetSelectRegion(start, end, false, false);
    _suppressSourceScrollSync = false;

    // Bring up the editing toolbar once per selection, anchored on the FIRST
    // line of the selection (converted from document to view coordinates).
    // After the user drags the bar, ShowAt keeps the user's position.
    if (_view && _viewMode != MarkdownSplit_SourceOnly) {
        EnsureToolbar();
        if (_toolbar && !_toolbar->IsShown()) {
            float l = 0, t = 0, r = 0, b = 0;
            if (MarkdownDocRangeRect(ctx, docA, docB, l, t, r, b)) {
                const rect mr = _markdownView->get_region();
                const rect anchor = {(float)mr.left + l - ctx.scrollX,
                                     (float)mr.top + t - ctx.scrollY,
                                     (float)mr.left + r - ctx.scrollX,
                                     (float)mr.top + b - ctx.scrollY};
                _toolbarAnchor = anchor;
                _toolbar->ShowAt(anchor);
            }
        }
    }
}

void MarkdownApp::OnEditorScrolled()
{
    if (_suppressSourceScrollSync || _syncingScroll ||
        !_markdownView || !_markdownView->HasContent()) {
        return;
    }
    // Scrolling invalidates the toolbar's selection anchor.
    if (_toolbar && _toolbar->IsShown()) {
        _toolbar->Hide();
    }
    _syncingScroll = true;
    int line    = _editView->get_v_scroll_line();
    int byteOff = _editorModel->GetLineByteOffset(line);
    if (byteOff >= 0) {
        _markdownView->ScrollToY(_markdownView->DocYForSource((size_t)byteOff));
    }
    EndScrollSync();
}

void MarkdownApp::OnMarkdownScrolled()
{
    if (_syncingScroll || !_markdownView || !_markdownView->HasContent()) {
        return;
    }
    // Scrolling invalidates the toolbar's selection anchor.
    if (_toolbar && _toolbar->IsShown()) {
        _toolbar->Hide();
    }
    _syncingScroll = true;
    size_t srcOff = _markdownView->SourceOffsetAtTopY();
    if (srcOff != SIZE_MAX) {
        int line = _editorModel->GetLineByByteOffset((int)srcOff);
        if (line >= 0) {
            _editView->SetVScrollLine(line);
        }
    }
    EndScrollSync();
}

void MarkdownApp::EndScrollSync()
{
    _scrollSyncTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _scrollSyncTask, 40, [this]() {
            _scrollSyncTask = -1;
            _syncingScroll = false;
        });
}

std::wstring MarkdownApp::GetTitle() const
{
    return _title;
}

std::wstring MarkdownApp::GetFilePath() const
{
    return _filePath;
}

} // namespace editor_app
