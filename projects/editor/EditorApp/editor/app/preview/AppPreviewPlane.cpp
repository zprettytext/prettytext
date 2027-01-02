#include "stdafx.h"
#include "AppPreviewPlane.h"
#include "editor/global/AppImpl.h"
#include "editor/app/search/ViewSearchApp.h"
#include "editor/mvc/EditorApp.h"
#include "editor/mvc/EditorModel.h"
#include "editor/mvc/EditorView.h"

namespace editor_app {

namespace
{
// Used when the owner does not set the header height (see SetTitleBarHeight).
constexpr float kTitleHeight = 24.f;
constexpr float kCloseSize   = 16.f;

// Backdrop of the pane: the previewed app paints its own surface, the pane fills the rest
// so the card background never shows through the gaps of the layout.
color PaneBackColor()
{
    return rgba(35, 36, 37, 255);
}

std::wstring LeafNameOf(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

// File name inside the title bar; the close button takes the rest of the row.
class PreviewTitleText : public element
{
public:
    void SetText(std::string text) { _text = std::move(text); }
    int mouse_interact() const override { return mouse_none; }
    void draw(context const& ctx) override
    {
        rect rc = _region;
        rc.left += 2.f;
        rc.right -= 4.f;
        ctx.canvas.SetColor(rgba(190, 190, 190, 255));
        ctx.canvas.FillText(_text.c_str(), rc, align::middle | align::left | align::shorter);
    }

private:
    std::string _text;
};

// Close button: the preview is only dismissed by this button or by the owner (tab switch,
// a new preview). Clicking the list keeps it open.
class PreviewCloseButton : public element
{
public:
    explicit PreviewCloseButton(std::function<void()> onClick) : _onClick(std::move(onClick)) {}

    view_limits limits(context const&) const override
    {
        return { { kCloseSize, kCloseSize }, { kCloseSize, kCloseSize } };
    }
    int mouse_interact() const override { return mouse_click; }

    void draw(context const& ctx) override
    {
        if (_hover) {
            ctx.canvas.SetColor(rgba(90, 91, 92, 255));
            ctx.canvas.FillRoundRect(_region, 3.f);
        }
        const float m = 4.5f;
        ctx.canvas.SetColor(rgba(200, 200, 200, 255));
        ctx.canvas.SetLineWidth(1.2f);
        ctx.canvas.DrawLine({ _region.left + m, _region.top + m },
                            { _region.right - m, _region.bottom - m });
        ctx.canvas.DrawLine({ _region.right - m, _region.top + m },
                            { _region.left + m, _region.bottom - m });
    }

    bool click(context const& ctx, mouse_button btn) override
    {
        if (btn.down && btn.state == mouse_button::left) {
            // The owner defers the close: the pane cannot lose its app inside a click.
            if (_onClick) _onClick();
            return true;
        }
        return false;
    }

    bool cursor(context const& ctx, point p, cursor_tracking status, cursor_type& cursorType) override
    {
        const bool hover = (status != cursor_tracking::leaving);
        if (hover != _hover) {
            _hover = hover;
            ctx.view.refresh(*this);
        }
        return false;
    }

private:
    std::function<void()> _onClick;
    bool                  _hover = false;
};

}

// Header band of the pane: same height and colour as the list header next to it, so the
// two read as one row.
class PreviewTitleBar : public h_layout
{
public:
    explicit PreviewTitleBar(std::function<void()> onClose)
    {
        alignItems(YGAlignCenter);
        paddingLeft(8.f);
        paddingRight(4.f);
        _title = new PreviewTitleText;
        _title->flexGrow(1.f);
        _title->flexShrink(1.f);
        addChild(_title);
        addChild(new PreviewCloseButton(std::move(onClose)));
    }

    // The caller passes the display text: the file name, plus the modified marker.
    void SetTitle(const std::wstring& text) { _title->SetText(ZW_W2UTF(text)); }

    void draw(context const& ctx) override
    {
        ctx.canvas.SetColor(rgba(60, 61, 62, 255));
        ctx.canvas.FillRect(_region);
        ctx.canvas.SetColor(rgba(80, 81, 82, 255));
        ctx.canvas.SetLineWidth(0.6f);
        ctx.canvas.DrawLine(_region.bottom_left(), _region.bottom_right());
    }

private:
    PreviewTitleText* _title = nullptr;
};

AppPreviewPlane::AppPreviewPlane(view* view_)
    : _view(view_)
{
    // The pane is a member of the page layout: it owns its background and lets the page
    // lay it out like any other element.
    set_color(PaneBackColor());
    YGNodeStyleSetFlexShrink(node(), 1.0f);
}

AppPreviewPlane::~AppPreviewPlane()
{
    Hide();
}

bool AppPreviewPlane::Show(const EditorAppInitParas& paras,
                           element* focus_back)
{
    view* v = _view;
    if (nullptr == v) {
        return false;
    }
    // The title is set before Show() (the owner passes the real path: the resolved path
    // of an image preview is a viewer URL) and Hide() clears it, so keep it across the
    // replacement.
    const std::wstring title = _titleText;
    Hide();
    _titleText = title;

    // An html file is shown by the web app: the text editor would only display the markup,
    // and Chromium both renders the page and loads what it references. A Word document is
    // rendered by the doc viewer page in the same web app.
    EditorAppInitParas open = paras;
    EditorApp_MakeWebPageParas(open);
    EditorApp_MakeOfficeViewerParas(open);

    BaseApp* app = EditorApp_Create(v, open);
    if (nullptr == app) {
        LOG(WARNING) << "[Preview] cannot create an app for " << ZW_W2UTF(open._filePath);
        return false;
    }

    element* appView = app->GetEditorView();
    if (nullptr == appView) {
        LOG(ERROR) << "[Preview] app has no view: " << ZW_W2UTF(open._filePath);
        EditorApp_Delete(app->GetId());
        return false;
    }

    _app        = app;
    _focus_back = focus_back;
    _filePath   = paras._filePath;
    _app->SetSink(this);

    // The preview is a real editor: its edits are allowed and the title bar marks them.
    // It must not reload the file behind the user's back, though - the same file can be
    // open in a document tab.
    if (auto* editor = dynamic_cast<EditorApp*>(app)) {
        if (auto* editView = editor->GetEditView()) {
            editView->_viewAttri.UnSetStatus(EditorAppAttri_AutoReload);
            // An archive entry is previewed from a temporary copy: read-only, so nothing can
            // be written back into the archive.
            if (_readOnly) {
                editView->_viewAttri.SetStatus(EditorAppAttri_ReadOnly);
            } else {
                editView->_viewAttri.UnSetStatus(EditorAppAttri_ReadOnly);
            }
        }
    }

    // Title bar first (it lines up with the list header), the app fills the rest. The close
    // request goes through the owner, which restores the page layout after the pane is
    // gone; without an owner the pane closes itself.
    _titleBar = new PreviewTitleBar([this] {
        if (_on_close) {
            _on_close();
        } else {
            RequestClose();
        }
    });
    _titleShown.clear();
    _titleBar->height(_titleHeight > 4.f ? _titleHeight : kTitleHeight);
    YGNodeStyleSetFlexShrink(_titleBar->node(), 0.0f);
    addChild(_titleBar);

    _appView = appView;
    addChild(_appView);
    _appView->flexGrow(1.0f);
    _appView->flexShrink(1.0f);

    // The bar has its region after the owner lays the page out, so the title (with the
    // modified marker) is refreshed from UpdateTitleBar and on every status change.
    UpdateTitleBar();
    _app->OnViewReady();

    // Text editors (file + markdown) load the document through their command, exactly like
    // the tab host does, so a large file does not block the click that opened the preview.
    // The app may be gone when the task runs, hence the lookup by id.
    if (IsTextEditorApp(open._appType)) {
        InvokeParas loadParas;
        loadParas.paras.push_back(open);
        const int64_t appId = app->GetId();
        TaskManager::Singleton().PostUITask([appId, loadParas] {
            BaseApp* target = AppImpl::Singleton().FindApp(appId);
            if (nullptr != target) {
                target->Invoke(EditorAppCmd_LoadFile, loadParas);
            }
        });
    }

    return true;
}

void AppPreviewPlane::RequestClose(std::function<void()> onClosed)
{
    if (nullptr == _app) {
        if (onClosed) {
            onClosed();
        }
        return;
    }
    if (_closing) {
        return;   // already asking (e.g. a second request while the prompt is open)
    }
    _closing = true;

    // The request arrives from a click on the close button or from a key dispatch: the
    // check runs a modal dialog and the pane is torn down afterwards, so both are
    // deferred.
    auto appWeak = _app->GetWeakPtr();
    TaskManager::Singleton().PostUITask([this, appWeak, onClosed] {
        if (appWeak.WasInvalidated()) {
            return;
        }
        CloseChecked(onClosed);
    });
}

bool AppPreviewPlane::IsModified() const
{
    auto* editor = dynamic_cast<EditorApp*>(_app);
    if (nullptr == editor) {
        return false;
    }
    auto* model = editor->GetEditModel();
    return nullptr != model && model->IsModified();
}

void AppPreviewPlane::UpdateTitleBar()
{
    if (nullptr == _titleBar) {
        return;
    }

    std::wstring title;
    if (_readOnly) {
        // The file was extracted from an archive: it is a temporary copy, so the bar says why
        // the document cannot be edited. Kept in front of the name: the bar elides the tail.
        title += L"[" + ZW_UTF2W(PR_STR(PR_STR_COMMON_READ_ONLY)) + L"] ";
    }
    title += LeafNameOf(_titleText.empty() ? _filePath : _titleText);
    if (IsModified()) {
        title += L'*';
    }
    if (title == _titleShown) {
        return;
    }
    _titleShown = title;
    _titleBar->SetTitle(title);
    if (auto* v = get_view()) {
        v->refresh(_titleBar->get_region());
    }
}

void AppPreviewPlane::CloseChecked(std::function<void()> onClosed)
{
    if (nullptr == _app) {
        return;
    }
    auto appWeak = _app->GetWeakPtr();
    const int64_t appId = _app->GetId();
    // Same prompt as a document tab: Yes saves, No discards, Cancel keeps the pane open.
    EditorApp_CheckDelete(appId, [this, appWeak, onClosed](bool allow) {
        if (appWeak.WasInvalidated()) {
            return;
        }
        if (!allow) {
            _closing = false;   // cancelled: the pane stays open
            return;
        }
        // The message box pumps its own message loop: hide on a fresh task, so the app and
        // its view are not destroyed inside the dialog callback.
        TaskManager::Singleton().PostUITask([this, appWeak, onClosed] {
            if (appWeak.WasInvalidated()) {
                return;
            }
            Hide();
            if (onClosed) {
                onClosed();
            }
        });
    });
}

void AppPreviewPlane::ShowWebViewer(const std::wstring& path)
{
    if (nullptr == _app || path.empty()) {
        return;
    }
    // Show() hides the current app first, so keep what it will clear.
    element* focusBack = _focus_back;

    EditorAppInitParas web(EditorAppType_Setting);
    web._filePath  = path;
    web._isPreview = true;
    EditorApp_MakeWebViewerParas(web);
    if (!Show(web, focusBack)) {
        LOG(WARNING) << "[Preview] cannot fall back to the web viewer: " << ZW_W2UTF(path);
    }
}

void AppPreviewPlane::Hide()
{
    if (nullptr == _app && nullptr == _titleBar && nullptr == _appView) {
        return;
    }

    HideOwnerSearchPlane();
    ReleaseFocus();

    // Same order as PrettyTextContainer::CloseApp: delete the app first, then its view
    // subtree, so no app callback can reach a half-destroyed view.
    if (nullptr != _app) {
        const int64_t id = _app->GetId();
        _app = nullptr;
        EditorApp_Delete(id);
    }

    // Both are children of this pane and unlink themselves from it.
    delete _appView;
    _appView = nullptr;
    delete _titleBar;
    _titleBar = nullptr;
    _titleShown.clear();
    _closing = false;

    _filePath.clear();
    _titleText.clear();
    _focus_back = nullptr;
}

void AppPreviewPlane::HideOwnerSearchPlane()
{
    if (nullptr == _app) {
        return;
    }
    element* appView = _app->GetEditorView();
    if (nullptr == appView) {
        return;
    }
    auto* searchApp = dynamic_cast<ViewSearchApp*>(
        AppImpl::Singleton().GetAppMgr().GetSpecialEditApp(EditorAppType_ViewSearch));
    if (nullptr != searchApp) {
        searchApp->HideSearchPlane(appView->GetId());
    }
}

void AppPreviewPlane::ReleaseFocus()
{
    view* v = get_view();
    if (nullptr == v || nullptr == _app || nullptr == _focus_back || nullptr == _appView) {
        return;
    }

    element* focused = v->FindControl(v->get_context().focus_id);
    for (element* e = focused; nullptr != e; e = e->get_parent()) {
        if (e != _appView) {
            continue;
        }
        // The previous request may be higher than a click; from_code is the only one that
        // always passes view::set_focus's "a lower request cannot steal the focus" check.
        v->set_focus(_focus_back, element::focus_request::from_code);
        return;
    }
}

void AppPreviewPlane::OnEditorAppNotify(EditorAppNotifySinkCmd cmd,
                                        const InvokeParas& notifyParas)
{
    if (cmd == EditorAppNotifySinkCmd_FileModifyStatusChanged) {
        UpdateTitleBar();
    }
    else if (cmd == EditorAppNotifySinkCmd_FallbackToWebViewer) {
        // The native viewer could not render the file. Re-create the pane with the web
        // viewer, but never from inside this call: it comes from the app that is about
        // to be destroyed.
        const std::wstring path = notifyParas.wstrv;
        if (nullptr == _app || path.empty()) {
            return;
        }
        auto appWeak = _app->GetWeakPtr();
        TaskManager::Singleton().PostUITask([this, appWeak, path] {
            if (appWeak.WasInvalidated()) {
                return;
            }
            ShowWebViewer(path);
        });
    }
    else if (cmd == EditorAppNotifySinkCmd_CloseApp && _on_close) {
        _on_close();
    }
    // Nothing else concerns a preview: it never becomes the foreground tab, so the
    // container-side commands (status bar, bottom tabs, ...) do not apply.
}

} // namespace editor_app
