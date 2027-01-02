#pragma once
#include "SearchEditbox.h"

namespace editor_app
{
class SearchPlane : public cycfi::elements::composition_layer
{
public:
    SearchPlane(cycfi::elements::view *view_);
    void layout(bool isAb, bool isWb);
    void TaggleReplaceView();
    ~SearchPlane() { hide(); }
    void show(view& view_, const point& pos, int64_t ownerEditorViewId, bool isAb, bool isWb);

    void LayoutView(const point& pos, view& view_);

    // Repositions the plane after the window was resized (see
    // view::layout_all): the anchor follows the owner editor view's region.
    void adjust_offset() override;
    // Top-right anchored position of the plane inside its container. ownerView is the
    // editor the plane belongs to: its vertical scrollbar strip stays uncovered.
    static point AnchorPos(const rect& container, element* ownerView = nullptr);

    int64_t GetOwnerEditorViewId() const { return _ownerEditorViewId; }
    // Selects the whole term so it can be typed over right away. A no-op while
    // the plane has not been laid out yet.
    void SelectAllText();
private:
   // Hides the replace row for owners that have no replace workflow (the command app).
   void UpdateReplaceVisible();
   // The editor view the plane was opened for, located through the app it belongs to.
   element* FindOwnerEditorView();
   SearchEditbox *_searchEditbox = nullptr;
   cycfi::elements::v_layout* _layout = nullptr;
   h_layout* _replaceLayout = nullptr;
   int64_t _ownerEditorViewId  = 0;
   bool _showReplaceView              = false;  
};

} // namespace editor_app
