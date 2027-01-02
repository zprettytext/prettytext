#include "stdafx.h"
#include "../../../../../../external/contour/src/termdll/ITerminal.h"
#include "CmdBuffer.h"
#include "PrettyUtils/base/common/ProcessHelper.h"
#include "CmdApp.h"
#include "editor/utils/EditorAppUtils.h"
namespace editor_app {
#define  LOCAL_SYNC_INTERVAL (60 * 1000) // 1 minute
#define  LOCAL_SYNC_ACCESS_INTERVAL (5 * 1000) // 5 seconds

    CmdLineExtAttri* CmdBuffer::GetLineExtAttri(int lineNum)
    {
        auto it = _lineExtAttriMap.find(lineNum);
        return it != _lineExtAttriMap.end() ? &it->second : nullptr;
    }

    CmdLineExtAttri& CmdBuffer::GetOrCreateLineExtAttri(int lineNum)
    {
        return _lineExtAttriMap[lineNum];
    }

    void CmdBuffer::FreeLineExtAttri(int lineNum, editor_model::TextLineTrait* pTrait)
    {
        auto it = _lineExtAttriMap.find(lineNum);
        if (it != _lineExtAttriMap.end()) {
            if (it->second.colorAttri) {
                pTrait->_pMemPool->free_buffer(it->second.colorAttri);
            }
            _lineExtAttriMap.erase(it);
        }
    }

    bool CmdBuffer::HasLineExtAttri(int lineNum) const
    {
        return _lineExtAttriMap.find(lineNum) != _lineExtAttriMap.end();
    }

    void CmdBuffer::RemoveLineExtAttriRange(int startLine, int endLine)
    {
        if (startLine > endLine) {
            return;
        }

        int shift = endLine - startLine + 1;
        auto pTrait = _app->GetEditModel()->GetLineTrait();
        std::unordered_map<int, CmdLineExtAttri> adjusted;
        adjusted.reserve(_lineExtAttriMap.size());
        for (auto& entry : _lineExtAttriMap) {
            if (entry.first >= startLine && entry.first <= endLine) {
                if (entry.second.colorAttri) {
                    pTrait->_pMemPool->free_buffer(entry.second.colorAttri);
                }
                continue;
            }
            int newLineNum = entry.first > endLine ? entry.first - shift : entry.first;
            adjusted[newLineNum] = std::move(entry.second);
        }
        _lineExtAttriMap = std::move(adjusted);
    }

    namespace {
        // One console line saved across a pool rebuild.
        struct SavedConsoleLine {
            std::string                text;                  // line text (no prefix)
            std::string                prefix;                // head pad bytes (p_cmd_line_pre_item)
            std::vector<CmdColorAttri> colors;
            std::vector<unsigned>      gcEntries;             // packed CmdGcAttri entries
            bool                       visible      = true;
            bool                       comboPreLine = false;
            bool                       hasPrefix    = false;
        };
    }

    int CmdBuffer::CompactFromLine(int keepFromLine)
    {
        auto* pModel = _app ? _app->GetEditModel() : nullptr;
        if (nullptr == pModel || keepFromLine <= 0) {
            return -1;
        }

        const int totalLines = pModel->GetLines();
        if (keepFromLine >= totalLines) {
            return -1;
        }

        editor_model::TextLineTrait* pTrait = pModel->GetLineTrait();
        if (nullptr == pTrait || nullptr == pTrait->_pMemPool) {
            return -1;
        }
        const int pad = pTrait->_len_head_pad;
        if (pad < 0 || pad > 64) {
            return -1; // unexpected line layout, keep the regular delete path
        }

        const int keptLines = totalLines - keepFromLine;
        std::vector<SavedConsoleLine> saved(keptLines);

        // Everything below is about to be released with the old pool, so copy the
        // per-line data out first: text, the console prefix, the colors and the
        // double-width markers.
        editor_model::TextLine line(pModel);
        if (!line.GotoLine(keepFromLine, false)) {
            return -1;
        }
        for (int i = 0; i < keptLines; ++i) {
            if (!line.IsValid()) {
                return -1;
            }

            SavedConsoleLine& dst = saved[i];
            const int textLen     = line.GetLength();
            const unsigned char* text = line.Buffer();
            if (textLen > 0 && nullptr == text) {
                return -1;
            }
            if (textLen > 0) {
                dst.text.assign(reinterpret_cast<const char*>(text), textLen);
            }

            // RawBuffer() is the block start (prefix included) for lines that own
            // a block; blank lines from NewFile()/AppendLines() have none.
            const bool hasBlock = line.IsBufLine() || line.LineInfo()._line_data != nullptr;
            if (hasBlock && pad > 0) {
                dst.prefix.assign(reinterpret_cast<const char*>(line.RawBuffer()), pad);
                dst.hasPrefix = true;
            }
            dst.visible      = line.IsVisiable();
            dst.comboPreLine = line.IsComboPreLine();

            if (auto* ext = GetLineExtAttri(keepFromLine + i)) {
                if (nullptr != ext->colorAttri && ext->colorCount > 0) {
                    dst.colors.assign(ext->colorAttri, ext->colorAttri + ext->colorCount);
                }
            }
            if (auto* gc = line.GetGcAttri()) {
                if (gc->count > 0) {
                    dst.gcEntries.assign(gc->gc, gc->gc + gc->count);
                }
            }

            if ((i + 1) < keptLines && !line.NextLine()) {
                return -1;
            }
        }

        // The attribute map points into the pool that is going away.
        _lineExtAttriMap.clear();

        // Reset() releases every pool page (VirtualFree), the tree and the modify
        // records; the lines are then rebuilt in a brand new pool.
        pModel->Reset();
        pModel->NewFile();
        if (keptLines > 1) {
            // Console lines do not carry their line break in the text, so create
            // them without the "append a newline" behaviour.
            pModel->AppendLines(keptLines - 1, false);
        }

        int totalBytes = 0;
        for (int i = 0; i < keptLines; ++i) {
            const SavedConsoleLine& src = saved[i];
            editor_model::TextLine tl(pModel);
            if (!tl.GotoLine(i, false)) {
                break;
            }

            if (src.text.empty()) {
                // Give even a blank line its own prefix block: RawBuffer() would
                // otherwise fall back to the shared empty-line buffer and the
                // console prefix write would land in that global buffer.
                tl.Init(0);
            }
            else {
                tl.SetText(reinterpret_cast<const unsigned char*>(src.text.data()), (int)src.text.size());
            }

            if (src.hasPrefix) {
                unsigned char* raw = tl.RawBuffer();
                if (nullptr != raw && !tl.IsBufLine() && nullptr != tl.LineInfo()._line_data) {
                    memcpy(raw, src.prefix.data(), src.prefix.size());
                }
            }
            tl.SetVisiable(src.visible);
            tl.SetStatus(TEXTLINE_STATE_ComboPreLine, src.comboPreLine ? TRUE : FALSE);

            if (!src.colors.empty()) {
                const int bytes = (int)(src.colors.size() * sizeof(CmdColorAttri));
                auto* p = (CmdColorAttri*)pTrait->_pMemPool->malloc_buffer(bytes);
                if (nullptr != p) {
                    memcpy(p, src.colors.data(), bytes);
                    auto& ext      = GetOrCreateLineExtAttri(i);
                    ext.colorAttri = p;
                    ext.colorCount = (int)src.colors.size();
                }
            }

            if (!src.gcEntries.empty()) {
                if (auto* gc = tl.CheckGetGcAttri((int)src.gcEntries.size())) {
                    gc->count = (int)src.gcEntries.size();
                    memcpy(gc->gc, src.gcEntries.data(), src.gcEntries.size() * sizeof(unsigned));
                }
            }

            totalBytes += (int)src.text.size();
        }

        // Reset() cleared the size; restore it for the status bar.
        pModel->ChangeFileSize(totalBytes - pModel->GetFileSize());

        if (pModel->GetLines() != keptLines) {
            LOG(ERROR) << "CompactFromLine: rebuilt " << pModel->GetLines() << " of " << keptLines << " lines";
        }
        return pModel->GetLines();
    }

    void CmdBuffer::SyncGitLocal()
    {
        if (!_branchInfo || _branchInfo->inSyncLocal)
        {
            return;
        }
        int64_t nowtick = GetTickCount64();
        if (nowtick - _branchInfo->localSyncTime < LOCAL_SYNC_INTERVAL)
        {
            return;
        }
        if (nowtick - _branchInfo->lastAccessTime > LOCAL_SYNC_ACCESS_INTERVAL)
        {
            return;
        }
        _branchInfo->localSyncTime = nowtick;
        int64_t id = _app->GetId();

        _branchInfo->inSyncLocal = true;
        GitBranchInfo* copyGitInfo = new GitBranchInfo(*_branchInfo);
        TaskManager::Singleton().PostWorkerTask([copyGitInfo, id] {
            bool success = false;
            do
            {
                ProcessHelper processHelper;
                ZwStringA cmd;
                std::string stdOutText;
                std::string stdErrText;

                cmd.Format("git -C \"%s\"  st -b --porcelain=v1 ", ZW_W2UTF(copyGitInfo->repoPath).c_str());
                processHelper.SetCommand(ZW_UTF2W(cmd).c_str());
                stdOutText = processHelper.CreateChildProcessGetStdOut(stdErrText);
                //LOG(INFO) << "cmd: " << cmd.StdString() << " exit: " << processHelper._exitCode;
                if (processHelper._exitCode != 0)
                {
                    break;
                }

                FILETIME headTime = { 0 };
                const BOOL headReadable = GetFileUpdateTime(copyGitInfo->headPath.c_str(), headTime);
                const std::string currentBranch = GetGitBranchName(copyGitInfo->headPath);
                if (!headReadable || currentBranch != copyGitInfo->branchName.StdString() ||
                    CompareFileTime(&headTime, &copyGitInfo->writeTime) != 0)
                {
                    if (headReadable && currentBranch.empty())
                    {
                        TaskManager::Singleton().PostUITask([id, repoPath = copyGitInfo->repoPath,
                                                             headPath = copyGitInfo->headPath]() {
                            auto app = dynamic_cast<CmdApp*>(AppImpl::Singleton().FindEditApp(id));
                            if (app != nullptr)
                            {
                                app->GetCmdBuffer().ClearGitBranchInfo(repoPath, headPath);
                            }
                        });
                    }
                    break;
                }

                int ahead = 0;
                int behind = 0;
                bool hasLocalModify = false;
                success = true;
                std::istringstream statusStream(stdOutText);
                std::string statusLine;
                while (std::getline(statusStream, statusLine))
                {
                    if (!statusLine.empty() && statusLine.back() == '\r')
                    {
                        statusLine.pop_back();
                    }
                    if (statusLine.empty())
                    {
                        continue;
                    }
                    if (statusLine.compare(0, 2, "##") == 0)
                    {
                        size_t aheadPos = statusLine.find("ahead ");
                        if (aheadPos != std::string::npos) {
                            std::istringstream aheadStream(statusLine.substr(aheadPos + 6));
                            aheadStream >> ahead;
                        }
                        size_t behindPos = statusLine.find("behind ");
                        if (behindPos != std::string::npos) {
                            std::istringstream behindStream(statusLine.substr(behindPos + 7));
                            behindStream >> behind;
                        }
                    }
                    else
                    {
                        hasLocalModify = true;
                    }
                }
                copyGitInfo->ahead = ahead;
                copyGitInfo->behind = behind;
                copyGitInfo->hasLocalModify = hasLocalModify;
                copyGitInfo->formatBranchName.Format(L"[%s-↑%d:↓%d]", ZW_UTF2W(copyGitInfo->branchName).c_str(), ahead, behind);
              
                TaskManager::Singleton().PostUITask([copyGitInfo, id]() {
                    auto app = dynamic_cast<CmdApp*>(AppImpl::Singleton().FindEditApp(id));
                    if (app == nullptr)
                    {
                        delete copyGitInfo;
                        return;
                    }
                    app->GetCmdBuffer().ReplaceBranchName(copyGitInfo);
                    delete copyGitInfo;
                 });
            } while (0);

            if (!success)
            {
                delete copyGitInfo;
                TaskManager::Singleton().PostUITask([id]() {
                    auto app = dynamic_cast<CmdApp*>(AppImpl::Singleton().FindEditApp(id));
                    if (app != nullptr)
                    {
                        app->GetCmdBuffer().ResetGitLocalSync();
                    }
                 });
            }
        });
     
    }

    void SyncRemoteBranch(GitBranchInfo& gitInfo, bool forceSync)
    {
        /*int64_t nowtick = GetTickCount64();

        if (nowtick - gitInfo.lastRemoteSyncTime > 15 * 1000 || forceSync)
        {
          gitInfo.lastRemoteSyncTime = nowtick;
          if (gitInfo.inSyncRemote)
          {
            return;
          }

          bool needSync = false;
          ZwAppViewAdmin::SingleInstance().IterateALlEditorView([&gitInfo, &needSync](ZwEditorView* view) {
            if (view->_pModel->_pApplication->GetAppType() == EditorApp_CMD)
            {
              ZwEditorCmdView* cmdView = (ZwEditorCmdView*)view;
              if (cmdView->GetCommandBuffer().GetCurrentRepoPath() == gitInfo.repoPath)
              {
                needSync = true;
                return false;
              }
            }
            return true;
            });

          if (!needSync)
          {
            return;
          }

          gitInfo.inSyncRemote = true;
          GitBranchInfo* copyGitInfo = new GitBranchInfo(gitInfo);
          base::App::GetInstance()->PostTaskToBackendThread([copyGitInfo, &gitInfo]() {
            bool isSuccess = false;
            do
            {
              ZwStringA cmd;
              cmd.Format("git -C \"%s\" fetch origin ", ZW_W2UTF(gitInfo.repoPath).c_str());
              cmd += copyGitInfo->branchName;
              ProcessHelper processHelper;

              processHelper.SetCommand(ZW_UTF2W(cmd).c_str());

              std::string stdOutText;
              std::string stdErrText;

              stdOutText = processHelper.CreateChildProcessGetStdOut(stdErrText);
              LOG(INFO) << "cmd: " << cmd.StdString() << "\nexit: " << processHelper._exitCode;

              cmd.Format("git -C \"%s\"  st -b --porcelain=v1 ", ZW_W2UTF(gitInfo.repoPath).c_str());
              processHelper.SetCommand(ZW_UTF2W(cmd).c_str());
              stdOutText = processHelper.CreateChildProcessGetStdOut(stdErrText);
              LOG(INFO) << "cmd: " << cmd.StdString() << "\nexit: " << processHelper._exitCode;
              if (processHelper._exitCode != 0)
              {
                break;
              }

              int ahead = 0;
              int behind = 0;

              size_t aheadPos = stdOutText.find("ahead");
              if (aheadPos != std::string::npos) {
                std::istringstream aheadStream(stdOutText.substr(aheadPos + 6));
                aheadStream >> ahead;
              }
              copyGitInfo->ahead = ahead;

              size_t behindPos = stdOutText.find("behind");
              if (behindPos != std::string::npos) {
                std::istringstream behindStream(stdOutText.substr(behindPos + 7));
                behindStream >> behind;
              }
              copyGitInfo->behind = behind;
              int unKnow = std::count(stdOutText.begin(), stdOutText.end(), '?');
              int newLine = std::count(stdOutText.begin(), stdOutText.end(), '\n');
              copyGitInfo->hasLocalModify = (newLine > unKnow / 2 + 1);

              copyGitInfo->formatBranchName.Format("[%s-%d:%d]", copyGitInfo->branchName.c_str(), ahead, behind);
              if (copyGitInfo->formatBranchName == gitInfo.formatBranchName && copyGitInfo->hasLocalModify == gitInfo.hasLocalModify)
              {
                break;
              }

              isSuccess = true;
              base::App::GetInstance()->PostTaskToUIThread([copyGitInfo, &gitInfo]() {
                ZwAppViewAdmin::SingleInstance().IterateALlEditorView([copyGitInfo, &gitInfo](ZwEditorView* view) {

                  if (view->_pModel->_pApplication->GetAppType() == EditorApp_CMD)
                  {
                    ZwEditorCmdView* cmdVIew = (ZwEditorCmdView*)view;
                    if (cmdVIew->GetCommandBuffer().GetCurrentRepoPath() == copyGitInfo->repoPath)
                    {
                      cmdVIew->GetCommandBuffer().ReplaceBranchName(gitInfo.formatBranchName, *copyGitInfo);
                    }
                  }
                  return true;
                  });

                gitInfo = *copyGitInfo;
                gitInfo.inSyncRemote = false;
                delete copyGitInfo;
                });
            } while (0);

            if (!isSuccess)
            {
              gitInfo.inSyncRemote = false;
              delete copyGitInfo;
            }
            });

        }*/
    }

    /*void CmdBuffer::UpdatePath2Branch()
    {
        if (!ZwBaseGetGlobalData()->GetIsAppActive())
        {
            return;
        }

        for (auto& it : _path2Branch)
        {
            if (!it.second.headPath.empty())
            {
                if (!IsFileModify(it.second.headPath.c_str(), it.second.writeTime))
                {
                    SyncRemoteBranch(it.second, false);
                    continue;
                }

                it.second.branchName = GetGitBranchName(it.second.headPath);
                std::string oldBranchName = it.second.branchName;
                it.second.formatBranchName.Format("[%s %d:%d]", it.second.branchName.c_str(), it.second.ahead, it.second.behind);
                SyncRemoteBranch(it.second, true);
            }
        }
    }*/

    void CmdBuffer::AddBufferLine(const ConsoleBufferLine* bufferLine, const ConsoleBufferLineAttri* lineAttri, int attriCount,
                                   const uint8_t* gcAttri, uint32_t gcCount)
    {
        int buffer_line = bufferLine->number - _clearLines;

        auto pModel = _app->GetEditModel();
        editor_model::TextLineTrait* pTrait = _app->GetEditModel()->GetLineTrait();

        editor_model::TextLine text_line(pModel);
        if (!GetLineByNumber(buffer_line, text_line))
        {
            return;
        }

        int lineNum = text_line.GetLineNumber();
        auto* ext = GetLineExtAttri(lineNum);
        if (ext && ext->colorAttri) {
            pTrait->_pMemPool->free_buffer(ext->colorAttri);
            ext->colorAttri = nullptr;
            ext->colorCount = 0;
        }

        // Delete old gcAttri ex line item (now stored on the buffer line)
        text_line.DeleteCommonExLineItem(TEXT_LINE_EX_GCATTRI);

        text_line.SetStatus(TEXTLINE_STATE_ComboPreLine, FALSE);
        pModel->ChangeFileSize(bufferLine->lineLength - text_line.GetLength());
        text_line.SetText((const unsigned char*)bufferLine->data, bufferLine->lineLength);

        CMD_BUFFER_INFO(text_line.RawBuffer())->line_str_len = bufferLine->lineLength;
        CMD_BUFFER_INFO(text_line.RawBuffer())->trait = bufferLine->attri;

        // Store only width==2 gc entries (each byte: high nibble=display width, low nibble=cp count)
        int w2Count = 0;
        if (gcCount > 0 && gcAttri != nullptr) {
            for (uint32_t i = 0; i < gcCount; i++) {
                if ((gcAttri[i] >> 4) == 2)
                    w2Count++;
            }
        }
        if (w2Count > 0) {
            auto p = text_line.CheckGetGcAttri(w2Count);
            if (p)
            {
                p->count          = w2Count;
                auto *entries     = (CmdGcAttri *)(p->gc);
                int dst           = 0;
                uint32_t colIndex = 0;
                for (uint32_t i = 0; i < gcCount; i++) {
                    uint8_t w = gcAttri[i] >> 4;
                    if (w == 2) {
                        entries[dst].index = colIndex;
                        entries[dst].width = 2;
                        dst++;
                    }
                    if (w > 0)
                        colIndex++;
                }
            }
        }
        AddBufferLineAttri(lineAttri, attriCount, text_line);
        text_line.RegenHttplinkInfo();
    }

    void CmdBuffer::AddBufferLineAttri(const ConsoleBufferLineAttri* lineAttri, int attriCount, editor_model::TextLine& line_info)
    {
        editor_model::TextLineTrait* pTrait = _app->GetEditModel()->GetLineTrait();
        int lineNum = line_info.GetLineNumber();
       

        std::vector<CmdColorAttri> colorAttris;
        if (nullptr == lineAttri || 0 == attriCount)
        {
            AddGitBranchToLine(line_info, colorAttris);
            if (!colorAttris.empty())
            {
                auto* p = (CmdColorAttri*)pTrait->_pMemPool->malloc_buffer(colorAttris.size() * sizeof(CmdColorAttri));
                memcpy(p, colorAttris.data(), colorAttris.size() * sizeof(CmdColorAttri));
                auto& ext2 = GetOrCreateLineExtAttri(lineNum);
                ext2.colorAttri = p;
                ext2.colorCount = (int)colorAttris.size();
            }
            return;
        }
        
        for (int i = 0; i < attriCount; i++) {
            if (lineAttri->length == 0)
            {
                lineAttri++;
                continue;
            }
            CmdColorAttri colorAttri;
            colorAttri.offset = lineAttri->offset;
            colorAttri.len = lineAttri->length;
            colorAttri.fgColor = lineAttri->fgColor;
            colorAttri.bgColor = lineAttri->bgColor;
            colorAttris.emplace_back(colorAttri);
            lineAttri++;
        }

        AddGitBranchToLine(line_info, colorAttris);
        attriCount = colorAttris.size();
        auto* p = (CmdColorAttri*)pTrait->_pMemPool->malloc_buffer(attriCount * sizeof(CmdColorAttri));
        memcpy(p, colorAttris.data(), attriCount * sizeof(CmdColorAttri));
        auto& ext2 = GetOrCreateLineExtAttri(lineNum);
        ext2.colorAttri = p;
        ext2.colorCount = attriCount;
    }

    bool CmdBuffer::GetLineByNumber(int line_number, editor_model::TextLine& line_info)
    {
        auto pModel = _app->GetEditModel();
        //LOG(INFO) << __FUNCTION__ << "line_number: " << line_number;
        if (line_number >= pModel->GetLines()) {
            int addlines = line_number - pModel->GetLines() + 1;

            pModel->AppendLines(addlines);
            editor_model::TextLine start_line(pModel);
            start_line.GotoLine(pModel->GetLines() - addlines, false);

            for (int i = addlines; i > 0; i--) {
                start_line.NextLine();
                CMD_BUFFER_INFO(start_line.RawBuffer())->line_str_len = 1;
            }
            line_info = start_line;
        }
        else if (line_number < 0) {
            int add_line = -line_number;
            pModel->AppendLinesBeforeBegin(add_line, true);

            editor_model::TextLine start_line(pModel);
            start_line.GotoLine(add_line - 1, false);
            for (int i = 0; i < add_line; i++) {
                CMD_BUFFER_INFO(start_line.RawBuffer())->line_str_len = 1;
            }
            line_info = start_line;
            _clearLines -= add_line;
            LOG(INFO) << __FUNCTION__ << "line_number: " << line_number << " _buffer_offset: " << _clearLines;
            return false;
        }
        else {
            line_info.GotoLine(line_number, false);
            
        }
        return true;
    }

    void CmdBuffer::OnIdle(int64_t idleCnt)
    {
        SyncGitLocal();
    }

    void CmdBuffer::ResetGitLocalSync()
    {
        if (_branchInfo)
        {
            _branchInfo->inSyncLocal = false;
        }
    }

    void CmdBuffer::ClearGitBranchInfo(const ZwStringW& repoPath, const ZwStringW& headPath)
    {
        if (_branchInfo && _branchInfo->repoPath == repoPath && _branchInfo->headPath == headPath)
        {
            _branchInfo.reset();
        }
    }

    void CmdBuffer::AdjustGitBranchCaretPos()
    {   
        if (_app->GetEditModel()->GetStatus().GetStatus(ZwModel_Attri_InAltBuffer))
        {
            return;
        }

        auto pModel = _app->GetEditModel();
        editor_model::TextLine textLine(pModel);
        if (!GetLineByNumber(_ptCaret.y, textLine))
        {
            return;
        }
        
        auto* ext = GetLineExtAttri(_ptCaret.y);
        CmdColorAttri *colorAttri = ext ? ext->colorAttri : nullptr;
        if (!colorAttri) {
            return;
        }

        int attiCount = ext->colorCount;
        while (TRUE) {
            if (colorAttri->flags & ColorAttri_GitBranch)
            {
                if (_ptCaret.x >= colorAttri->offset)
                {
                    _ptCaret.x += colorAttri->len;
                }
                break;
            }
            if (!--attiCount) {
                break;
            }
            colorAttri++;
        }
    }

    void CmdBuffer::AddGitBranchToLine(editor_model::TextLine& textLine, std::vector<CmdColorAttri>& colorAttris)
    {
        if (_app->GetEditModel()->GetStatus().GetStatus(ZwModel_Attri_InAltBuffer))
        {
            return;
        }   

        unsigned char* lineData = textLine.Buffer();
        int lineLen = textLine.GetLength();
        int start = -1;
        const auto isDriveLetter = [](unsigned char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        };

        if (lineLen >= 3 && isDriveLetter(lineData[0]) && lineData[1] == ':' && lineData[2] == '\\')
        {
          start = 0;
        }
        else if (lineLen >= 6 && lineData[0] == 'P' && lineData[1] == 'S' && lineData[2] == ' ' &&
                 isDriveLetter(lineData[3]) && lineData[4] == ':' && lineData[5] == '\\')
        {
          start = 3;
        }

        if (start >= 0)
        {
            for (int i = 2; i < lineLen; i++)
            {
                if (lineData[i] == '>')
                {
                    if (lineData[i - 1] == ']')
                    {
                        break;
                    }
                    // Cheap guard first: skip the idle scan entirely when
                    // there is no command waiting to be injected.
                    if (nullptr != _app && _app->HasPendingInitialCommand()) {
                        // An idle prompt (no command typed yet) is the safest
                        // moment to inject: PSReadLine has finished init and
                        // will not discard the input.
                        bool idle = true;
                        for (int j = i + 1; j < lineLen; ++j) {
                            if (lineData[j] != ' ' && lineData[j] != '\t') {
                                idle = false;
                                break;
                            }
                        }
                        if (idle) {
                            _app->OnPromptDetected();
                        }
                    }
                    ZwStringW pathA(ZW_UTF2W2((char*)lineData + start, i - start));

                    if (GetPathBranchInfo(pathA) && _branchInfo)
                    {
                        _branchInfo->localSyncTime = GetTickCount64() - LOCAL_SYNC_INTERVAL + 500;
                        ZwStringA branchName = ZW_W2UTF(_branchInfo->formatBranchName);
                        int chOffset = utf8_ch_number(lineData, i);
                        int tokenLen = utf8_ch_number((const unsigned char*)branchName.c_str(), (int)branchName.length());
                        textLine.Insert((unsigned char*)branchName.c_str(), i, (int)branchName.length());
                        CMD_BUFFER_INFO(textLine.RawBuffer())->trait |= ConsoleBufferLine_HasGitBranchInfo;
                        CMD_BUFFER_INFO(textLine.RawBuffer())->line_str_len += (int)branchName.length();
                        AddGitBranchColorInfo(chOffset, tokenLen, colorAttris);

                        // Shift gcAttri indices for entries after the insertion point
                        auto* gcData = textLine.GetGcAttri();
                        if (gcData) {
                            auto* entries = (CmdGcAttri*)(gcData->gc);
                            for (int j = 0; j < gcData->count; j++) {
                                if (entries[j].index >= chOffset) {
                                    entries[j].index += tokenLen;
                                }
                            }
                        }
                        break;
                    }
                }
            }
        }
    }

    bool CmdBuffer::GetPathBranchInfo(const ZwStringW& pathA)
    {
        int64_t nowtick = GetTickCount64();
        if (_branchInfo)
        {
            auto it = std::find(_branchInfo->srcPaths.begin(), _branchInfo->srcPaths.end(), pathA);
            if (it != _branchInfo->srcPaths.end())
            {
                if (nowtick - _branchInfo->branchSyncTime > 1000)
                {
                    FILETIME oldFileTime = { 0 };
                    if (!GetFileUpdateTime(_branchInfo->headPath.c_str(), oldFileTime)
                        || CompareFileTime(&oldFileTime, &_branchInfo->writeTime) != 0) {
                        std::unique_ptr<GitBranchInfo> checkInfo;
                        if (GetGitRepoFromPath(pathA, checkInfo)) {
                            _branchInfo->branchName = checkInfo->branchName;
                            _branchInfo->writeTime = checkInfo->writeTime;
                            _branchInfo->headPath = checkInfo->headPath;
                            _branchInfo->formatBranchName.Format(L"[%s-↑%d:↓%d]",
                                ZW_UTF2W(_branchInfo->branchName).c_str(),
                                _branchInfo->ahead, _branchInfo->behind);
                        }
                        else
                        {
                            _branchInfo.reset();
                            return false;
                        }
                    }
                }
                _branchInfo->lastAccessTime = nowtick;
                _branchInfo->branchSyncTime = nowtick;
                return true;
            }
            else
            {
                std::unique_ptr<GitBranchInfo> checkInfo;
                if (GetGitRepoFromPathCached(pathA, checkInfo))
                {
                    if (checkInfo->repoPath == _branchInfo->repoPath)
                    {
                        _branchInfo->srcPaths.push_back(pathA);
                        _branchInfo->branchName = checkInfo->branchName;
                        _branchInfo->writeTime = checkInfo->writeTime;
                        _branchInfo->formatBranchName.Format(L"[%s-↑%d:↓%d]",
                            ZW_UTF2W(_branchInfo->branchName).c_str(), _branchInfo->ahead, _branchInfo->behind);
                    }
                    else
                    {
                        _branchInfo = std::move(checkInfo);
                    }
                    _branchInfo->lastAccessTime = nowtick;
                    return true;
                }
                return false;
            }
        }

        bool ret = GetGitRepoFromPathCached(pathA, _branchInfo);
        if (_branchInfo)
        {
            _branchInfo->lastAccessTime = nowtick;
        }
        return ret;
    }

    void CmdBuffer::AddGitBranchColorInfo(int chOffset, int tokenLen, std::vector<CmdColorAttri>& colorAttris)
    {
        if (!_branchInfo)
        {
            return;
        }

        CmdColorAttri colorAttri;
        colorAttri.len = tokenLen;
        colorAttri.offset = chOffset;
        colorAttri.flags  = ColorAttri_GitBranch;
        colorAttri.bgColor = _app->GetEditView()->_theme->Get(pretty_theme::ColorId::EditorBack);

        if (_branchInfo->hasLocalModify)
        {
            colorAttri.fgColor = 0xff0000ff;
        }
        else if (_branchInfo->behind != 0 || _branchInfo->ahead != 0)
        {
            colorAttri.fgColor = 0xff00ffd7;
        }
        else
        {
            colorAttri.fgColor = 0xff00af00;
        }

        bool inserted = false;
        for (auto it = colorAttris.begin(); it != colorAttris.end(); it++)
        {
            if (chOffset <= it->offset) {
                it = colorAttris.insert(it, colorAttri);
                for (auto it2 = it + 1; it2 != colorAttris.end(); it2++)
                {
                    it2->offset += tokenLen;
                }
                inserted = true;
                break;
            }
        }
        if (!inserted)
        {
            colorAttris.push_back(colorAttri);
        }
    }

    void CmdBuffer::EndProcessBuffer(const std::vector<ModifyLineTrait>& modfiyLines,int trimStartLine)
    {
        if (modfiyLines.empty()) {
            return;
        }
        auto pModel = _app->GetEditModel();
        editor_model::TextLineTrait* pTrait = pModel->GetLineTrait();

        if (trimStartLine > 0 && trimStartLine + 1 < _app->GetEditModel()->GetLines()) {
            std::unique_ptr<editor_model::AbstractObject> modifyGroup;
            modifyGroup.reset(_app->GetEditModel()->CreateModifyGroup());
            editor_model::TextModifyPara paras;
            paras.modifyType    = editor_model::TextModifyType_DeleteRegion;
            paras.ptStartRowCol = {0, trimStartLine+1};
            paras.ptEndRowCol   = {INT_MAX, _app->GetEditModel()->GetLines() - 1};
            _app->GetEditModel()->ModifyText(paras, modifyGroup.get());
        }

        //_ptCaret.y -= _clearLines; 

        editor_model::TextLine textLine(pModel);
        auto beginIt = modfiyLines.begin();
        auto endIt = modfiyLines.rbegin();
        int starModifytLine = beginIt->lineNumber - _clearLines;
        if (starModifytLine > 0)
        {
            starModifytLine--;
        }
        int endModifytLine = endIt->lineNumber - _clearLines;
        GetLineByNumber(starModifytLine, textLine);

        editor_model::LineWrapperHelp lineWrapperHelp(pModel, _app->GetEditView()->GetTextContentWidth());

        for (int i = starModifytLine; i <= endModifytLine; i++) {
            bool wrapperLine = (CMD_BUFFER_TRAIT(textLine.RawBuffer()) & ConsoleBufferLine_Attri_Wrapper);
            if (wrapperLine) {
                textLine.SetStatus(TEXTLINE_STATE_ComboPreLine, TRUE);
            }
            if ((CMD_BUFFER_TRAIT(textLine.RawBuffer()) & ConsoleBufferLine_HasGitBranchInfo)) {
                lineWrapperHelp.DoLineWrapper(textLine, true);
                //pModel->UpdateHScroll(starModifytLine, endModifytLine);
            }
            if (!textLine.NextLine())
            {
                break;
            }
        }
    }

    void CmdBuffer::ReplaceBranchName(const GitBranchInfo* copyGitInfo)
    {
        if (!_branchInfo)
        {
            return;
        }
        _branchInfo->inSyncLocal = false;

        if (!copyGitInfo)
        {
            return;
        }

        if (copyGitInfo->repoPath != _branchInfo->repoPath ||
            copyGitInfo->headPath != _branchInfo->headPath ||
            copyGitInfo->branchName != _branchInfo->branchName ||
            CompareFileTime(&copyGitInfo->writeTime, &_branchInfo->writeTime) != 0)
        {
            return;
        }

        if (copyGitInfo->formatBranchName == _branchInfo->formatBranchName && copyGitInfo->hasLocalModify == _branchInfo->hasLocalModify)
        {
            return;
        }

        auto pModel = _app->GetEditModel();

        editor_model::TextLine textLine(pModel);
        textLine.GetLastLine();

        ZwStringA oldBranchName = ZW_W2UTF(_branchInfo->formatBranchName);
        ZwStringA newBranchName = ZW_W2UTF(copyGitInfo->formatBranchName);
        int oldLen = utf8_ch_number((const unsigned char*)oldBranchName.c_str(), (int)oldBranchName.length());
        int newLen = utf8_ch_number((const unsigned char*)newBranchName.c_str(), (int)newBranchName.length());
        int delta = newLen - oldLen;

        ZwKmpSearch<unsigned char>kmpSearch;
        kmpSearch.SetPattern((unsigned char*)oldBranchName.c_str(), (int)oldBranchName.length(), FORWARD_SEARCH);

        while (textLine.IsValid())
        {
            if (textLine.IsVisiable()
                && (CMD_BUFFER_TRAIT(textLine.RawBuffer()) & ConsoleBufferLine_HasGitBranchInfo))
            {
                auto buffer = textLine.Buffer();
                auto pos = kmpSearch.Search(buffer, textLine.GetLength(), 0);
                if (pos >= 0)
                {
                    auto  col = utf8_ch_number(buffer, pos);
                    std::unique_ptr<editor_model::AbstractObject> modifyGroup;
                    modifyGroup.reset(pModel->CreateModifyGroup());

                    editor_model::TextModifyPara paras;
                    paras.modifyType = editor_model::TextModifyType_DeleteRegion;
                    paras.ptStartRowCol.y = textLine.GetLineNumber();
                    paras.ptStartRowCol.x = col;
                    paras.ptEndRowCol = paras.ptStartRowCol;
                    paras.ptEndRowCol.x = paras.ptStartRowCol.x + oldLen;
                    pModel->ModifyText(paras, modifyGroup.get());

                    editor_model::TextModifyPara paras2;
                    paras2.modifyType = editor_model::TextModifyType_Insert;
                    paras2.ptStartRowCol = paras.ptStartRowCol;
                    paras2.text = newBranchName;
                    pModel->ModifyText(paras2, modifyGroup.get());

                    if (_ptCaret.y == textLine.GetLineNumber())
                    {
                        UpdateCaretInfo updateCaretInfo;
                        updateCaretInfo.forceChange = TRUE;
                        _ptCaret.x += delta;
                        _app->GetEditView()->GetCaret().SetCaretLineCol(ZwPoint(_ptCaret), updateCaretInfo);
                    }

                    auto* ext = GetLineExtAttri(textLine.GetLineNumber());
                    CmdColorAttri* lineArr = ext ? ext->colorAttri : nullptr;
                    if (lineArr)
                    {
                        bool findGitColorAttri = false;
                        for (int i = 0; i < ext->colorCount; i++)
                        {
                            if (findGitColorAttri)
                            {
                                lineArr[i].offset += delta;
                            }

                            if (lineArr[i].flags & ColorAttri_GitBranch)
                            {
                                lineArr[i].len += delta;
                                if (copyGitInfo->hasLocalModify)
                                {
                                    lineArr[i].fgColor = 0xff0000ff;
                                }
                                else if (copyGitInfo->behind != 0 || copyGitInfo->ahead != 0)
                                {
                                    lineArr[i].fgColor = 0xff00ffd7;
                                }
                                else
                                {
                                    lineArr[i].fgColor = 0xff00af00;
                                }
                                findGitColorAttri = true;
                            }
                        }
                    }

                    // Shift gcAttri indices after the replaced branch name
                    if (delta != 0) {
                        auto* gcData = textLine.GetGcAttri();
                        if (gcData) {
                            auto* entries = (CmdGcAttri*)(gcData->gc);
                            for (int j = 0; j < gcData->count; j++) {
                                if (entries[j].index >= col + oldLen) {
                                    entries[j].index += delta;
                                }
                            }
                        }
                    }
                }
                break;
            }

            if (!textLine.PreVisableLine())
            {
                break;
            }
        }
        _branchInfo->hasLocalModify = copyGitInfo->hasLocalModify;
        _branchInfo->ahead = copyGitInfo->ahead;
        _branchInfo->behind = copyGitInfo->behind;
        _branchInfo->formatBranchName = copyGitInfo->formatBranchName;
    }
}