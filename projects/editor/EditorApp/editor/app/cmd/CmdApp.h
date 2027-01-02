#pragma once
#include <atomic>
#include "../../../../../../external/contour/src/termdll/ITerminal.h"
#include "CmdBuffer.h"

namespace editor_app {
  class CmdApp:public EditorApp,public ITerminalClient
  {
private:
  public:
    CmdApp(view* _view);
    ~CmdApp();
    std::string GetName() override { return "cmd"; }
    static std::vector<int> _sAppIndexs;
    void LoadSetting() override;
    bool Create(const EditorAppInitParas& paras)  override;
    bool TokenizerLine(editor_app::TextDrawContext& drawContext) override;
    bool click(context const& ctx, const mouse_button& btn, editor_app::LinePointInfo& linePointInfo)  override;
    void OnIdle(int64_t idleCnt)override;
    bool key(context const& ctx, key_info k) override;
    bool text(context const& ctx, text_info info) override;
    bool scroll(context const& ctx, point dir, point p) override;
    bool cursor(context const& ctx, point p, LinePointInfo& linePointInfo) override;
    bool HandleCommand(int cmd) override;
    std::any GetCmd(EditorAppGetCmd cmd) override;
    uint32_t get_theme_color(int index) override;
    void OnViewReady() override;
   
   
   
    
    //ITerminalClient
    void OnBufferOutput(const void* data, int len) override;
    void OnSetTitle(const std::wstring& title) override;
    void OnProgramStatus(const ProgramStatus& status) override;
    void OnProgramStatusClear(const std::wstring& id) override;
    void OnDisConnect() override;
    void OnMouseTrackingChanged(bool enabled, int mode) override;
    void OnRecvConsoleData();

    // Called by PiPluginServer (UI thread) when a pi plugin sends a frame
    // addressed to this app's WT_SESSION.
    void OnAIMessage(uint16_t msgType, const std::string& payload);
    // Repaints the tab so the pi badge reflects `_piState`/`_piFrame`.
    void InvalidateTabBadge();

    intptr_t Invoke(EditorApp_Cmd cmd, const InvokeParas& notifyParas) override;
    CmdBuffer& GetCmdBuffer() { return _cmdBuffer; }
    // Highest agent state across console tabs, aggregated for the taskbar badge.
    int32_t GetPiState() const { return _piState; }
    void GetLineColInfo(const LinePointInfo& linePointInfo, int& col, int& row);
    // Captures what is needed to restore this terminal's scene later. Called
    // from the host's exit closure (and from ~CmdApp on a manual tab close).
    bool CaptureSessionState(ConsoleSessionSnapshot& out);
    // Called by CmdBuffer when a shell prompt line is first rendered. Injects
    // the command captured at the previous exit exactly once.
    void OnPromptDetected();
    // True while a captured command is still waiting to be injected. CmdBuffer
    // checks this before calling OnPromptDetected to avoid a needless call on
    // every subsequent prompt.
    bool HasPendingInitialCommand() const
    {
        return !_initialCommand.empty();
    }

   


    

  private:
    void AdjustConsoleBufferSize(int &w,int &h);
    // Applies an OSC window title on the UI thread (OnSetTitle only posts it there).
    void ApplyConsoleTitle(const std::wstring& title);
    // Program status (OSC 7501) reported by the hosted app, e.g. Claude Code.
    // UI thread only; OnProgramStatus* only posts the update there.
    void ApplyProgramStatus(const ProgramStatus& status);
    void ApplyProgramStatusClear(const std::wstring& statusId);
    // Derives the tab badge from the window title for programs that only publish
    // their state that way (a spinner glyph while they work). Ignored once the
    // program speaks the OSC 7501 status protocol.
    void ApplyTitleStatus(const std::wstring& title);
    bool ShouldFollowOutput();
    // The console's "jump to bottom" chip. It is painted from EditorView's
    // overlay hook, so it is clipped to (and hidden with) this view instead of
    // living on a view-level layer that would float over other tabs.
    rect   ScrollChipRegion();
    void   DrawScrollChip(context const& ctx);
    void   ScrollToBottom();
    // Advances the pi badge animation frame; called from OnIdle.
    void AnimatePiBadge();
    // Updates the tab badge for `state` and (un)registers the animation task.
    void SetPiState(int32_t state);
  private:
    ZwBlockBuffer                   _blockBuffer;
    std::atomic<bool>  _disConnect {false};
    ITerminal* _terminal = nullptr;
    CmdBuffer                       _cmdBuffer;
    int32_t                         _consoleAppIndex = 0;
    int32_t                         _appIndex = 0;
    int64_t                         _resizeConsoleTask = -1;
    // Whether the hosted program wants its cursor visible (the terminal decides
    // it per frame); restored when the view jumps back to the bottom.
    bool                            _caretVisible = true;
    // One-shot scene restore: command from EditorAppInitParas, injected once
    // the first prompt is on screen (PSReadLine can discard earlier input).
    std::string                     _initialCommand;
    // Mouse is over the jump-to-bottom chip (visual highlight only: the console
    // uses the arrow cursor everywhere).
    bool                            _chipHover = false;
    std::atomic<bool>               _hasBufferData = false;
    uint32_t                        _defaultBgColor = 0xFF000000u;
    uint32_t                        _defaultFgColor = 0xFFFFFFFFu;
    std::wstring                    _title;
    // Title the tab falls back to when the program publishes an empty one.
    std::wstring                    _defaultTitle;
    std::wstring                    _startupPath;
    std::wstring                    _wtSession;       // generated once in Create
    // Agent state shown in the tab badge slot (pi_plugin::PiState) plus the
    // animation frame CmdApp::OnIdle keeps advancing. UI thread only; state 0
    // means "no indicator", the close button is drawn instead.
    int32_t                         _piState = 0;
    uint32_t                        _piFrame = 0;
    uint64_t                        _piFrameTick = 0;
    // Whether OSC 7501 has claimed the badge for this terminal. Once it has, the
    // title heuristic stays out of the way for good.
    bool                            _programStatusActive = false;
    // Title-derived state: the last title carried a spinner, when that was, and
    // whether this tab ever looked like an agent (so "spinner gone" can be
    // reported as "waiting for the user").
    bool                            _titleSpinnerActive = false;
    bool                            _titleAgentSeen = false;
    uint64_t                        _titleSpinnerTick = 0;
    int64_t                         _lastPostBufferDataTime = 0;
    int64_t                         _idleTaskId = 0;
    bool                            _hasUri = true;
    bool                            _isTopView = true;
    bool                            _defaultColorValid = false;
  };
}