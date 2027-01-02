#pragma once

class OsMessageHander;
class IWebViewInst;

// PseudoConsole class for managing Windows pseudo console
class PseudoConsole : public ZwWeakPtr {
public:
    PseudoConsole();
    ~PseudoConsole();

    bool Create(int width, int height, const std::wstring& command);
    void Close();

    void Write(const std::string& data);
    void Resize(int width, int height);

    HANDLE GetPipeOutRead() const;
    HANDLE GetProcess() const;

private:
    HRESULT CreatePseudoConsoleAndPipes(HPCON* phPC, HANDLE* phPipeIn, HANDLE* phPipeOut, int width, int height);
    HRESULT InitializeStartupInfoAttachedToPseudoConsole(STARTUPINFOEX* pStartupInfo, HPCON hPC);

    HPCON  m_hPC;
    HANDLE m_hPipeInWrite;
    HANDLE m_hPipeOutRead;
    HANDLE m_hProcess;
};

// TerminalManager class for managing multiple terminal instances
class TerminalManager {
public:
    static TerminalManager& Instance();

    std::string CreateTerminal(IWebViewInst* inst, int width, int height, const std::wstring& shell, OsMessageHander* handler);
    bool WriteTerminal(const std::string& terminalId, const std::string& data);
    bool ResizeTerminal(const std::string& terminalId, int width, int height, IWebViewInst* inst);
    void CloseTerminal(const std::string& terminalId, IWebViewInst* inst);
    void CloseAllTerminals(const std::wstring& webViewGuid);

private:
    TerminalManager() = default;
    ~TerminalManager() = default;
    
    struct TerminalState {
        std::string terminalId;
        std::unique_ptr<PseudoConsole> pConsole;
        HANDLE hOutputThread;
        bool isRunning;
        std::wstring webViewGuid;
    };

    std::unordered_map<std::string, std::unique_ptr<TerminalState>> m_terminalStates;
    std::mutex m_mutex;

    static DWORD WINAPI TerminalOutputThread(LPVOID lpParam);
};