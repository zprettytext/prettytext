#include "stdafx.h"
#include <chrono>
#include "CmdApp.h"
#include "editor/draw/LineDrawer.h"
#include "editor/app/home/HomeRecent.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include "editor/utils/EditorAppUtils.h"
#include "AIPluginProtocol.h"
#include "editor/global/TaskbarBadge.h"
// GetNativeCanvas() returns a D2DCanvas*; the scroll chip switches the antialias
// mode of its render target for the rounded chip.
#include "elements/lib/host/windows/D2DCanvas.h"

namespace editor_app {
    std::vector<int> CmdApp::_sAppIndexs;

    // Maps one OSC 7501 state to the tab badge state (pi_plugin::PiState).
    static int32_t PiStateFromProgramState(const std::wstring& state)
    {
        using namespace pi_plugin;
        if (state == L"working") return PiState_Working;
        if (state == L"blocked") return PiState_Blocked;
        if (state == L"done")    return PiState_Done;
        if (state == L"error")   return PiState_Error;
        return PiState_Input;   // idle, stopped, unknown: waiting at the prompt
    }

    // Spinner glyphs a CLI draws in its window title while it works: the braille
    // block (CodeBuddy, Claude Code, Codex, ...) and the quarter circles. A static
    // marker such as the ✳ those tools show when idle is deliberately not here.
    static bool IsTitleSpinner(wchar_t ch)
    {
        return (ch >= 0x2800 && ch <= 0x28FF)     // braille patterns
            || (ch >= 0x25D0 && ch <= 0x25D3);    // ◐ ◑ ◒ ◓
    }

    static bool HasTitleSpinner(const std::wstring& title)
    {
        for (wchar_t ch : title)
        {
            if (IsTitleSpinner(ch))
            {
                return true;
            }
        }
        return false;
    }

    static std::string QuoteIfNeeded(const std::string& text)
    {
        if (text.empty() || text.front() == '"')
            return text;
        if (text.find(' ') == std::string::npos &&
            text.find('\t') == std::string::npos)
        {
            return text;
        }
        return "\"" + text + "\"";
    }

    CmdApp::CmdApp(view* _view) :EditorApp(_view), _blockBuffer(1024 * 1024 * 8)
    {
        _editorModel->SetPreLineLen(sizeof(editor_model::SearchLinePrefix));
        _editView->_viewAttri.SetStatus(EditorAppAttri_ReadOnly);
        _editView->_viewAttri.SetStatus(EditorAppAttri_NoExSpaceView);
        _editView->_viewAttri.UnSetStatus(EditorAppAttri_CutText | EditorAppAttri_ChangeCaret);

        _editorModel->GetStatus().UnSetStatus(ZwModel_Attri_RecordModify);
        _editorModel->GetLineTrait()->_len_head_pad = sizeof(p_cmd_line_pre_item);
        _editorModel->GetStatus().SetStatus(ZwModel_Attri_COPY_SKIP_HIDELINE | ZwModel_Attri_AutoWrapperByChar | ZwModel_Attri_AutoWrapper| ZwModel_Attri_Console);
         _editView->set_pre_scroll([this](point dir, point p) {
           if (GetEditModel()->GetStatus().GetStatus(ZwModel_Attri_InAltBuffer) && _terminal)
           {
                return true;
           }
           return false;
         });
         // The console's only overlay: the down-arrow chip that jumps back to the
         // bottom. EditorView paints it over the text and clips it to the view, so
         // it needs no layer of its own and cannot float over another tab.
         _editView->SetOverlayDrawCallback([this](context const& ctx) { DrawScrollChip(ctx); });
    }

    CmdApp::~CmdApp()
    {
        // Invalidate weak references and cancel the pending relayout timer
        // before tearing down anything: EditorView::set_region schedules a
        // delayed UI task that dereferences this CmdApp, and closing the tab
        // within that window used to let the timer run on a destroyed app.
        Cancel();
        TaskManager::Singleton().CancelDelayTask(_resizeConsoleTask);
        _resizeConsoleTask = -1;

        // Closing a tab (as opposed to quitting the whole app) never goes
        // through PrettyTextContainer::SaveAllConsoleSessions, so capture the
        // scene here. This must precede DestroyTerminal(): that call tears
        // down ConPTY and kills the long-running child we want to probe.
        {
            ConsoleSessionSnapshot snapshot;
            if (CaptureSessionState(snapshot) && snapshot.running_command) {
                EditorApp_SaveConsoleSession(snapshot);
            }
        }

        // Stop the reader thread before anything else: it may still deliver
        // buffered terminal callbacks (title/OSC output) while we tear down.
        _disConnect = true;
        if (_terminal)
        {
            _terminal->DestroyTerminal();
            _terminal = nullptr;
        }
        TaskManager::Singleton().UnRegistIdleTask(_idleTaskId); 
    }
    bool CmdApp::ShouldFollowOutput()
    {
        auto editView = GetEditView();
        if (!editView || editView->is_dragging_scroll_bar())
        {
            return false;
        }
        // Follow only while the view sits at the bottom. Scrolling up parks the
        // view until the user brings it back (the down-arrow chip, or scrolling
        // down again): nothing yanks it away on a timer any more.
        return editView->is_scrolled_to_bottom();
    }

    rect CmdApp::ScrollChipRegion()
    {
        auto editView = GetEditView();
        if (nullptr == editView)
        {
            return {};
        }

        constexpr double kSize   = 26.0;
        constexpr double kMargin = 12.0;
        const rect rc = editView->get_region();
        if (rc.width() < kSize + kMargin || rc.height() < kSize + kMargin)
        {
            return {};   // not measured yet, or the panel is too small for a chip
        }

        // Bottom-centre of the text area: the line marker column on the left and
        // the vertical scroll bar on the right are not part of the terminal grid.
        const double left   = rc.left + editView->GetFixLeftWidth();
        const double right  = rc.right - editView->GetScrollBarWidth();
        const double bottom = rc.bottom - kMargin;
        if (right - left < kSize)
        {
            return {};
        }

        const double cx = (left + right) * 0.5;
        return {cx - kSize * 0.5, bottom - kSize, cx + kSize * 0.5, bottom};
    }

    void CmdApp::DrawScrollChip(context const& ctx)
    {
        auto editView = GetEditView();
        // Nothing to jump to while the view already follows the output.
        if (nullptr == editView || editView->is_scrolled_to_bottom())
        {
            return;
        }

        const rect chip = ScrollChipRegion();
        if (chip.width() <= 0.0 || chip.height() <= 0.0)
        {
            return;
        }

        // The text pass draws aliased; the chip is a rounded shape, so give it
        // per-primitive anti-aliasing for its own primitives and restore after.
        auto* native = ctx.canvas.GetNativeCanvas();
        auto* rt     = native ? native->GetRenderTarget() : nullptr;
        if (rt)
        {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }

        ctx.canvas.SetColor(_chipHover ? rgba(84, 86, 90, 235) : rgba(56, 58, 62, 210));
        ctx.canvas.FillRoundRect(chip, static_cast<float>(chip.width() * 0.5));

        const double cx    = (chip.left + chip.right) * 0.5;
        const double cy    = (chip.top + chip.bottom) * 0.5;
        const double halfW = chip.width() * 0.24;
        const double halfH = chip.width() * 0.13;
        ctx.canvas.SetColor(_chipHover ? rgba(255, 255, 255, 255) : rgba(230, 230, 230, 255));
        ctx.canvas.BeginPath({cx - halfW, cy - halfH});
        ctx.canvas.AddLinePath({cx + halfW, cy - halfH});
        ctx.canvas.AddLinePath({cx, cy + halfH});
        ctx.canvas.EndPath();
        ctx.canvas.FillPath();
        ctx.canvas.DeletePath();

        if (rt)
        {
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        }
    }

    void CmdApp::ScrollToBottom()
    {
        auto editView = GetEditView();
        if (nullptr == editView)
        {
            return;
        }

        // Instant jump, no animation: the scroll position goes to its maximum.
        const double range = editView->GetVScrollRange();
        if (range > 0.0)
        {
            editView->SetVScroll(range);
        }

        // Browsing the scrollback hid the terminal cursor; put it back where the
        // program left it, otherwise the prompt looks dead until the next output.
        UpdateCaretInfo updateCaretInfo;
        updateCaretInfo.forceChange     = TRUE;
        updateCaretInfo.makeVisbale     = FALSE;   // the scroll is already at the bottom
        updateCaretInfo.updateStatusBar = false;
        editView->GetCaret().SetCaretLineCol(ZwPoint(_cmdBuffer._ptCaret), updateCaretInfo);
        editView->GetCaret().ShowCaret(_caretVisible);
        _chipHover = false;   // the chip is gone with the jump

        if (nullptr != GetView())
        {
            GetView()->refresh(*editView);
        }
    }

    void CmdApp::LoadSetting()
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

    bool CmdApp::Create(const EditorAppInitParas &paras)
    {
        SetAppType(paras._appType);
        
        _editorModel->NewFile();
        _editorModel->OnLoadData();
        _consoleAppIndex = paras._msgPara;
        _startupPath = paras._filePath;
        _initialCommand = paras._initialCommand;

        _hasUri = !(paras._flags & AppOpenFlags_DisableUri);
        _editView->_viewAttri.SetStatus(EditorAppAttri_ShowInBottom,paras._flags & AppOpenFlags_ShowBottom);
        LoadSetting();

        editor_model::TextLine text_line(_editorModel.get());
        text_line.GotoLine(0);
        text_line.SetText((const unsigned char*)" ", 1);
        CMD_BUFFER_INFO(text_line.RawBuffer())->line_str_len = 1;
        CMD_BUFFER_INFO(text_line.RawBuffer())->trait = 0;

        const auto& settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
        if (_sAppIndexs.empty()) {
            _sAppIndexs.resize(settingAppCmd.items.size());
            std::fill(_sAppIndexs.begin(), _sAppIndexs.end(), 0);
        }
        _isTopView              = !!paras._viewType;
        _appIndex               = ++_sAppIndexs[_consoleAppIndex];
        _title                  = std::wstring(ZW_UTF2W(settingAppCmd.items[_consoleAppIndex].name)) + L" - ";
        _title += std::to_wstring(_appIndex);
        _defaultTitle          = _title;
        telemetry::Telemetry::record_feature_usage("cmd_app",{{"name", settingAppCmd.items[_consoleAppIndex].name}});

        // WT_SESSION identifies this tab: the Home recent list keys one entry
        // per tab so two sessions in the same folder stay distinguishable. It
        // has to exist before that record is added; OnViewReady only hands it
        // to the terminal child.
        {
            GUID sessionGuid = {};
            if (SUCCEEDED(CoCreateGuid(&sessionGuid))) {
                wchar_t guidStr[39] = {};
                swprintf_s(guidStr, L"%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                           sessionGuid.Data1, sessionGuid.Data2, sessionGuid.Data3,
                           sessionGuid.Data4[0], sessionGuid.Data4[1], sessionGuid.Data4[2],
                           sessionGuid.Data4[3], sessionGuid.Data4[4], sessionGuid.Data4[5],
                           sessionGuid.Data4[6], sessionGuid.Data4[7]);
                _wtSession = guidStr;
            }
        }

        // Every terminal tab is a "recently opened" thing for the Home app: it
        // keeps one record per tab and directory, so a tab started in
        // D:\work\prettytext can be brought back to that folder and its scene.
        {
            const editor_model::NameValue& shell = settingAppCmd.items[_consoleAppIndex];
            HomeRecentStore::Singleton().AddCmd(_consoleAppIndex, shell.name, shell.value,
                                               ZW_W2UTF(_startupPath), std::string(), 0,
                                               ZW_W2UTF(_wtSession));
        }
        return true;
    }

    bool CmdApp::TokenizerLine(editor_app::TextDrawContext& drawContext)
    {
        for (int i = 0; i < drawContext.drawCharCount; i++) {
            drawContext._drawItemInfos[i].bgColor   = _defaultBgColor;
            drawContext._drawItemInfos[i].fgColor   = _defaultFgColor;
            drawContext._drawItemInfos[i].sem_color = ZWSYNTAX_ATTI_CUSTOM_COLOR;
        }

      
        auto* ext = _cmdBuffer.GetLineExtAttri(drawContext.logicLine.GetLineNumber());
        CmdColorAttri* colorAttri = ext ? ext->colorAttri : nullptr;
        if (!colorAttri) {
            return true;
        }
        int attiCount = ext->colorCount;
        int startCh = drawContext.iteror._chPos;
        int colorAttriIndex = 0;
        while (TRUE) {
            int start = colorAttri->offset - startCh;
            int len = start + colorAttri->len;
            if (len >= drawContext.drawCharCount)
            {
                len = drawContext.drawCharCount;
            }
            if (start < 0)
            {
                start = 0;
            }
            for (int i = start; i < len; i++)
            {
                drawContext._drawItemInfos[i].bgColor = colorAttri->bgColor;
                drawContext._drawItemInfos[i].fgColor = colorAttri->fgColor;
                drawContext._drawItemInfos[i].sem_color = ZWSYNTAX_ATTI_CUSTOM_COLOR;
            }

            if (++colorAttriIndex >= attiCount) {
                break;
            }
            colorAttri++;
        }

        return true;
    }

    bool CmdApp::click(context const& ctx, const mouse_button& btn, LinePointInfo& linePointInfo) 
    {
        auto editView = GetEditView();
        // The chip floats over the cells of the last rows but is not part of the
        // terminal grid: consume its clicks instead of reporting them to the
        // program. It is only there while the scrollback is scrolled up, so the
        // same spot must stay a normal terminal click at the bottom.
        if (btn.state == mouse_button::left && btn.down && nullptr != editView &&
            !editView->is_scrolled_to_bottom() && ScrollChipRegion().includes(btn.pos))
        {
            ScrollToBottom();
            return true;
        }
        if (!_terminal)
        {
            return false;
        }
        int col = 0;
        int row = 0;
        GetLineColInfo(linePointInfo, col, row);
        _terminal->TerminalSendMouseEvent(ctx.raw_msg->msg, ctx.raw_msg->wp, col, row, 0);

        if (btn.num_clicks < 2 || btn.state != mouse_button::left)
        {
            return false;
        }

        return false;
    }

    void CmdApp::OnIdle(int64_t idleCnt)
    {
        EditorApp::OnIdle(idleCnt);

        if(_hasBufferData.load())
        {
            _hasBufferData.store(false);
            OnRecvConsoleData();
        }
        _cmdBuffer.OnIdle(idleCnt);
    }

    // Animates the pi badge of the tab: the plugin only reports the state, the
    // frame is advanced here so no timer has to live on the plugin side.
    void CmdApp::AnimatePiBadge()
    {
        using namespace pi_plugin;
        constexpr uint64_t kFrameMs     = 400;
        constexpr uint64_t kTitleHoldMs = 1500;

        const uint64_t now = GetTickCount64();

        // The spinner was the only signal the program published, and it stopped.
        // Hold the badge for a moment so a slow redraw does not make it flicker,
        // then report that the agent is waiting for the user again.
        if (_titleSpinnerActive && now - _titleSpinnerTick >= kTitleHoldMs)
        {
            _titleSpinnerActive = false;
            if (_titleAgentSeen)
            {
                SetPiState(PiState_Input);
            }
        }

        if (_piState != PiState_Working && _piState != PiState_ToolCall)
        {
            return;
        }

        if (now - _piFrameTick < kFrameMs)
        {
            return;
        }
        _piFrameTick = now;
        ++_piFrame;
        InvalidateTabBadge();
    }

    bool CmdApp::key(context const& ctx, key_info k)
    {
        UINT ctrlFlag = 0;
        if (k.action != key_action::press && k.action != key_action::repeat)
        {
            return false;
        }

        if (k.wp == VK_CONTROL || k.wp == VK_SHIFT || k.wp == VK_MENU)
            return false;

        if (key_code::c == k.key && GetEditView()->GetSelection().HasSelectRegion()) {
            return false;
        }
       
        if (key_code::v == k.key && (k.modifiers & mod_control)) {
            return false;
        }
        if (key_code::f == k.key && (k.modifiers & mod_control)) {
            return false;
        }
        if (key_code::z == k.key && (k.modifiers & mod_control) && (k.modifiers & mod_alt)) {
            return false;
        }
        if (key_code::tab == k.key) {
            return false;
        }

        if (nullptr != _terminal) {
            _terminal->TerminalSendKeyEvent((WORD)k.wp, (WORD)(k.lp >> 16) & 0xff,
                k.action == key_action::press || k.action == key_action::repeat);
        }

        return true;
    }

    bool CmdApp::text(context const& ctx, text_info info)
    {
        if (info.lp & (0x1 << 23))
            return false;

        if (info.wp == 0x3 && GetEditView()->GetSelection().HasSelectRegion())
        {
          GetEditView()->GetSelection().CancelSelRegion();
            return false;
        }

        if (info.wp == 0x16 /* Ctrl + V */  || info.wp == 0x6 /* Ctrl + F */) {
            return false;
        }

        if (nullptr != _terminal) {
          if (info.codepoint <  0xFF)
          {
            _terminal->TerminalSendCharEvent((WORD)info.wp, (WORD)((info.lp >> 16) & 0xff));
          }
          else
          {
              wchar_t text[2];
              int len = UTF16FromUnichar(info.codepoint, text);
              _terminal->TerminalWriteInput(std::wstring(text, len));
          }
        }

        return true;
    }


    bool CmdApp::scroll(context const &ctx, point dir, point p)
    {
        if (!_terminal)
            return false;

        LinePointInfo linePointInfo;
        _editView->GetLinePointInfo(p, linePointInfo);

        int col = 0;
        int row = 0;
        GetLineColInfo(linePointInfo, col,row);

        _terminal->TerminalSendMouseEvent(ctx.raw_msg->msg, ctx.raw_msg->wp, col, row, ((short)HIWORD(ctx.raw_msg->wp)));
       
        return false;
    }

    bool CmdApp::HandleCommand(int cmd)
    {
        if (cmd == ZWEDITCMD_PASTE)
        {
            DEBUG_OUTPUT_POS;
            ZwClipBoard clipBoard(_view->GetHostWindow());
            wchar_t* clipboardtxt = nullptr;
            int lend = clipBoard.GetClipBoardData(&clipboardtxt);
            if (lend >0 && nullptr != clipboardtxt && nullptr != _terminal) {
                std::wstring text(clipboardtxt);
                text.erase(std::remove(text.begin(), text.end(), L'\r'), text.end());
                _terminal->TerminalWriteInput(text.c_str());
            }
            return true;
        }
        if (cmd == ZWEDITCMD_VIM_PASTE)
        {
            DEBUG_OUTPUT_POS;
            ZwClipBoard clipBoard(_view->GetHostWindow());
            wchar_t* clipboardtxt = nullptr;
            int lend = clipBoard.GetClipBoardData(&clipboardtxt);
            if (lend > 0 && clipboardtxt != nullptr && _terminal != nullptr) {
                _terminal->TerminalSendCharEvent(27, 1);
                _terminal->TerminalSendCharEvent(58, 39);
                _terminal->TerminalWriteInput(L"set paste\ni");

                std::wstring text(clipboardtxt);
                text.erase(std::remove(text.begin(), text.end(), L'\r'), text.end());
                _terminal->TerminalWriteInput(text.c_str());

                _terminal->TerminalSendCharEvent(27, 1);
                _terminal->TerminalSendCharEvent(58, 39);
                _terminal->TerminalWriteInput(L"set nopaste\ni");
            }
            return true;
        }
        if (cmd == ZWEDITCMD_CLEAR_SCREEN || cmd == ZWEDITCMD_CLEAR_SCREEN_SEND_CLS) {
            const bool sendClearCommand = (cmd == ZWEDITCMD_CLEAR_SCREEN_SEND_CLS);
            if (sendClearCommand) {
                if (!std::any_cast<bool>(GetCmd(EditorAppGetCmd_CanSendClearCommand))) {
                    return true;
                }
            }

            if (sendClearCommand) {
                const auto& settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
                if (settingAppCmd.items[_consoleAppIndex].value.find("cmd.exe") != std::wstring::npos) {
                    _terminal->TerminalWriteInput(L"cls\r");
                }
                else {
                    _terminal->TerminalWriteInput(L"clear\r");
                }
            }

            // The delayed trim outlives this call; capture a weak pointer so it
            // never runs against a destroyed CmdApp.
            auto weakPtr = GetWeakPtr();
            TaskManager::Singleton().PostDelayUITask(sendClearCommand ? 100 : 0, [this, weakPtr]() {
                if (weakPtr.WasInvalidated()) {
                    return;
                }
                auto model    = GetEditModel();
                auto editView = GetEditView();
                SIZE sz;
                _terminal->GetWindowSize(sz);
                int h = model->GetLines() - int(sz.cy);
                if (h > 0) {
                    // Clearing the scrollback drops nearly every line. Rebuilding
                    // the remaining screen in a fresh text pool releases all the
                    // memory of the removed lines instead of parking it in the
                    // pool's free lists; fall back to the plain delete if the
                    // rebuild is refused.
                    const int keptLines = _cmdBuffer.CompactFromLine(h);
                    if (keptLines >= 0) {
                        _cmdBuffer._clearLines += h;
                        // Wrappers are per-line pool data that died with the old
                        // pool: force the auto wrapper pass to run again.
                        editView->GetLineHandler()._wrapper_width = 0.f;
                        editView->GetLineHandler().WrapperAllLine();
                    }
                    else {
                        LOG(WARNING) << "ClearScroll: pool rebuild not available, deleting lines instead, from: "
                                     << model->GetLines();
                        model->DeleteLines(0, h - 1);
                        _cmdBuffer.RemoveLineExtAttriRange(0, h - 1);
                        _cmdBuffer._clearLines += h;
                    }
                    editView->GetSelection().OffsetSelectRegion(-h);

                    UpdateCaretInfo updateCaretInfo;
                    updateCaretInfo.forceChange = TRUE;
                    _cmdBuffer._ptCaret.y -= h;
                    editView->GetCaret().SetCaretLineCol(ZwPoint(_cmdBuffer._ptCaret), updateCaretInfo);
                    editView->_lineMarker.SetMaxLineNumber(model->GetLines());
                    GetView()->refresh();
                }
            });
            return true;
        }
        return false;
    }

    void CmdApp::OnBufferOutput(const void* data, int len)
    {
        if (_disConnect)
        {
            return;
        }

        while (!_blockBuffer.WriteBlock((const char*)data, len))
        {
            Sleep(1);
        }

        int64_t nowTime = GetTickCount64();
        if (nowTime - _lastPostBufferDataTime < 5)
        {
            _hasBufferData.store(true);
        }
        else
        { 
            auto id = GetId();
            TaskManager::Singleton().PostUITask([id]() {
                if (auto app = dynamic_cast<CmdApp *>(AppImpl::Singleton().FindApp(id))) {
                    app->OnRecvConsoleData();
                }
            });
        }
        _lastPostBufferDataTime = nowTime;
    }

    void CmdApp::OnSetTitle(const std::wstring& title)
    {
        // Called from the terminal reader thread: never touch the element tree here,
        // only hand the title over to the UI thread.
        auto id = GetId();
        TaskManager::Singleton().PostUITask([id, title]() {
            if (auto app = dynamic_cast<CmdApp *>(AppImpl::Singleton().FindApp(id))) {
                app->ApplyConsoleTitle(title);
            }
        });
    }

    void CmdApp::OnProgramStatus(const ProgramStatus& status)
    {
        // Called from the terminal reader thread; only post to the UI thread here.
        auto id = GetId();
        const ProgramStatus copy = status;
        TaskManager::Singleton().PostUITask([id, copy]() {
            if (auto app = dynamic_cast<CmdApp *>(AppImpl::Singleton().FindApp(id))) {
                app->ApplyProgramStatus(copy);
            }
        });
    }

    void CmdApp::OnProgramStatusClear(const std::wstring& statusId)
    {
        auto id = GetId();
        const std::wstring copy = statusId;
        TaskManager::Singleton().PostUITask([id, copy]() {
            if (auto app = dynamic_cast<CmdApp *>(AppImpl::Singleton().FindApp(id))) {
                app->ApplyProgramStatusClear(copy);
            }
        });
    }

    void CmdApp::ApplyProgramStatus(const ProgramStatus& status)
    {
        if (_disConnect) {
            return;
        }

        // The tab badge reflects the foreground program only. Sub-agent records
        // carry an id; ignore them so stale/background work cannot drive the badge.
        if (!status.id.empty()) {
            return;
        }

        // The program speaks the status protocol, so its word is final: stop
        // deriving the badge from its window title.
        _programStatusActive = true;
        _titleSpinnerActive  = false;
        SetPiState(PiStateFromProgramState(status.state));
    }

    void CmdApp::ApplyProgramStatusClear(const std::wstring& statusId)
    {
        // Per-id clears only address sub-agent records, which are ignored.
        if (!statusId.empty()) {
            return;
        }

        _programStatusActive = true;
        _titleSpinnerActive  = false;
        SetPiState(pi_plugin::PiState_None);
    }

    void CmdApp::ApplyConsoleTitle(const std::wstring& title)
    {
        if (_disConnect || _editView == nullptr || GetView() == nullptr)
        {
            return;
        }

        int subPos = -1;
        size_t pos = title.find(L"cmd.exe");
        if (pos != std::wstring::npos) {
            subPos = pos + 7;
        }
        else {
            pos = title.find(L"pwsh.exe");
            if (pos != std::wstring::npos) {
                subPos = pos + 8;
            }
            else {
                pos = title.find(L"powershell.exe");
                if (pos != std::wstring::npos) {
                    subPos = pos + 14;
                }
            }
        }

        if (subPos != -1)
        {
            const auto &settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
            _title = std::wstring(ZW_UTF2W(settingAppCmd.items[_consoleAppIndex].name)) + L" - ";
            _title += std::to_wstring(_appIndex);
            _title += title.substr(subPos);
        }
        else if (title.find_first_not_of(L" \t\r\n") == std::wstring::npos)
        {
            // Some programs publish an empty (or whitespace only) title; keep
            // the name/index the tab was created with so it never goes blank.
            _title = _defaultTitle;
        }
        else
        {
            _title = title;

            // CLIs that animate their title would otherwise make the tab label
            // jitter once per frame; the badge carries the activity instead.
            const size_t first = _title.find_first_not_of(L" \t");
            if (first != std::wstring::npos && IsTitleSpinner(_title[first]))
            {
                const size_t next = _title.find_first_not_of(L" \t", first + 1);
                _title = (next == std::wstring::npos) ? _defaultTitle : _title.substr(next);
            }
        }

        ApplyTitleStatus(title);

        int64_t id = _editView->_viewAttri.GetStatus(EditorAppAttri_ShowInBottom) ? ElementUIId_BottomTabBar:ElementUIId_DocTabBar;
        auto ctrol = GetView()->FindControl(id);
        if (ctrol) {
            event_out_para o;
            event_para ep(update_title,GetEditView()->GetId());
            ep.text = ZW_W2UTF(_title);
            ctrol->notify(ep, o);
        }
    }

    void CmdApp::ApplyTitleStatus(const std::wstring& title)
    {
        using namespace pi_plugin;

        // An explicit OSC 7501 status (blocked / done / error) is finer grained
        // than anything the title can express, so it wins for this terminal.
        if (_programStatusActive || _disConnect)
        {
            return;
        }

        if (!HasTitleSpinner(title))
        {
            return;
        }

        // Seeing a spinner once marks the tab as an agent terminal: only then is
        // "spinner gone" worth reporting as "waiting for the user".
        _titleAgentSeen    = true;
        _titleSpinnerActive = true;
        _titleSpinnerTick  = GetTickCount64();
        SetPiState(PiState_Working);
    }

    void CmdApp::OnDisConnect()
    {
        _disConnect = true;
        if (_sink)
        {
            InvokeParas para;
            para.iv = GetId();
            _sink->OnEditorAppNotify(EditorAppNotifySinkCmd_CloseApp, para);
        }
    }

    void CmdApp::OnRecvConsoleData()
    {
        auto pModel = GetEditModel();
        auto editView = GetEditView();
        // Sample the follow state before applying the new lines: while the view
        // sits at the bottom it keeps following the output, otherwise the current
        // scroll position is preserved.
        const bool followOutput = ShouldFollowOutput();
        // While browsing the scrollback, keep the same top line across the new
        // output: the scroll bar is normalized, so appending lines would
        // otherwise shift what the current position points at.
        const double savedVScrollPos = /*std::round*/(followOutput ? 0.0 : editView->GetVScrollPos()) ;

        char* pBuffer = nullptr;
        int buffer_len = 0;
        std::vector<ModifyLineTrait> modfiyLines;
        bool isShowCaret = true;
        int  caretStyle = 0;
        bool isShowCaretValid = false;
        int  bufferHeight     = -1;
        int  yScrollPos       = -1;
        bool trimEndBuffer    = false;
        bool hasValidData     = false;
        int  lastLine = INT_MAX;
        auto &select = GetEditView()->GetSelection();
        while (true) {
            if (_blockBuffer.GetBlock(&pBuffer, &buffer_len) <= 0)
                break;
            hasValidData = true;
            const ChangeBufferHeader *changeHeader = (ChangeBufferHeader*)pBuffer;
            _cmdBuffer._ptCaret.x = changeHeader->curPosX;
            _cmdBuffer._ptCaret.y = changeHeader->curPosY - _cmdBuffer._clearLines;
            _cmdBuffer._evictedLines          = changeHeader->totalEvictedLines;
            _defaultBgColor                        = changeHeader->defaultBgColor;
            _defaultFgColor                        = changeHeader->defaultFgColor;
            isShowCaret = changeHeader->curIsVisiable && !changeHeader->curDelayed;
            caretStyle  = changeHeader->curStyle == 4? true:false;
            bufferHeight = changeHeader->bufferHeight;

            if ( changeHeader->lastLine > 0)
            {
              lastLine = changeHeader->lastLine;
            }
            if (changeHeader->trimEndBuffer)
            {
              trimEndBuffer = true;
            }
            
            yScrollPos = changeHeader->yScrollPos  -_cmdBuffer._clearLines;

            GetEditModel()->GetStatus().SetStatus(ZwModel_Attri_InAltBuffer, changeHeader->isInAltBuffer);
            isShowCaretValid = true;
            /*LOG(INFO) << __FUNCTION__ << "bufferOffset: " << bufferOffset
              << " caretx: " << _cmdBuffer._ptCaret.x
              << " carety: " << _cmdBuffer._ptCaret.y;*/

            int processLen = sizeof(ChangeBufferHeader);

            // 跳过 header 后的 changedLineCount (uint32_t)
            processLen += sizeof(uint32_t);

            while (processLen + 12 <= buffer_len) {
                auto* rawLine = (ConsoleBufferLine*)(pBuffer + processLen);
                int line_number = rawLine->number;
                int line_attri  = rawLine->attri;
                int textByteLen = rawLine->lineLength;
                processLen += 12;

                rawLine->lineLength = textByteLen;
                modfiyLines.push_back({ line_number, line_attri });
                processLen += textByteLen;

                uint32_t gcCount = *(uint32_t *)(pBuffer + processLen);
                processLen += sizeof(uint32_t);
               
                const uint8_t* gcAttri = nullptr;
                if (gcCount > 0) {
                    gcAttri = (uint8_t*)(pBuffer + processLen);
                }
                processLen += gcCount;

                uint32_t runCount = 0;
                const ConsoleBufferLineAttri* lineAttri = nullptr;
                runCount                                = *(uint32_t *)(pBuffer + processLen);
                processLen += sizeof(uint32_t);

                if (runCount > 0) {
                    lineAttri = (ConsoleBufferLineAttri *)(pBuffer + processLen);
                }

                _cmdBuffer.AddBufferLine(rawLine, lineAttri, (int)runCount, gcAttri, gcCount);

                processLen += runCount * sizeof(ConsoleBufferLineAttri);
            }
            _blockBuffer.FreeBlock(buffer_len);
        }

        if (!hasValidData)
        {
            return;
        }

        int  trimStartLine = -1;
        if (trimEndBuffer)
        {
          trimStartLine = lastLine - _cmdBuffer._clearLines;
        }
        _cmdBuffer.EndProcessBuffer(modfiyLines, trimStartLine);
        // Trimming drops rows below the viewport; a selection that no longer maps
        // to an existing row must not be left dangling.
        if (select.HasSelectRegion()) {
            ZwPoint selStart, selEnd;
            select.GetSelectRegion(selStart, selEnd);
            const int lastLineY = select.IsColummnMode()
                ? (int)(pModel->GetLines() * pModel->GetLineHeight())
                : pModel->GetLines();
            if (selEnd.y >= lastLineY) {
                select.CancelSelRegion();
            }
        }
        _cmdBuffer.AdjustGitBranchCaretPos();
       
        UpdateCaretInfo updateCaretInfo;
        updateCaretInfo.forceChange = TRUE;
        updateCaretInfo.makeVisbale = followOutput;
        updateCaretInfo.updateStatusBar = false;
        if (isShowCaretValid)
        {
          editView->GetCaret().SetCaretLineCol(ZwPoint(_cmdBuffer._ptCaret), updateCaretInfo);
          // Hide the caret (terminal cursor) while the user is browsing the
          // scrollback, otherwise it keeps blinking at the off-screen position.
          editView->GetCaret().ShowCaret(followOutput && isShowCaret);
          editView->GetCaret().SetInsertMode(caretStyle);
          // Remembered so the jump-to-bottom chip can bring the cursor back.
          _caretVisible = isShowCaret;
        }

        if (followOutput)
        {
          if (yScrollPos > 0)
          {
            ZwPoint logiclineCol;
            if (editView->LineColToLogicLineCol({INT_MAX,yScrollPos}, logiclineCol)) {
              editView->SetVScrollLine(logiclineCol.y + 2 - bufferHeight);
            }
          }
        }
        else
        {
          editView->SetVScroll(savedVScrollPos);
        }
        editView->_lineMarker.SetMaxLineNumber(pModel->GetLines());
        editView->InvalidFull(true);
    }

    intptr_t CmdApp::Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas)
    {
        switch (cmd)
        {
        case EditorAppCmd_DropFiles:
            if (_editView->get_region().includes(notifyParas.pt))
            {
                auto filePaths = std::any_cast<std::vector<std::wstring>>(notifyParas.paras[0]);
                if (nullptr != _terminal && 1 == filePaths.size()) {

                    bool isCtrl = (GetCtrlKeyState() & CTRLKEY_STATE_CTRL);
                    if (isCtrl)
                    {
                        _terminal->TerminalWriteInput(L"\"");
                        _terminal->TerminalWriteInput(filePaths[0]);
                        _terminal->TerminalWriteInput(L"\"");
                    }
                    else
                    {
                        _terminal->TerminalWriteInput(filePaths[0]);
                    }
                    return 1;
                }
            }
            break;
        case EditorAppCmd_OnDragDropText:
            {
                if (nullptr != _terminal && 50 > abs(notifyParas.pt.y - _editView->GetCaret()._ptDocPos.y))
                {
                    _terminal->TerminalWriteInput(ZW_UTF2W(notifyParas.strv));
                }
                return 1;
            }
            break;
        case EditorAppCmd_OnRelayout:
          if (nullptr != _terminal) {
            auto weakPtr = GetWeakPtr();
            _resizeConsoleTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
              _resizeConsoleTask, 300,
              [this, weakPtr] {
                 if (weakPtr.WasInvalidated()) {
                     return;
                 }
                 auto model    = GetEditModel();
                 auto editView = GetEditView();
                 if (nullptr == model || nullptr == editView || nullptr == _terminal) {
                     return;
                 }
                 int w         = int(editView->GetTextContentWidth()
                             / model->GetColumnWidth());
                 int h = int(editView->get_region().height() / model->GetLineHeight());

                 AdjustConsoleBufferSize(w,h);
                 _terminal->ResizeWindow({w,h});
              }
            );
          }
          break;

        case EditorAppCmd_Focus:
            if (nullptr != _terminal) {
                _terminal->TerminalSendFocusEvent(!!notifyParas.iv);
            }
          break;
        default:
            break;
        }
        return EditorApp::Invoke(cmd, notifyParas);
    }


    void CmdApp::OnMouseTrackingChanged(bool enabled, int mode)
    {
    }



    void CmdApp::AdjustConsoleBufferSize(int &w, int &h) 
    {
      if (w < 60)
      {
        w = 60;
      }
      if (h < 8)
      {
        h = 8;
      }
    }

    void CmdApp::OnPromptDetected()
    {
        if (_initialCommand.empty() || nullptr == _terminal ||
            nullptr == _view) {
            return;
        }

        std::wstring command = ZW_UTF2W(_initialCommand);
        _initialCommand.clear();
        // A restored command line usually starts with a quoted absolute exe
        // path ("D:\...\node.exe" ...). In PowerShell that is a string literal
        // and only echoes back; it needs the call operator '& ' to actually
        // run. cmd.exe runs a quoted path directly. Detect the shell by exe.
        const auto& settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
        bool isPowerShell = false;
        if (_consoleAppIndex >= 0 && _consoleAppIndex < (int)settingAppCmd.items.size()) {
            const std::string& shell = settingAppCmd.items[_consoleAppIndex].value;
            isPowerShell = shell.find("powershell") != std::string::npos ||
                           shell.find("pwsh") != std::string::npos;
        }
        if (isPowerShell && !command.empty() && command.front() == L'"') {
            command.insert(0, L"& ");
        }
        LOG(INFO) << "[SessionRestore] prompt detected, injecting: '"
                  << ZW_W2UTF(command) << "'";
        // Defer to the next message loop: AddGitBranchToLine runs while the
        // console buffer is being rebuilt, and writing the PTY there can
        // re-enter OnRecvConsoleData.
        command += L"\r";
        auto weakPtr = GetWeakPtr();
        _view->PostTask([this, command, weakPtr] {
            if (weakPtr.WasInvalidated() || _disConnect || nullptr == _terminal) {
                return;
            }
            _terminal->TerminalWriteInput(command);
        });
    }

    bool CmdApp::CaptureSessionState(ConsoleSessionSnapshot& out)
    {
        out.shell_index = _consoleAppIndex;
        out.session_id  = ZW_W2UTF(_wtSession);
        out.title       = ZW_W2UTF(_title);
        out.cwd         = ZW_W2UTF(_startupPath);
        out.command.clear();
        out.running_command = false;
        out.captured_at = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        if (const std::any value = GetCmd(EditorAppGetCmd_URI);
            value.type() == typeid(std::string)) {
            out.uri = std::any_cast<std::string>(value);
        }

        const auto& settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
        if (_consoleAppIndex >= 0 && _consoleAppIndex < (int)settingAppCmd.items.size()) {
            out.shell_name = settingAppCmd.items[_consoleAppIndex].name;
            out.shell_exe  = settingAppCmd.items[_consoleAppIndex].value;
        }

        if (nullptr != _terminal) {
            ForegroundProcessInfo process;
            if (_terminal->GetForegroundProcessInfo(process)) {
                out.running_command = true;
                if (!process.cwd.empty())
                    out.cwd = ZW_W2UTF(process.cwd);
                if (!process.commandLine.empty())
                    out.command = ZW_W2UTF(process.commandLine);
                else if (!process.exe.empty())
                    out.command = QuoteIfNeeded(ZW_W2UTF(process.exe));
            }
        }
        return true;
    }

    std::any CmdApp::GetCmd(EditorAppGetCmd cmd)
    {
        switch (cmd)
        {
        case EditorAppGetCmd_GetScheme:
          return std::string("console://");
        case EditorAppGetCmd_URI:
        {
            if (_hasUri)
            {
                const auto &settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
                return std::string("console://") + settingAppCmd.items[_consoleAppIndex].name + "/"
                       + std::to_string(_appIndex);
            }
            return std::string();
        }
        case EditorAppGetCmd_Tooltip:
        case EditorAppGetCmd_GetTitle:
        {
            return _title;
        }
        case EditorAppGetCmd_IconId:
        {
            return int64_t(icons::console);
        }
        case EditorAppGetCmd_IconColor:
        {
            // Keeps the terminal tab distinct from the green home tab.
            return rgba(255, 176, 46, 255);
        }
        case EditorAppGetCmd_HasIcon: {
            return true;
        }
        case EditorAppGetCmd_TabBadge:
        {
            // Low byte = pi_plugin::PiState, higher bits = animation frame.
            // 0 = no indicator: the tab keeps drawing its close button.
            return (int64_t(_piState) & 0xFF) | (int64_t(_piFrame) << 8);
        }
        case EditorAppGetCmd_SessionId:
        {
            // How a pi plugin message finds its terminal (see PiPluginServer).
            return _wtSession;
        }
        case EditorAppGetCmd_ConsoleSessionState:
        {
            ConsoleSessionSnapshot snapshot;
            CaptureSessionState(snapshot);
            return snapshot;
        }
        case EditorAppGetCmd_CanSendClearCommand:
        {
            // A running child process (REPL, long-running command, ...) owns stdin;
            // cls/clear would be typed into it instead of the shell prompt.
            return !_terminal->IsForegroundProcessRunning();
        }
        case EditorAppGetCmd_TabMenu:
        {
            // Bottom-bar consoles keep the shared app menu; document-tab consoles
            // also offer Clone.
            if (_editView && _editView->_viewAttri.GetStatus(EditorAppAttri_ShowInBottom)) {
                return (int64_t)ElementUIId_DocTabAppMenu;
            }
            return (int64_t)ElementUIId_DocTabCmdMenu;
        }                                
        default:
            break;
        }
        return {};
    }

    uint32_t CmdApp::get_theme_color(int index)
    {
        if (!_editView) {
            return 0xFF000000u;
        }
        if (_defaultColorValid)
        {
            switch (index) {
            case 0: return _defaultBgColor;
            case 1: return _defaultFgColor;
            }
        }
        return EditorApp::get_theme_color(index);
    }

    void CmdApp::OnViewReady() 
    {
      auto model = GetEditModel();
      auto editView = GetEditView();
     
  
      const auto &settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
      _cmdBuffer._app           = this;
      TerminalAttri termAttri;
      termAttri.defaultBgColor = editView->_theme->Get(pretty_theme::ColorId::EditorBack);
      termAttri.defaultFgColor = editView->_theme->Get(pretty_theme::ColorId::EditorFront);

      int w = int(editView->GetTextContentWidth() / model->GetColumnWidth());
      int h = int(editView->get_region().height() / model->GetLineHeight());

      termAttri.screenWidth    = w;
      termAttri.screenHeight   = h;
     
      AdjustConsoleBufferSize(termAttri.screenWidth, termAttri.screenHeight);
      termAttri.bufferHeight   = termAttri.screenHeight*8;
     
     
      termAttri.commandline       = ZW_UTF2W(settingAppCmd.items[_consoleAppIndex].value);
      termAttri.startingDirectory = _startupPath;
      if (termAttri.startingDirectory.empty())
      {
          wchar_t buffer[MAX_PATH * 2];
          GetCurrentDirectory(MAX_PATH * 2, buffer);

          PWSTR path = nullptr;
          if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &path))) {
              wcscpy_s(buffer, path);
              termAttri.startingDirectory = buffer;
              CoTaskMemFree(path);
          }
      }
      termAttri.startingTitle   = ZW_UTF2W(settingAppCmd.items[_consoleAppIndex].name);

      // WT_SESSION is generated in Create, because the Home recent entry is
      // keyed by it. The terminal child inherits it so nested terminal
      // instances can identify the outer session.
      if (!_wtSession.empty()) {
          termAttri.environment[L"WT_SESSION"] = _wtSession;
      }
      // 终端 pty 后端选择。环境变量 PRETTYTEXT_TERMINAL_BACKEND 优先（供测试/脚本覆盖），
      // 否则用设置页的 terminal.backend。两者都未设置时保持默认行为。
      //   inproc    → conpty_inproc.dll（进程内，无宿主进程）
      //   wt        → conpty.dll（WT + OpenConsole.exe）
      {
          wchar_t backend[32] = {};
          std::wstring selected;
          if (::GetEnvironmentVariableW(L"PRETTYTEXT_TERMINAL_BACKEND", backend, 32) > 0) {
              selected = backend;
          } else {
              selected = ZW_UTF2W(editor_model::EditorSetting::SingleInstance().TerminalBackend());
          }
          if (!selected.empty()) {
              if (0 == _wcsicmp(selected.c_str(), L"inproc"))
                  termAttri.ptyBackend = TerminalPtyBackend_InProcess;
              else if (0 == _wcsicmp(selected.c_str(), L"wt"))
                  termAttri.ptyBackend = TerminalPtyBackend_WinTerminal;
          }
      }
      _terminal = CreateTerminal(this, termAttri);
      if (!_terminal)
      {
          infotip::show(*_view, GetEditorView()->get_region().center(), PR_STR(PR_STR_MSG_TERMINAL_CREATE_FAILED));
      }
    }

    void CmdApp::GetLineColInfo(const LinePointInfo& linePointInfo, int &col, int &row )
    {
        col = std::round(linePointInfo.rawPos.x / _editorModel->GetColumnWidth());
        row = linePointInfo.lineCol.y;
        row -= _cmdBuffer._evictedLines;
        row += _cmdBuffer._clearLines;
    }

    bool CmdApp::cursor(context const &ctx, point p, LinePointInfo &linePointInfo)
    {
        // Highlight the jump-to-bottom chip under the mouse. The console keeps the
        // arrow cursor everywhere, so this is visual state only; repaint only when
        // the state flips, to keep the mouse-move path cheap.
        auto editView = GetEditView();
        const bool overChip = nullptr != editView && !editView->is_scrolled_to_bottom() &&
                              ScrollChipRegion().includes(p);
        if (overChip != _chipHover)
        {
            _chipHover = overChip;
            if (nullptr != GetView())
            {
                GetView()->refresh(*editView);
            }
        }

        int col = 0;
        int row = 0;
        GetLineColInfo(linePointInfo, col, row);
        if (_terminal)
        {
            _terminal->TerminalSendMouseEvent(ctx.raw_msg->msg, ctx.raw_msg->wp, col, row, 0);
        }
        return false;
    }

    // -----------------------------------------------------------------------
    // Pi plugin message handler (called on the UI thread by PiPluginServer).
    // -----------------------------------------------------------------------
    void CmdApp::OnAIMessage(uint16_t msgType, const std::string& payload) {
        using namespace pi_plugin;

        LOG(INFO) << "[pi-plugin] message type: " << msgType
                  << " payload_size: " << payload.size();

        if (_terminal == nullptr) return;

        if (msgType == MSG_OUTPUT) {
            _terminal->TerminalWriteInput(ZW_UTF2W(payload));
        }
    }

    void CmdApp::SetPiState(int32_t state)
    {
        using namespace pi_plugin;

        if (state == _piState) {
            return;
        }

        LOG(INFO) << "[program-status] badge: " << _piState << " -> " << state;
        _piState = state;
        _piFrame = 0;                        // restart the animation loop
        _piFrameTick = GetTickCount64();     // first frame gets a full period
        InvalidateTabBadge();
        if (_piState == PiState_Working || _piState == PiState_ToolCall)
        {
            if (_idleTaskId == 0)
            {
                _idleTaskId
                    = TaskManager::Singleton().RegistIdleTask([this](int64_t) { AnimatePiBadge(); });
            }
        }
        else
        {
            if (_idleTaskId != 0) {
                TaskManager::Singleton().UnRegistIdleTask(_idleTaskId);
                _idleTaskId = 0;
            }
        }
        TaskbarBadge::Singleton().Refresh();
    }

    void CmdApp::InvalidateTabBadge()
    {
        if (_editView == nullptr || GetView() == nullptr) return;
        const int64_t id = _editView->_viewAttri.GetStatus(EditorAppAttri_ShowInBottom)
                               ? ElementUIId_BottomTabBar
                               : ElementUIId_DocTabBar;
        auto ctrol = GetView()->FindControl(id);
        if (ctrol) GetView()->refresh(*ctrol);
    }

    } // namespace editor_app