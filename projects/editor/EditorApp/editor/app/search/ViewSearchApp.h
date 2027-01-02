#pragma once
#include "SearchLineSegHelp.h"
#include "SearchPlane.h"

namespace editor_app
{
class ViewSearchApp : public EditorApp
{
public:
    static void GetSearchAppContext(TextDrawContext &drawContext);

private:
    ZwStatus _status;
    ZwVirtuallLinearMemBuf _cacheBuf;
    std::string _uftSearchStr;
    std::map<int64_t, int> _apps; // app id => start line
    // Search-time columns of results whose host positions were shifted by an
    // in-place edit, so the output panel keeps matching the text it captured.
    std::map<editor_model::AppSearchResult*, std::vector<int>> _displayCols;
    SearchPlane* _searchPlane = nullptr;
    int64_t _reSearchTask = 0;
    bool _isAb = false;
    bool _isWb  = false;
public:
    ViewSearchApp(view *_view);
    ~ViewSearchApp();
    std::string GetName() override { return "ViewSearchApp"; }
    void LoadSetting() override;
    bool Create(const EditorAppInitParas& paras) override;
    bool TokenizerLine(editor_app::TextDrawContext &drawContext) override;
    bool click(context const& ctx,const mouse_button &btn, editor_app::LinePointInfo &linePointInfo) override;
    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;
    std::any GetCmd(EditorAppGetCmd cmd) override;
    void Clear();
    bool SetSearchParas(const editor_model::SearchInputPara &inPara);
    void AddSearchAppInfo(EditorApp* app, int64_t appid, int resCount);
    void AddSearchResult(editor_model::TextModel* model, editor_model::AppSearchResult* res,
        std::vector<SearchResultSegout> &segmentResults);
    bool Search(EditorApp* app, int64_t appid, const editor_model::SearchInputPara &inPara);
    void TokenizerHostApp(TextDrawContext &drawContext);
    bool IsAppSearched(int64_t appid);
    // Shift cached match positions after an in-place edit without re-searching.
    // Matches before the edit keep their highlight, the untouched suffix slides by
    // the edit delta, and overlapping matches are dropped. The displayed result
    // text is intentionally left untouched.
    void AdjustSearchResults(int64_t appid, const editor_model::ModifyGroupRange& range);
    // Coalesced full re-search used when an edit cannot be adjusted in place
    // (disjoint ranges) or when new matches may have appeared (Replace All).
    void ScheduleReSearch(int64_t appid);
    void ShowSearchPlane(const rect& container, int64_t ownerEditorViewId, bool isAb, bool isWb);
    void ShowSearchPlane(const rect& container,int64_t ownerEditorViewId);
    void HideSearchPlane(int64_t ownerEditorViewId = 0);
    // App the open search plane belongs to. It can be a floating preview, which never
    // becomes the foreground document tab, so the search commands cannot rely on
    // AppMgr::GetForegroundApp().
    EditorApp* GetPlaneOwnerApp();
    // Selects the term in the search box so the next keystroke replaces it.
    // A no-op when the plane was never created.
    void SelectSearchTerm();
    void CancelSearch();
};
} // namespace editor_app