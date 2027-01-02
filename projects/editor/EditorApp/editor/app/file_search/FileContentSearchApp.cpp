#include "stdafx.h"
#include "FileContentSearchApp.h"
#include "FileContentSearchSegHelp.h"
#include "editor/draw/LineDrawer.h"
#include "editor/EditorModel/utils/EditorModelUtils.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#define MAX_SEARCH_FILE_SIZE (1024 * 1024 * 1024)

namespace editor_app
{
FileContentSearchApp::FileContentSearchApp(view *_view)
    : EditorApp(_view), _fileContentCache(MAX_SEARCH_FILE_SIZE), _contentPosArray(MAX_SEARCH_FILE_SIZE / 8),
      _cacheBuf(ZWSIZE_MB * 64)
{
    _editorModel->SetPreLineLen(sizeof(editor_model::SearchLinePrefix));
    _editView->_viewAttri.UnSetStatus(EditorAppAttri_HasLineNumber
                                      | EditorAppAttri_ShowCaret | EditorAppAttri_Dragdrop
                                      | EditorAppAttri_ChangeCaret | EditorAppAttri_CutText| EditorAppAttri_Paste);

    _editView->_viewAttri.SetStatus(EditorAppAttri_ReadOnly);
}

FileContentSearchApp::~FileContentSearchApp() {}

void FileContentSearchApp::LoadSetting()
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

bool FileContentSearchApp::Create(const EditorAppInitParas &paras)
{
    SetAppType(paras._appType);
    LoadSetting();
    _editorModel->NewFile();
    _editorModel->OnLoadData();
    return true;
}

bool FileContentSearchApp::TokenizerLine(editor_app::TextDrawContext &drawContext)
{
    auto linePrefix = (editor_model::SearchLinePrefix *)drawContext.logicLine.RawBuffer();

    if (editor_model::SearchLinePrefixType_PathInfo == linePrefix->type) {
        for (int i = 0; i < drawContext.drawCharCount; i++) {
            drawContext._drawItemInfos[i].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSearchPath);
        }
    } else if (editor_model::SearchLinePrefixType_ViewResult == linePrefix->type) {
        auto lineOffset = (int)drawContext.iteror.ChPos();
        int idx         = lineOffset;

        if (idx < linePrefix->displayPrefixLen) {
            for (idx; idx < linePrefix->displayPrefixLen; idx++) {
                drawContext._drawItemInfos[idx - lineOffset].sem_color = static_cast<unsigned short>(pretty_theme::ColorId::EditorSearchLabel);
            }
        }

        for (int i = linePrefix->offset; i < linePrefix->offset + linePrefix->len; i++) {
            auto pos = linePrefix->fileCententResult->occurPosInfo[i] - linePrefix->displayCharOffset
                       + linePrefix->displayPrefixLen;
            int len = _searchText.length();

            if (idx < pos) {
                idx = pos;
            } else if (idx >= pos + len) {
                continue;
            }

            if (idx - lineOffset >= drawContext.drawCharCount) {
                break;
            }

            for (int j = pos; j < pos + len; j++) {
                if (idx >= pos && idx < pos + len && idx - lineOffset < drawContext.drawCharCount) {
                    if (idx - lineOffset < 0 || idx - lineOffset > 1024) {
                        return false;
                    }
                    drawContext._drawItemInfos[idx - lineOffset].sem_color
                        = static_cast<unsigned short>(pretty_theme::ColorId::EditorHighlightFront);
                    idx++;
                }
            }
        }
    }

    return true;
}

bool FileContentSearchApp::click(context const& ctx, const mouse_button &btn, editor_app::LinePointInfo &linePointInfo)
{
    if (btn.num_clicks < 2 || btn.state != mouse_button::left) {
        return false;
    }

    auto linePrefix = (editor_model::SearchLinePrefix *)linePointInfo.logicLine.RawBuffer();
    if (editor_model::SearchLinePrefixType_ViewResult != linePrefix->type) {
        return false;
    }

    int min_distance = 0xfffffff;
    int minIndex     = 0;
    int column       = linePointInfo.lineCol.x;
    editor_model::LineIterator iteror(&linePointInfo.logicLine);
    iteror.GotoChPos(linePointInfo.lineCol.x);
    for (int i = linePrefix->offset; i < linePrefix->offset + linePrefix->len; i++) {
        auto pos = linePrefix->fileCententResult->occurPosInfo[i] - linePrefix->displayCharOffset
                   + linePrefix->displayPrefixLen;
        pos += _searchText.length() / 2;
        int tmp = labs(pos - (int)iteror.ChPos());
        if (tmp < min_distance) {
            min_distance = tmp;
            minIndex     = i;
        }
    }

    auto pos = linePrefix->fileCententResult->occurPosInfo[minIndex] - linePrefix->displayCharOffset
               + linePrefix->displayPrefixLen;
    iteror.GotoChPos(pos);

    std::string path(linePrefix->fileCententResult->path);
    GetView()->PostTask([this, path, minIndex]() {
        event_para ep(EditorAppNotify_OpenFile, 0, minIndex);
        ep.text = path;
        GetView()->notify(ep);
    });

    POINT p2 = {(int)iteror.ChPos(), linePointInfo.lineCol.y};
    GetEditView()->_selection.SetSingleLineSelecteRegion(p2, _searchText.length(), TRUE);

    return true;
}

std::any FileContentSearchApp::GetCmd(EditorAppGetCmd cmd)
{
    switch (cmd) {
    case EditorAppGetCmd_GetTitle: {
        return std::wstring(L"search");
    } break;
    default: break;
    }
    return {};
}

void FileContentSearchApp::Clear()
{
    _threadRunner.reset();
    _editorModel->FlushBlank();
    _fileContentCache.Reset(TRUE);
    _contentPosArray.Reset(TRUE);
    _cacheBuf.Reset(true);
    _kmpSearch.Reset();
    _searchFileResults.clear();
    _searchResultCache = std::make_unique<ZwBlockBuffer>(ZWSIZE_MB * 8);
    _curFileCententResult = nullptr;
    _treeData = nullptr;
    _isExitProc = nullptr;
}

bool FileContentSearchApp::SetSearchParas(const FileSearchParas &searchParas)
{
    Clear();
    _treeData = searchParas.treeData;
    _isSkipBin  = searchParas.isSkipBin;
    _searchText = ZW_UTF2W(searchParas.contentFilter);
    _bmSearch._searchFlags.Reset();
    _bmSearch._searchFlags.SetStatus(STR_SEARCH_FLAG_CASE, searchParas.isCase);
    _bmSearch._searchFlags.SetStatus(STR_SEARCH_FLAG_WORDBOUND, searchParas.isWordBolder);

    for (char i : searchParas.contentFilter) {
        if (i >= 127) {
            _bmSearch._searchFlags.SetStatus(STR_SEARCH_FLAG_CASE, TRUE);
        }
    }
    _bmSearch.SetSearchStr(searchParas.contentFilter.c_str(), (int)searchParas.contentFilter.length());

    if (searchParas.isCase) {
        _kmpSearch._searchFlags.SetStatus(STR_SEARCH_FLAG_CASE);
    }
    if (searchParas.isWordBolder) {
        _kmpSearch._searchFlags.SetStatus(STR_SEARCH_FLAG_WORDBOUND);
    }
    _kmpSearch.SetPattern((unsigned char *)searchParas.contentFilter.c_str(),
        (int)searchParas.contentFilter.length(), FORWARD_SEARCH);
    if (searchParas.isStartContentSearchThread)
    {
        _queue.reset(new ThreadSafeQueue<ContentSearchItem>());
        _threadRunner.reset(new ZwThreadRunner([this](std::atomic<bool>& stopFlag) {
            FileContentSearchProc(stopFlag);
         }));
    }

   /* if (_sink)
    {
        InvokeParas para;
        para.iv = GetId();
        _sink->OnEditorAppNotify(EditorAppNotifySinkCmd_ShowContenSearchOutput, para);
    }*/

    return true;
}

void FileContentSearchApp::EndInputFilePath()
{
    _isEndInputFilePath = true;
    //_fileContentCache.Reset(TRUE);
    //_contentPosArray.Reset(TRUE);
    //_searchResultCache.release();
}

void FileContentSearchApp::EndSearch()
{
    infotip::show(*_view, _editView->get_region().center(), PR_STR(PR_STR_MSG_SEARCH_END));
    _threadRunner.reset();
    _queue.reset();
    _fileContentCache.Reset(TRUE);
    _contentPosArray.Reset(TRUE);
}

int FileContentSearchApp::CacheSearchResult(const wchar_t *path, int totalCount, int *posArr, int fileSize)
{
    std::string text = ZW_W2UTF(path);

    CacheSearchFile(text, totalCount);
    int bomLen = editor_model::GetFileBomLen((char *)_fileContentCache._pAddress, fileSize);
    FileContentSearchSegHelp segHelp((char *)_fileContentCache._pAddress + bomLen, fileSize,
        _bmSearch._searchBuf.Size());
    segHelp._maxLineLen = 120;

    int occurOffset = 0;
    for (int i = 0; i < totalCount; i++) {
        if (segHelp.AddPosition(posArr[i])) {
            CacheSearchLine(occurOffset, segHelp._occur_count, segHelp._start_pos,
                (unsigned char *)segHelp.GetData(), segHelp.GetLength());
            occurOffset += segHelp._occur_count;
            segHelp.OutputResult();
        }
    }

    if (segHelp.HasPosition()) {
        CacheSearchLine(occurOffset, segHelp._occur_count, segHelp._start_pos,
            (unsigned char *)segHelp.GetData(), segHelp.GetLength());
    }

    return 0;
}

void FileContentSearchApp::AddSearchFileInfo(ContentSearchFile *p)
{
    unsigned char buffer[4096];

    int text_len = sprintf_s((char *)buffer, 4096, "file://%s(%d)\n", p->path, p->posLen);
    //OutputDebugStringA((char*)buffer);

    editor_model::TextLine textLine(_editorModel.get());
    _editorModel->AppendTextInNewLine(buffer, text_len, textLine);

    auto linePrefix  = (editor_model::SearchLinePrefix *)textLine.RawBuffer();
    linePrefix->type = editor_model::SearchLinePrefixType_PathInfo;
    linePrefix->len  = p->posLen;

    _curFileCententResult = (editor_model::FileContentSearchResult *)_cacheBuf.CheckValidLenAppend(
        sizeof(editor_model::FileContentSearchResult));
    _curFileCententResult->occurPosInfo = (int *)_cacheBuf.CheckValidLenAppend(sizeof(int) * p->posLen);
    _curFileCententResult->resultCount  = p->posLen;
    int len                             = strlen((char *)p->path) + 1;
    _curFileCententResult->path         = (char *)_cacheBuf.CheckValidLenAppend(len);
    strcpy_s(_curFileCententResult->path, len, (char *)p->path);
    memcpy(_curFileCententResult->occurPosInfo, p->pos, sizeof(int) * p->posLen);
    linePrefix->fileCententResult                             = _curFileCententResult;
    _searchFileResults[FormatPathW(ZW_UTF2W((char *)p->path))] = _curFileCententResult;
}

void FileContentSearchApp::AddSearchLineInfo(ContentSearchLine *p)
{
    unsigned char buffer[4096];
    int text_len = sprintf_s((char *)buffer, 4096, "  %s\n", p->text);
    editor_model::CheckUtf8Code(buffer, text_len);

    editor_model::TextLine textLine(_editorModel.get());
    _editorModel->AppendTextInNewLine(buffer, text_len, textLine);

    auto linePrefix               = (editor_model::SearchLinePrefix *)textLine.RawBuffer();
    linePrefix->type              = editor_model::SearchLinePrefixType_ViewResult;
    linePrefix->offset            = p->occureOffset;
    linePrefix->len               = p->count;
    linePrefix->displayPrefixLen  = 2;
    linePrefix->displayCharOffset = p->dispayOffset;
    linePrefix->fileCententResult = _curFileCententResult;

    for (int i = p->occureOffset; i < p->occureOffset + p->count; i++)
    {
        int len = utf8_ch_number(buffer + linePrefix->displayPrefixLen, _curFileCententResult->occurPosInfo[i] - p->dispayOffset);
        _curFileCententResult->occurPosInfo[i] -= _curFileCententResult->occurPosInfo[i] - p->dispayOffset - len;
    }
}

void FileContentSearchApp::FileContentSearchProc(std::atomic<bool>& stopFlag)
{
    _isExitProc = &stopFlag;
    while (!stopFlag.load()) {
        auto val = _queue->wait_and_pop_for(std::chrono::milliseconds(1));
        if (val) {
            if (SearchContent((*val).path.c_str()) > 0)
            {
                if (_treeData)
                {
                    auto it = val->treeItem;
                    TaskManager::Singleton().PostUITask([it, treeData = _treeData] {
                        treeData->InsertReferChain(it);
                    });
                }
            }
        }
        else if(_isEndInputFilePath)
        {
            TaskManager::Singleton().PostUITask([this] {
                EndSearch();
             });
            break;
        }
        
    }
}

void FileContentSearchApp::OnIdle(int64_t idleCnt)
{
    if (_searchResultCache != nullptr && !_searchResultCache->IsEmpty()) {
        char *buffer  = nullptr;
        int bufferLen = 0;
        while (_searchResultCache->GetBlock(&buffer, &bufferLen)) {
            switch (*(int *)buffer) {
            case SAERCHREPLACE_FILE_START: AddSearchFileInfo((ContentSearchFile *)buffer); break;
            case SAERCHREPLACE_FILE_DATA: AddSearchLineInfo((ContentSearchLine *)buffer); break;
            default: break;
            }
            _searchResultCache->FreeBlock(bufferLen);
        }
        GetView()->refresh();
    }
}

bool FileContentSearchApp::GotoSearchOccurPos(EditorApp *app, int occurPos)
{
    auto model                                 = app->GetEditModel();
    editor_model::FileContentSearchResult *res = nullptr;

    auto it = _searchFileResults.find(model->GetFilePath());
    if (it != _searchFileResults.end()) {
        res = it->second;
    }

    if (nullptr == res) {
        return false;
    }

    if (nullptr == res->viewPos) {
        GetViewSearchPosInfo(app, res);
    }
    ZWASSERT(nullptr != res->viewPos);

    POINT p = {res->viewPos[occurPos].GetCol(), res->viewPos[occurPos].GetLine()};
    // Expand a collapsed fold so the hit becomes visible.
    app->GetEditView()->MakeCollapseLineVisible(res->viewPos[occurPos].GetLine());
    app->GetEditView()->_selection.SetSingleLineSelecteRegion(p, _searchText.length(), TRUE);
    return true;
}

bool FileContentSearchApp::HasSearchResult(const std::wstring &path) const
{
    return _searchFileResults.find(FormatPathW(path)) != _searchFileResults.end();
}

void FileContentSearchApp::GetViewSearchPosInfo(EditorApp *app, editor_model::FileContentSearchResult *res)
{
    auto model = app->GetEditModel();
    std::vector<editor_model::LineCol> colPos;
    colPos.reserve(64);
    editor_model::TextLine text_line(model);
    text_line.GotoLine(0, false);

    int line_number = 0;
    do {
        int pos      = 0;
        int char_pos = 0;
        int old_pos  = 0;

        unsigned char *pLineData = text_line.Buffer();
        while ((pos = _kmpSearch.Search(pLineData, text_line.GetLength(), pos)) >= 0) {
            char_pos += utf8_ch_number(pLineData + old_pos, pos - old_pos);
            old_pos = pos;
            colPos.push_back({line_number, char_pos});
            pos += _kmpSearch._pattern_len;
        }
        line_number++;
    } while (text_line.NextLine());
    int len = colPos.size() * sizeof(editor_model::LineCol);
    auto p  = _cacheBuf.CheckValidLenAppend(len);
    if (p)
    {
        memcpy(p, colPos.data(), len);
        res->viewPos = (editor_model::LineCol *)p;
    }
}

void FileContentSearchApp::TokenizerHostApp(TextDrawContext &drawContext)
{
    auto searchCtx = drawContext.searchAppContext.get();
    if (nullptr == searchCtx 
        || nullptr == searchCtx->fileContentRes->viewPos
        || searchCtx->currentViewPos >= searchCtx->fileContentRes->resultCount
        || searchCtx->fileContentRes->viewPos[searchCtx->currentViewPos].GetLine()
               > drawContext.logicLine.GetLineNumber()) {
        return;
    }
    editor_model::LineCol *viewPos = searchCtx->fileContentRes->viewPos;

    auto lineOffset   = (int)drawContext.iteror.ChPos();
    int idx           = lineOffset;
    int searchTextLen = _searchText.length();

    do {
        if (viewPos[searchCtx->currentViewPos].GetLine() == drawContext.logicLine.GetLineNumber()) {
            int pos = viewPos[searchCtx->currentViewPos].GetCol();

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
                break;
            }
        }
        ++searchCtx->currentViewPos;

    } while (searchCtx->currentViewPos < searchCtx->fileContentRes->resultCount
             && searchCtx->fileContentRes->viewPos[searchCtx->currentViewPos].GetLine()
                    <= drawContext.logicLine.GetLineNumber());
}

int FileContentSearchApp::OnFindFile(std::wstring &path, WIN32_FIND_DATA &pFindData)
{
    int ret = -1;
    if (pFindData.nFileSizeLow > MAX_SEARCH_FILE_SIZE)
        return 0;

    if (GetTickCount64() - _lastUpdateStatusTick > 100) {
        std::string strPath(ZW_W2UTF(path));
        strPath += "\\";
        strPath += ZW_W2UTF(pFindData.cFileName);
        TaskManager::Singleton().PostUITask([this, strPath] {
            // The shared app also serves the file-search tab, which has no foreground
            // gate; when Explorer set one, publish the progress only while that view
            // still owns the status slot (never clobber another tab's text).
            if (_statusForegroundGate && !_statusForegroundGate()) return;
            element_ui::StatusBar::CheckUpdateItemDisplayText(EditorAppStatusBar_Info, strPath);
        });

        _lastUpdateStatusTick = GetTickCount64();
    }

    if (_fileContentCache.CheckValidLen(pFindData.nFileSizeLow)) {
        ZwStringW fullpath;
        fullpath.Format(L"%s%s", path.c_str(), pFindData.cFileName);
        ret = SearchContent(fullpath.c_str());
    }

    return ret;
}

//int FileContentSearchApp::OnFindFile(const wchar_t *path)
//{
//    if (path == nullptr)
//        return 0;
//
//    if (GetTickCount() - _lastUpdateStatusTick > 100) {
//
//        TaskManager::Singleton().PostUITask([this, path] {
//            auto statusBar = element_ui::StatusBar::Get();
//            if (statusBar)
//            {
//                statusBar->UpdateItemDisplayText(EditorAppStatusBar_Info, ZW_W2UTF(path));
//            }
//        });
//       
//
//        _lastUpdateStatusTick = GetTickCount();
//    }
//    std::wstring strPath(path);
//    TaskManager::Singleton().PostWorkerTask([strPath, this] {
//        SearchContent(strPath.c_str());
//        });
//   return 0;
//}

int FileContentSearchApp::SearchContent(const wchar_t *path)
{
    if (_isSkipBin && IsBinFileByExt(path, (int)wcslen(path))) {
        return 0;
    }
    int ret        = 0;
    DWORD fileSize = 0;
    HANDLE hFile   = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        fileSize = GetFileSize(hFile, nullptr);
    }

    if (fileSize > 0 && _fileContentCache.CheckValidLen(fileSize)) {
        auto *pData   = (char *)_fileContentCache._pAddress;
        DWORD dwReads = 0;
        ReadFile(hFile, pData, fileSize, &dwReads, nullptr);

        if (!_isSkipBin || !IsBinFile((unsigned char *)pData, fileSize, path)) {
            ret = SearchFileData(fileSize);
        }

        if (ret > 0) {
            CacheSearchResult(path, ret, (int *)_contentPosArray._pAddress, fileSize);
        }
    }

    if (hFile != INVALID_HANDLE_VALUE)
        CloseHandle(hFile);

    return ret;
}

void FileContentSearchApp::AddContentSearchPath(const std::wstring& path, element_ui::TreeBaseItem* treeItem)
{
    ZWASSERT(_queue);
    //ContentSearchItem item;
    /*item.path = path;
    item.treeItem = (element_ui::TreeBaseItem*)treeItem;*/
    _queue->push({ path ,treeItem });
}

int FileContentSearchApp::SearchFileData(int fileLen)
{
    const char *find_str  = nullptr;
    const char *fileData  = (char *)_fileContentCache._pAddress;
    int find_count        = 0;
    auto *pSearchViewItem = (int *)_contentPosArray._pAddress;
    int bomLen            = editor_model::GetFileBomLen(fileData, fileLen);
    intptr_t find_pos     = bomLen;
    int searchStrLen      = _bmSearch._searchBuf.Size();

    while (true) {
        find_str = _bmSearch.Search(&fileData[find_pos], fileLen - find_pos);
        if (!find_str)
            break;

        find_pos = find_str - fileData;

        _contentPosArray.CheckValidLenAppend(sizeof(int));
        *pSearchViewItem = (int)find_pos - bomLen;
        pSearchViewItem++;
        find_pos += searchStrLen;
        find_count++;
    }

    return find_count;
}

void FileContentSearchApp::CacheSearchFile(const std::string &path, int occureCount)
{
    if (path.length() >= 4096) {
        return;
    }

    int len = _contentPosArray.GetLength() + sizeof(ContentSearchFile) - sizeof(int);

    auto *p = (ContentSearchFile *)_searchResultCache->GetNoCopyBlockPtr(len);
    while (p == nullptr && !base::App::exitApp) {
        if (_isExitProc && _isExitProc->load())
        {
            return;
        }
        Sleep(15);
        p = (ContentSearchFile *)_searchResultCache->GetNoCopyBlockPtr(len);
    }

    if (p) {
        p->type   = SAERCHREPLACE_FILE_START;
        p->posLen = occureCount;
        memcpy(p->path, path.data(), path.length());
        p->path[path.length()] = 0;
        memcpy(p->pos, _contentPosArray._pAddress, _contentPosArray.GetLength());
        _searchResultCache->WriteNoCopyBlockPtr(len);
    }
}

void FileContentSearchApp::CacheSearchLine(int occurOffset, int occurCount, int displayStart,
    const unsigned char *data, int len)
{
    int bufferLen = sizeof(ContentSearchLine) + len;
    auto *p       = (ContentSearchLine *)_searchResultCache->GetNoCopyBlockPtr(bufferLen);

    while (p == nullptr && !base::App::exitApp) {
        Sleep(15);
        p = (ContentSearchLine *)_searchResultCache->GetNoCopyBlockPtr(bufferLen);
    }

    if (p) {
        p->type         = SAERCHREPLACE_FILE_DATA;
        p->occureOffset = occurOffset;
        p->count        = occurCount;
        p->dispayOffset = displayStart;
        memcpy(p->text, data, len);
        p->text[len] = 0; //make \0 end
        _searchResultCache->WriteNoCopyBlockPtr(bufferLen);
    }
}

void FileContentSearchApp::GetSearchAppContext(TextDrawContext &drawContext)
{
    auto searchApp = dynamic_cast<FileContentSearchApp *>(
        AppImpl::Singleton().GetSpecialApp(EditorAppType_FileContentSearch));
    if (nullptr == searchApp) {
        return;
    }

    auto it = searchApp->_searchFileResults.find(drawContext._editorModel->GetFilePath());
    if (it != searchApp->_searchFileResults.end()) {
        if (nullptr == drawContext.searchAppContext) {
            drawContext.searchAppContext = std::make_unique<editor_app::SearchAppContext>();
        }
        editor_app::SearchAppContext *tmp = drawContext.searchAppContext.get();
        tmp->currentViewPos               = 0;
        tmp->fileContentRes               = it->second;
        drawContext.contentSearchApp      = searchApp;
    }
}

intptr_t FileContentSearchApp::Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas)
{
    switch (cmd)
    {
    case EditorAppCmd_GotoSearchOccurPos: {
        auto app = std::any_cast<BaseApp*>(notifyParas.paras[0]);
        GotoSearchOccurPos(dynamic_cast<EditorApp*>(app), (int)notifyParas.iv);
    } break;
    default:
        break;
    }
    return 0;
}
} // namespace editor_app