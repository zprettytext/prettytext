#include "stdafx.h"
#include "ViewSearchApp.h"
#include "editor/draw/LineDrawer.h"
#include "PrettyUtils/base/common/ExecutionTimer.h"
#include "elements/element/loading_animation.hpp"
#include "BmhSearch.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"

namespace editor_app {
struct ThreadSearchResult
{
    int line_number;
    std::vector<int> colPos;
    std::vector<unsigned char> lineData;
    int lineLength;
    ThreadSearchResult(int ln, const std::vector<int> &cp, const unsigned char *data, int len)
        : line_number(ln), colPos(cp), lineLength(len)
    {
        lineData.assign(data, data + len);
    }
};

ViewSearchApp::ViewSearchApp(view *_view) : EditorApp(_view), _cacheBuf(ZWSIZE_MB * 256)
{
    _editorModel->SetPreLineLen(sizeof(editor_model::SearchLinePrefix));
    _editView->_viewAttri.UnSetStatus(EditorAppAttri_HasLineNumber | EditorAppAttri_ShowCaret
                                      | EditorAppAttri_Dragdrop | EditorAppAttri_ChangeCaret
                                      | EditorAppAttri_CutText | EditorAppAttri_Paste);

    _editView->_viewAttri.SetStatus(EditorAppAttri_ReadOnly);
}

ViewSearchApp::~ViewSearchApp()
{
    if (_searchPlane) {
        delete _searchPlane;
        _searchPlane = nullptr;
    }
}

void ViewSearchApp::LoadSetting()
{
    _editView->SetTheme("");
    const pretty_theme::Style& style = pretty_theme::ThemeManager::Instance().GetStyle(GetName());
    FontKey key;
    key.family = ZW_UTF2W(style.text.family);
    key.size   = style.text.size;
    key.weight = static_cast<DWRITE_FONT_WEIGHT>(style.text.weight);
    key.style  = style.text.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    _editView->_editModel->SetFontProfile(DWriteFontMgr::Singleton().GetOrCreateProfile(key));
}

bool ViewSearchApp::Create(const EditorAppInitParas &paras)
{
    SetAppType(paras._appType);
    LoadSetting();
    _editorModel->NewFile();
    _editorModel->OnLoadData();

    GetView()->RegisterEventHandler(element_click, common_control_close_view_saerch,
        [this](const event_para &p, event_out_para &, bool &h) mutable {
            if (_searchPlane) {
                HideSearchPlane();
            }
            h = true;
        });
    return true;
}

bool ViewSearchApp::TokenizerLine(editor_app::TextDrawContext &drawContext)
{
    auto linePrefix = (editor_model::SearchLinePrefix *)drawContext.logicLine.RawBuffer();

    if (editor_model::SearchLinePrefixType_PathInfo == linePrefix->type) {
        for (int i = 0; i < drawContext.drawCharCount; i++) {
            drawContext._drawItemInfos[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSearchPath);
        }
    }
    else if (editor_model::SearchLinePrefixType_ViewResult == linePrefix->type) {
        auto lineOffset = (int)drawContext.iteror.ChPos();
        int idx         = lineOffset;

        if (idx < linePrefix->displayPrefixLen) {
            for (idx; idx < linePrefix->displayPrefixLen; idx++) {
                drawContext._drawItemInfos[idx - lineOffset].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSearchLabel);
            }
        }

        // The panel draws the search-time text, so shifted matches must use their
        // saved search-time columns rather than the host columns in pos[].
        const std::vector<int>* displayCols = nullptr;
        auto displayIt = _displayCols.find(linePrefix->appResult);
        if (displayIt != _displayCols.end()) {
            displayCols = &displayIt->second;
        }

        for (int i = linePrefix->offset; i < linePrefix->offset + linePrefix->len; i++) {
            auto &p = linePrefix->appResult->pos[i];
            int col = p.GetLine();
            if (displayCols && i < (int)displayCols->size()) {
                col = (*displayCols)[i];
            }
            int pos = col - linePrefix->displayCharOffset + linePrefix->displayPrefixLen;
            int len = p.GetCol();

            if (idx < pos) {
                idx = pos;
            }
            else if (idx >= pos + len) {
                continue;
            }

            if (idx - lineOffset >= drawContext.drawCharCount) {
                break;
            }

            for (int j = pos; j < pos + len; j++) {
                if (idx >= pos && idx < pos + len && idx - lineOffset < drawContext.drawCharCount) {
                    drawContext._drawItemInfos[idx - lineOffset].sem_color
                        = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
                    idx++;
                }
            }
        }
    }

    return true;
}

bool ViewSearchApp::click(context const& ctx, const mouse_button &btn, editor_app::LinePointInfo &linePointInfo)
{
    if (btn.num_clicks < 2 || btn.state != mouse_button::left) {
        return false;
    }

    auto linePrefix = (editor_model::SearchLinePrefix *)linePointInfo.logicLine.RawBuffer();
    if (!linePrefix || !linePrefix->appResult) {
        return false;
    }

    int min_distance = 0xfffffff;
    int minIndex     = 0;
    int column       = linePointInfo.lineCol.x;

    const std::vector<int>* displayCols = nullptr;
    auto displayIt = _displayCols.find(linePrefix->appResult);
    if (displayIt != _displayCols.end()) {
        displayCols = &displayIt->second;
    }

    for (int i = linePrefix->offset; i < linePrefix->offset + linePrefix->len; i++) {
        auto &p = linePrefix->appResult->pos[i];
        int col = p.GetLine();
        if (displayCols && i < (int)displayCols->size()) {
            col = (*displayCols)[i];
        }
        int pos = col - linePrefix->displayCharOffset + linePrefix->displayPrefixLen;
        int len = p.GetCol();
        if (len <= 0) {
            continue;
        }
        int tmp = 0;

        if (column >= pos && column <= pos + len) {
            minIndex = i;
            break;
        }

        if (column < pos) {
            tmp = labs(pos - column);
        }
        else {
            tmp = labs(column - pos - len + 1);
        }

        if (tmp < min_distance) {
            min_distance = tmp;
            minIndex     = i;
        }
    }
    auto app = AppImpl::Singleton().FindEditApp(linePrefix->appResult->appid);
    if (app != nullptr) {
        // A hit inside a collapsed fold must be expanded before it can be shown.
        app->GetEditView()->MakeCollapseLineVisible(linePrefix->appResult->lineNumber);

        POINT p = {linePrefix->appResult->pos[minIndex].GetLine(), linePrefix->appResult->lineNumber};
        app->GetEditView()->_selection.SetSingleLineSelecteRegion(p,
            linePrefix->appResult->pos[minIndex].GetCol(), TRUE);

        InvokeParas para;
        para.iv = app->GetId();
        app->GetSink()->OnEditorAppNotify(EditorAppNotifySinkCmd_SwitchForground, para);

        POINT p2 = { (LONG)(displayCols ? (*displayCols)[minIndex]
                                        : linePrefix->appResult->pos[minIndex].GetLine())
                        + (LONG)linePrefix->displayPrefixLen - (LONG)linePrefix->displayCharOffset,
            linePointInfo.lineCol.y};
        GetEditView()->_selection.SetSingleLineSelecteRegion(p2,
            linePrefix->appResult->pos[minIndex].GetCol(), TRUE);
        return true;
    }

    return false;
}

intptr_t ViewSearchApp::Invoke(EditorApp_Cmd cmd, const InvokeParas &notifyParas)
{
    switch (cmd) {
    case EditorAppCmd_HidePlane:
        CancelSearch(); 
        break;
    case EditorAppCmd_TaggleReplace:
       if (_searchPlane)
       {
           _searchPlane->TaggleReplaceView();
       }
        break;
    default:
        break;
    }
    return EditorApp::Invoke(cmd, notifyParas);
}

void ViewSearchApp::Clear()
{
    if (_reSearchTask != 0) {
        TaskManager::Singleton().CancelDelayTask(_reSearchTask);
        _reSearchTask = 0;
    }
    GetEditView()->GetSelection().CancelSelRegion();
    _editorModel->FlushBlank();
    _cacheBuf.Reset(true);
    _displayCols.clear();
    _apps.clear();
}

bool ViewSearchApp::SetSearchParas(const editor_model::SearchInputPara &inPara)
{
    if (inPara.searchText.empty()) {
        return false;
    }
    //_kmpSearch._searchFlags.SetEntireStatus(inPara.flags);
    _uftSearchStr = inPara.searchText;
    EditorAppDb::Singleton().AddPropertyLimitCount(PRETTYCACHE_VIEW_SEARCH_TEXT, _uftSearchStr, 10);
    //_kmpSearch.SetPattern((unsigned char *)_uftSearchStr.c_str(), (int)_uftSearchStr.length(), FORWARD_SEARCH);
    return true;
}

// int ViewSearchApp::GetNearestItem(ZwEditorView* pEditorView, POINT& pt, int nCloumn, int& adjustLen)
//{
//  int nRet = -1;

// /* ZwSearchViewItem* _pSearViewItem = pEditorView->_pModel->_searViewItem.get();
//  if (!_pSearViewItem) return nRet;

//  int tmp = 0;
//  int min_distance = 0xfffffff;
//  p_search_line_item* pSearchLine = _pSearViewItem->_itemsArray.Find(pt.y, FALSE);
//  if (pSearchLine)
//  {
//    p_search_item* pItem = NULL;
//    p_search_line_cols* pSearchLineCols = pSearchLine->pSearchLineCols;
//    pt.y += pSearchLine->adjustLine;
//    for (int i = 0; i < pSearchLineCols->occCount; i++)
//    {
//      pItem = &pSearchLineCols->posArr[i];
//      if (nCloumn >= pItem->col && nCloumn <= pItem->col + _searchParas.contentFilter.length())
//      {
//        pt.x = pItem->cal_col();
//        adjustLen = -pItem->adjustCol;
//        nRet = 1 - pItem->disable;
//        break;
//      }
//      else if (nCloumn > pItem->col)
//      {
//        tmp = labs(nCloumn - pItem->col - (int)_searchParas.contentFilter.length() + 1);
//      }
//      else
//      {
//        tmp = labs(nCloumn - pItem->col);
//      }

//      if (tmp < min_distance)
//      {
//        min_distance = tmp;
//        pt.x = pItem->cal_col();
//        adjustLen = -pItem->adjustCol;
//        nRet = 1 - pItem->disable;
//      }
//    }
//  }*/
//  return nRet;
//}

// BOOL ViewSearchApp::GetPosInfoByOccurIndex(ZwEditorView* pEditorView, int nOccurIndex, POINT& pt)
//{
//  int nRet = FALSE;

// /* ZwSearchViewItem* _pSearViewItem = pEditorView->_pModel->_searViewItem.get();
//  if (!_pSearViewItem) return nRet;

//  int occCount = 0;
//  p_search_line_item* pSearchLineCols = _pSearViewItem->_itemsArray.GetFistLine();
//  int nSize = (int)_pSearViewItem->_itemsArray.GetSize();
//  for (int i = 0; i < nSize; i++)
//  {
//    occCount = pSearchLineCols[i].pSearchLineCols->occCount;
//    if (occCount > nOccurIndex)
//    {
//      pt.y = pSearchLineCols[i].get_line(TRUE);
//      pt.x = pSearchLineCols[i].pSearchLineCols->posArr[nOccurIndex].cal_col();
//      nRet = TRUE;
//      break;
//    }

//    nOccurIndex -= occCount;
//  }*/

//  return nRet;
//}

void ViewSearchApp::AddSearchAppInfo(EditorApp *app, int64_t appid, int resCount)
{
    if (nullptr == app) {
        return;
    }

    unsigned char buffer[4096];
    ZwStringA uri = std::any_cast<std::string>(app->GetCmd(EditorAppGetCmd_URI));
    int text_len = sprintf_s((char *)buffer, 4096, "%s[%d]\n", uri.c_str(), resCount);

    editor_model::TextLine textLine(_editorModel.get());
    _editorModel->AppendTextInNewLine(buffer, text_len, textLine);

    auto linePrefix  = (editor_model::SearchLinePrefix *)textLine.RawBuffer();
    linePrefix->type = editor_model::SearchLinePrefixType_PathInfo;

    /*auto guid = model->GetGuid();
    auto* res = (editor_model::SearchLineResult*)_cacheBuf.CheckValidLenAppend(
      sizeof(editor_model::SearchLineResult) + (guid.length()) * sizeof(char));
    strcpy_s(res->modelGuid, guid.length() + 1, guid.c_str());*/

    auto guid = app->GetEditModel()->GetGuid();
    auto *res = (editor_model::AppSearchResult *)_cacheBuf.CheckValidLenAppend(
        sizeof(editor_model::AppSearchResult));
    res->appid            = appid;
    linePrefix->appResult = res;
    _apps[appid]          = _editorModel->GetLines() - 1;
}

void ViewSearchApp::AddSearchResult(editor_model::TextModel *model, editor_model::AppSearchResult *res,
    std::vector<SearchResultSegout> &segmentResults)
{
    if (nullptr == model) {
        return;
    }

    for (const auto &it : segmentResults) {
        editor_model::TextLine textLine(_editorModel.get());
        _editorModel->AppendTextInNewLine(it.buffer, it.str_len + it.displayPrefixLen, textLine);

        auto linePrefix               = (editor_model::SearchLinePrefix *)textLine.RawBuffer();
        linePrefix->type              = editor_model::SearchLinePrefixType_ViewResult;
        linePrefix->offset            = it.start_index;
        linePrefix->len               = it.count;
        linePrefix->displayPrefixLen  = it.displayPrefixLen;
        linePrefix->displayCharOffset = it.ch_offset;
        linePrefix->appResult         = res;
    }
}

bool ViewSearchApp::Search(EditorApp *app, int64_t appid, const editor_model::SearchInputPara &para)
{
    // Create timer to measure execution time
    ExecutionTimer timer("ViewSearchApp::Search");
    auto model                           = app->GetEditModel();
    editor_model::SearchInputPara inPara = para;
    _isAb                                = para.flags & STR_SEARCH_FLAG_CASE;
    _isWb                                = para.flags & STR_SEARCH_FLAG_WORDBOUND;


    ZwStringA text = inPara.searchText;
    text.Trim();
    inPara.searchText = text;

    bool ret = false;
    Clear();

    if (!SetSearchParas(inPara)) {
        return 0;
    }
    event_para ep(EditorAppNotify_SetBottomTabViewSelectItem, 0, 1, 0);
    GetView()->notify(ep);

    int searchCharSize
        = utf8_ch_number((const unsigned char *)inPara.searchText.c_str(), inPara.searchText.size());

    // 0 (not GOLINEFLAG_VISABLE) searches hidden lines too.
    int getLineFlags = 0;

    int totalLines       = model->GetLines();
    bool caseInsensitive = !(inPara.flags & STR_SEARCH_FLAG_CASE);
    bmh_simd::BoyerMooreHorspoolSearcher searcher(_uftSearchStr.c_str(), _uftSearchStr.length(),
        caseInsensitive);

    const int maxThreads = totalLines / 300000;
    const int numThreads = std::min(maxThreads > 0 ? maxThreads : 1, (int)std::thread::hardware_concurrency());
    const int linesPerThread = (totalLines + numThreads - 1) / numThreads;

    std::vector<std::thread> threads;
    std::vector<std::vector<editor_model::AppSearchResult *>> threadResults(numThreads);
    std::vector<std::vector<std::vector<SearchResultSegout>>> threadSegmentResults(numThreads);
    std::mutex resultsMutex;
    std::mutex cacheMutex;
    std::atomic<bool> outOfMem(false);

    // Define search function for each thread
    auto searchThread = [&](int threadId, int startLine, int endLine) {
        editor_model::TextLine localTextLine(model);
        localTextLine.GotoLine(startLine, false);

        std::vector<editor_model::AppSearchResult *> localResults;
        std::vector<std::vector<SearchResultSegout>> localSegmentResults;
        std::vector<int> colPos;
        colPos.reserve(16);

        for (int line_number = startLine; line_number < endLine; line_number++) {
            if (!localTextLine.IsValid() || outOfMem) {
                break;
            }

            colPos.clear();
            if (getLineFlags != GOLINEFLAG_VISABLE || localTextLine.IsVisiable()) {
                int char_pos = 0;
                int old_pos  = 0;

                unsigned char *pLineData = localTextLine.Buffer();
                int lineLength           = localTextLine.GetLength();
                auto post                = searcher.search_all((const char *)pLineData, lineLength);

                if (!post.empty()) {
                    for (auto pos : post) {
                        if (inPara.flags & STR_SEARCH_FLAG_WORDBOUND) {
                            bool valid = true;
                            if (pos > 0 && !is_word_boundary(pLineData[pos - 1])) {
                                valid = false;
                            }
                            if (pos + _uftSearchStr.length() < lineLength
                                && !is_word_boundary(pLineData[pos + _uftSearchStr.length()])) {
                                valid = false;
                            }
                            if (!valid) {
                                continue;
                            }
                        }
                        char_pos += utf8_ch_number(pLineData + old_pos, pos - old_pos);
                        old_pos = pos;
                        colPos.emplace_back(char_pos);
                    }

                    if (colPos.empty()) {
                        continue;
                    }

                    editor_model::AppSearchResult *res = nullptr;
                    {
                        std::lock_guard<std::mutex> lock(cacheMutex);
                        res = (editor_model::AppSearchResult *)_cacheBuf.CheckValidLenAppend(
                            sizeof(editor_model::AppSearchResult)
                            + (colPos.size() - 1) * sizeof(editor_model::LineCol));
                    }

                    res->appid      = appid;
                    res->lineNumber = line_number;
                    res->count      = colPos.size();
                    for (int i = 0; i < colPos.size(); i++) {
                        res->pos[i].SetLine(colPos[i]);
                        res->pos[i].SetCol(searchCharSize);
                    }

                    SearchLineSegHelp line_seg_help;
                    line_seg_help.SegmentSearchResult(&localTextLine, res);

                    localResults.push_back(res);
                    localSegmentResults.push_back(std::move(line_seg_help._segmentResults));
                }
            }

            if (!localTextLine.NextLine()) {
                break;
            }
        }

        {
            std::lock_guard<std::mutex> lock(resultsMutex);
            threadResults[threadId]        = std::move(localResults);
            threadSegmentResults[threadId] = std::move(localSegmentResults);
        }
    };

    if (numThreads <= 1) {
        searchThread(0, 0, totalLines);
    }
    else {
        // Launch threads
        for (int i = 0; i < numThreads; i++) {
            int startLine = i * linesPerThread;
            int endLine   = (i == numThreads - 1) ? totalLines : (i + 1) * linesPerThread;
            threads.emplace_back(searchThread, i, startLine, endLine);
        }

        // Wait for all threads to complete
        for (auto &thread : threads) {
            if (thread.joinable()) {
                thread.join();
            }
        }
    }

    // Process results
    if (!outOfMem) {
        int resultCount = 0;
        for (size_t i = 0; i < threadResults.size(); i++) {
            const auto &threadResult = threadResults[i];
            for (size_t j = 0; j < threadResult.size(); j++) {
                resultCount += threadResult[j]->count;
            }
        }

        if (resultCount > 0) {
            ret = true;
            AddSearchAppInfo(app, appid, resultCount);
        }

        for (size_t i = 0; i < threadResults.size(); i++) {
            const auto &threadResult       = threadResults[i];
            auto &threadSegmentResultsList = threadSegmentResults[i];

            for (size_t j = 0; j < threadResult.size(); j++) {
                AddSearchResult(model, threadResult[j], threadSegmentResultsList[j]);
            }
        }
    }
    /*  else {

          editor_model::TextLine localTextLine(model);
          localTextLine.GotoLine(0, false);

          std::vector<int> colPos;
          colPos.reserve(16);

          for (int line_number = 0; line_number < totalLines; line_number++) {
              if (!localTextLine.IsValid()) {
                  break;
              }

              colPos.clear();
              if (getLineFlags != GOLINEFLAG_VISABLE || localTextLine.IsVisiable()) {
                  int char_pos = 0;
                  int old_pos = 0;

                  unsigned char *pLineData = localTextLine.Buffer();
                  int lineLength = localTextLine.GetLength();
                  auto post = searcher.search_all((const char*)pLineData, lineLength);

                  if (!post.empty()) {
                      for (auto pos : post) {
                          char_pos += utf8_ch_number(pLineData + old_pos, pos - old_pos);
                          old_pos = pos;
                          colPos.emplace_back(char_pos);
                      }

                      if (!colPos.empty()) {
                          if (!ret) {
                              ret = true;
                              AddSearchAppInfo(app, appid, post.size());
                          }

                          auto *res = (editor_model::AppSearchResult *)_cacheBuf.CheckValidLenAppend(
                              sizeof(editor_model::AppSearchResult) + (colPos.size() - 1) * sizeof(editor_model::LineCol));


                          res->appid = appid;
                          res->lineNumber = line_number;
                          res->count = colPos.size();
                          for (int i = 0; i < colPos.size(); i++) {
                              res->pos[i].SetLine(colPos[i]);
                              res->pos[i].SetCol(searchCharSize);
                          }

                          SearchLineSegHelp line_seg_help;
                          line_seg_help.SegmentSearchResult(&localTextLine, res);
                          AddSearchResult(model, res, line_seg_help._segmentResults);
                      }
                  }
              }

              if (!localTextLine.NextLine()) {
                  break;
              }
          }
      }*/

    if (ret) {
        GetEditView()->SetVScroll(0.f);
    }
    return ret;
}

void ViewSearchApp::GetSearchAppContext(TextDrawContext &drawContext)
{
    auto searchApp = dynamic_cast<ViewSearchApp *>(AppImpl::Singleton().GetSpecialApp(EditorAppType_ViewSearch));
    if (nullptr == searchApp) {
        return;
    }

    auto it = searchApp->_apps.find(drawContext._editorView->GetEditorApp()->GetId());
    if (it != searchApp->_apps.end()) {
        if (nullptr == drawContext.searchAppContext) {
            drawContext.searchAppContext = std::make_unique<editor_app::SearchAppContext>();
        }
        editor_app::SearchAppContext *tmp = drawContext.searchAppContext.get();
        tmp->line.SetTextTree(searchApp->GetEditModel());
        tmp->line.GotoLine(it->second); // file info
        tmp->line.NextLine();
        tmp->linePrefix = (editor_model::SearchLinePrefix *)tmp->line.RawBuffer();
        // An incremented edit may have cleared this result's highlight (len == 0)
        // without removing the line, so no length assertion here.
        drawContext.searchApp = searchApp;
    }
}

std::any ViewSearchApp::GetCmd(EditorAppGetCmd cmd)
{
    switch (cmd) {
    case EditorAppGetCmd_GetTitle: {
        return std::wstring(L"output");
    } break;
    default: break;
    }
    return {};
}

void ViewSearchApp::TokenizerHostApp(TextDrawContext &drawContext)
{
    auto searchCtx = drawContext.searchAppContext.get();
    if (nullptr == searchCtx
        || searchCtx->linePrefix->appResult->lineNumber > drawContext.logicLine.GetLineNumber()) {
        return;
    }

    auto lineOffset = (int)drawContext.iteror.ChPos();
    int idx         = lineOffset;
    bool needBreak  = false;

    do {
        if (searchCtx->linePrefix->appResult->lineNumber == drawContext.logicLine.GetLineNumber()) {
            auto res        = searchCtx->linePrefix->appResult;
            auto linePrefix = searchCtx->linePrefix;

            for (int i = linePrefix->offset; i < linePrefix->offset + linePrefix->len; i++) {
                auto &p           = linePrefix->appResult->pos[i];
                int pos           = p.GetLine();
                int searchTextLen = p.GetCol();
                if (searchTextLen <= 0) {
                    // Match was dropped by an incremental edit.
                    continue;
                }
                if (idx < pos) {
                    idx = pos;
                }

                while (idx < pos + searchTextLen) {
                    if (idx - lineOffset >= 0 && idx - lineOffset < drawContext.drawCharCount) {
                        drawContext._drawItemInfos[idx - lineOffset].sem_color
                            = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
                    }
                    idx++;
                }

                if (pos + searchTextLen - lineOffset >= drawContext.drawCharCount) {
                    needBreak = true;
                    break;
                }
            }
        }

        if (needBreak) {
            break;
        }

        if (!searchCtx->line.NextLine()) {
            searchCtx->reachViewSearchEnd = true;
            break;
        }

        searchCtx->linePrefix = (editor_model::SearchLinePrefix *)searchCtx->line.RawBuffer();
        if (editor_model::SearchLinePrefixType_ViewResult != searchCtx->linePrefix->type) {
            searchCtx->reachViewSearchEnd = true;
            break;
        }
        //ZWASSERT(searchCtx->linePrefix->len > 0);
    } while (!searchCtx->reachViewSearchEnd
             && searchCtx->linePrefix->appResult->lineNumber <= drawContext.logicLine.GetLineNumber());
}

EditorApp* ViewSearchApp::GetPlaneOwnerApp()
{
    if (nullptr == _searchPlane || nullptr == _view) {
        return nullptr;
    }
    const int64_t ownerViewId = _searchPlane->GetOwnerEditorViewId();
    if (0 == ownerViewId) {
        return nullptr;
    }

    EditorApp* owner = nullptr;
    AppImpl::Singleton().GetAppMgr().IterateALlEditorApp(
        [ownerViewId, &owner](BaseApp* app) {
            auto* editor = dynamic_cast<EditorApp*>(app);
            if (nullptr != editor && nullptr != editor->GetEditorView() &&
                editor->GetEditorView()->GetId() == ownerViewId) {
                owner = editor;
                return false;
            }
            return true;
        });
    return owner;
}

bool ViewSearchApp::IsAppSearched(int64_t appid)
{
    return _apps.find(appid) != _apps.end();
}

void ViewSearchApp::AdjustSearchResults(int64_t appid, const editor_model::ModifyGroupRange& range)
{
    if (range.oldStartLine < 0 || range.oldEndLine < range.oldStartLine) {
        return;
    }

    // Only one app's results exist at a time, so a single pass over the output
    // model is enough. Host positions (pos[]) follow the edited document; the
    // search-time columns are saved in _displayCols so the output panel keeps
    // matching the text it captured. A same-line edit keeps matches before it,
    // slides the untouched suffix and drops overlaps; a multi-line edit only
    // keeps the untouched prefix of its first line.
    const bool sameLine = (range.oldStartLine == range.oldEndLine) && (range.lineDelta == 0);
    const int  colDelta = range.newStartCol - range.oldEndCol;

    editor_model::TextLine line(_editorModel.get());
    if (!line.GotoLine(0, false)) {
        return;
    }

    editor_model::AppSearchResult *lastRes = nullptr;
    int  resLine   = -1;
    bool resEdited = false;

    do {
        auto linePrefix = (editor_model::SearchLinePrefix *)line.RawBuffer();
        if (linePrefix->type != editor_model::SearchLinePrefixType_ViewResult
            || nullptr == linePrefix->appResult
            || linePrefix->appResult->appid != appid) {
            continue;
        }

        auto res = linePrefix->appResult;
        if (res != lastRes) {
            lastRes   = res;
            resLine   = res->lineNumber;
            resEdited = resLine >= range.oldStartLine && resLine <= range.oldEndLine;
            if (resLine > range.oldEndLine) {
                res->lineNumber = resLine + range.lineDelta;
            }
            else if (resEdited && !sameLine) {
                // Collapse edited lines onto the first one so the host traversal
                // stays ordered after a line-count change.
                res->lineNumber = range.oldStartLine;
            }
        }

        if (!resEdited) {
            continue;
        }

        if (sameLine) {
            // Save the search-time columns once so the panel keeps matching its
            // captured text while pos[] follows the edited document.
            if (_displayCols.find(res) == _displayCols.end()) {
                std::vector<int> cols(res->count);
                for (int i = 0; i < res->count; i++) {
                    cols[i] = res->pos[i].GetLine();
                }
                _displayCols.emplace(res, std::move(cols));
            }

            for (int i = 0; i < res->count; i++) {
                int col = res->pos[i].GetLine();
                int len = res->pos[i].GetCol();
                if (len <= 0) {
                    continue;
                }
                if (col + len <= range.oldStartCol) {
                    continue; // untouched prefix
                }
                if (col >= range.oldEndCol) {
                    res->pos[i].SetLine(col + colDelta); // slide the suffix
                    continue;
                }
                res->pos[i].SetCol(0); // overlaps the edited span
            }
        }
        else {
            // Multi-line edit: only the untouched prefix of the first line survives.
            for (int i = 0; i < res->count; i++) {
                int col = res->pos[i].GetLine();
                int len = res->pos[i].GetCol();
                if (len <= 0) {
                    continue;
                }
                if (resLine == range.oldStartLine && col + len <= range.oldStartCol) {
                    continue;
                }
                res->pos[i].SetCol(0);
            }
        }
    } while (line.NextLine());

    GetView()->refresh();
}

void ViewSearchApp::ScheduleReSearch(int64_t appid)
{
    if (_uftSearchStr.empty()) {
        return;
    }

    // Coalesce bursts of edits into a single re-search.
    auto weakPtr = GetWeakPtr();
    _reSearchTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
        _reSearchTask, 300, [this, weakPtr, appid]() {
            if (weakPtr.WasInvalidated()) {
                return;
            }
            _reSearchTask = 0;

            // A newer search may have replaced this one while the task waited.
            if (!IsAppSearched(appid)) {
                return;
            }
            auto app = AppImpl::Singleton().FindEditApp(appid);
            if (nullptr == app) {
                return;
            }

            editor_model::SearchInputPara para;
            para.searchText = _uftSearchStr;
            if (_isAb) {
                para.flags |= STR_SEARCH_FLAG_CASE;
            }
            if (_isWb) {
                para.flags |= STR_SEARCH_FLAG_WORDBOUND;
            }
            Search(app, appid, para);
            GetView()->refresh();
        });
}

void ViewSearchApp::ShowSearchPlane(const rect& container, int64_t ownerEditorViewId)
{
    ShowSearchPlane(container, ownerEditorViewId,_isAb, _isWb);
}
void ViewSearchApp::ShowSearchPlane(const rect &container, int64_t ownerEditorViewId, bool isAb, bool isWb)
{
    if (!_searchPlane) {
        _searchPlane = new SearchPlane(GetView());
    }

    // Locate the owner editor view so the plane can keep its scrollbar strip free.
    element* ownerView = GetView()->FindControl(ownerEditorViewId);
    _searchPlane->show(*GetView(), SearchPlane::AnchorPos(container, ownerView),
                       ownerEditorViewId, isAb, isWb);
}

void ViewSearchApp::SelectSearchTerm()
{
    if (nullptr != _searchPlane) {
        _searchPlane->SelectAllText();
    }
}

void ViewSearchApp::HideSearchPlane(int64_t ownerEditorViewId)
{
    if (nullptr == _searchPlane)
    {
        return;
    }
    if (ownerEditorViewId == 0 || _searchPlane->GetOwnerEditorViewId() == ownerEditorViewId)
    {
        GetView()->remove(_searchPlane);
    }
}

void ViewSearchApp::CancelSearch()
{
    Clear();
    HideSearchPlane();
    GetView()->refresh();
}

} // namespace editor_app