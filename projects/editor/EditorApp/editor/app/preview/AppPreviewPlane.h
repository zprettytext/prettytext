#pragma once
// ---------------------------------------------------------------------------
// AppPreviewPlane - hosts a real app view in the Explorer page.
//
// The app is created exactly like a document tab creates it (text editor,
// markdown, image/web viewer), but its view is laid out inside the page, right
// of the list, instead of in a card or a floating layer. The tab strip, the
// foreground app and the status bar stay untouched, so e.g. the Explorer keeps
// its selection while a file is previewed and the list stays usable next to it.
// ---------------------------------------------------------------------------
#include <elements/element/element.hpp>
#include <elements/element/tile.hpp>
#include "editor/global/EditorAppDefine.h"

namespace editor_app {

class PreviewTitleBar;

class AppPreviewPlane : public cycfi::elements::v_layout,
                        public BaseAppSink
{
public:
    explicit AppPreviewPlane(cycfi::elements::view* view_);
    ~AppPreviewPlane() override;

    // Installed by the owner: the title bar's close button (or a close request from the
    // app itself) asks for the pane to be closed. The owner defers the actual Hide(), the
    // pane must not be torn down inside a click dispatch.
    void SetOnCloseRequest(std::function<void()> fn) { _on_close = std::move(fn); }

    // Height of the title bar. The owner sets it to the list header height so the bar
    // lines up with that band; a value <= 0 keeps the default.
    void SetTitleBarHeight(float height) { _titleHeight = height; }
    // Text shown in the title bar (the owner passes the real path: the resolved path of an
    // image preview is the viewer URL). Empty shows the previewed path's file name.
    void SetTitle(std::wstring title) { _titleText = std::move(title); }
    // Text editors are opened read-only. Used for a file that was extracted from an archive:
    // it is a temporary copy that must never be edited (and never saved back).
    void SetReadOnly(bool readOnly) { _readOnly = readOnly; }

    // Creates an app for `paras` (resolve its type first, see
    // EditorApp_ResolveFileOpenParas) and shows it under the title bar. The owner puts the
    // pane in the page layout and hides the list columns the preview replaces. focus_back
    // receives the focus when the pane closes. Returns false when no app could be shown.
    bool Show(const EditorAppInitParas& paras, cycfi::elements::element* focus_back);
    // Deletes the app and its view. The pane stays in the tree (hidden by the owner).
    void Hide();
    // Closes the pane the way its title bar's close button does: modified edits are
    // offered for saving first. Deferred, so it is safe to call from a click or key
    // dispatch; onClosed runs only when the pane was actually closed (not on cancel).
    void RequestClose(std::function<void()> onClosed = nullptr);
    // True while the previewed document holds unsaved edits.
    bool IsModified() const;
    bool IsOpen() const { return nullptr != _app; }
    const std::wstring& FilePath() const { return _filePath; }

    // BaseAppSink
    void OnEditorAppNotify(EditorAppNotifySinkCmd cmd, const InvokeParas& notifyParas) override;

private:
    // Runs EditorApp_CheckDelete for the preview app and hides the pane when the user
    // allowed the close.
    void CloseChecked(std::function<void()> onClosed);
    // Puts the file name (and the modified marker) into the title bar when it changed.
    void UpdateTitleBar();
    // Replaces the pane's content with the web viewer for the same file (the native
    // viewer could not render it), keeping the title and focus target.
    void ShowWebViewer(const std::wstring& path);
    // Moves the focus out of the app's view subtree before those views are destroyed.
    void ReleaseFocus();
    // Closes the find plane ViewSearchApp anchored to this app, if one is open. A tab
    // switch does the same through EditorView::set_visible(false).
    void HideOwnerSearchPlane();

    cycfi::elements::view* _view        = nullptr;
    PreviewTitleBar*       _titleBar    = nullptr;
    cycfi::elements::element* _appView  = nullptr;
    std::wstring           _titleShown;
    // A close request is being checked (possibly inside the save prompt).
    bool                   _closing     = false;
    BaseApp*               _app         = nullptr;
    cycfi::elements::element* _focus_back = nullptr;
    float                  _titleHeight = 24.f;
    bool                   _readOnly   = false;
    std::wstring           _titleText;
    std::function<void()>  _on_close;
    std::wstring           _filePath;
};

} // namespace editor_app
