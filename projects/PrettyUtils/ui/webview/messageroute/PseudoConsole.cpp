#include "stdafx.h"
#include "PseudoConsole.h"
#include <shellapi.h>
#include <Shlwapi.h>
#include <wincontypes.h>
#include "OsMessageHander.h"
#include "TauriEventBridge.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"


struct TerminalThreadData {
    void* state;
    IWebViewInst* inst;
    OsMessageHander* handler;
};

// ==========================================
// TerminalManager Implementation
// ==========================================

TerminalManager& TerminalManager::Instance() {
    static TerminalManager instance;
    return instance;
}

std::string TerminalManager::CreateTerminal(IWebViewInst* inst, int width, int height, const std::wstring& shell, OsMessageHander* handler) {
    if (!inst) return "";

    std::string terminalId = base::GenerateGUID();
    auto state = std::make_unique<TerminalState>();
    state->terminalId = terminalId;
    state->pConsole = std::make_unique<PseudoConsole>();
    state->isRunning = true;
    state->webViewGuid = inst->GetGuid();
    
    // Create PseudoConsole
    if (!state->pConsole->Create(width, height, shell)) {
        return "";
    }

    // Start thread
    TerminalThreadData* threadData = new TerminalThreadData();
    threadData->state = state.get();
    threadData->inst = inst;
    threadData->handler = handler;

    state->hOutputThread = CreateThread(NULL, 0, TerminalOutputThread, threadData, 0, NULL);

    // Store state
    std::lock_guard<std::mutex> lock(m_mutex);
    m_terminalStates[terminalId] = std::move(state);

    return terminalId;
}

bool TerminalManager::WriteTerminal(const std::string& terminalId, const std::string& data) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_terminalStates.find(terminalId);
    if (it == m_terminalStates.end()) {
        return false;
    }
    it->second->pConsole->Write(data);
    return true;
}

bool TerminalManager::ResizeTerminal(const std::string& terminalId, int width, int height, IWebViewInst* inst) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_terminalStates.find(terminalId);
    if (it == m_terminalStates.end()) {
        return false;
    }
    it->second->pConsole->Resize(width, height);
    return true;
}

void TerminalManager::CloseTerminal(const std::string& terminalId, IWebViewInst* inst) {
    TerminalState* statePtr = nullptr;
    std::unique_ptr<TerminalState> state;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_terminalStates.find(terminalId);
        if (it != m_terminalStates.end()) {
            state = std::move(it->second);
            m_terminalStates.erase(it);
        }
    }

    if (state) {
        state->isRunning = false;
        state->pConsole->Close();
        if (state->hOutputThread) {
            WaitForSingleObject(state->hOutputThread, 1000);
            CloseHandle(state->hOutputThread);
        }
        // unique_ptr 'state' goes out of scope and deletes the object
    }
}

void TerminalManager::CloseAllTerminals(const std::wstring& webViewGuid) {
    std::vector<std::string> terminalsToClose;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const auto& pair : m_terminalStates) {
            if (pair.second->webViewGuid == webViewGuid) {
                terminalsToClose.push_back(pair.first);
            }
        }
    }

    for (const auto& terminalId : terminalsToClose) {
        CloseTerminal(terminalId, nullptr);
    }
}

DWORD WINAPI TerminalManager::TerminalOutputThread(LPVOID lpParam) {
    TerminalThreadData* data = (TerminalThreadData*)lpParam;
    TerminalState* state = (TerminalState*)data->state;
    IWebViewInst* inst = data->inst;

    delete data;

    char buffer[4096];
    DWORD bytesRead;

    while (state->isRunning) {
        HANDLE hPipeOutRead = state->pConsole->GetPipeOutRead();
        if (hPipeOutRead) {
            if (ReadFile(hPipeOutRead, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
                std::string output(buffer, bytesRead);
                auto weakPtr = state->pConsole->GetWeakPtr();
                
                // Use TaskManager to post back to UI thread
                TaskManager::Singleton().PostUITask([inst, output, weakPtr, terminalId = state->terminalId] {
                    if (weakPtr.WasInvalidated()) {
                        return;
                    }

                    json payload;
                    payload["terminalId"] = terminalId;
                    payload["data"]       = output;
                    TauriEventBridge::EmitTo(inst, "terminalOutput", payload);
                });
            }
        }
    }

    return 0;
}


// ==========================================
// PseudoConsole Implementation
// ==========================================

PseudoConsole::PseudoConsole() : m_hPC(nullptr), m_hPipeInWrite(nullptr), m_hPipeOutRead(nullptr), m_hProcess(nullptr) {}

PseudoConsole::~PseudoConsole() { 
    Close(); 
}

bool PseudoConsole::Create(int width, int height, const std::wstring& command) {
    if (FAILED(CreatePseudoConsoleAndPipes(&m_hPC, &m_hPipeInWrite, &m_hPipeOutRead, width, height))) {
        return false;
    }

    STARTUPINFOEX startupInfo{};
    if (FAILED(InitializeStartupInfoAttachedToPseudoConsole(&startupInfo, m_hPC))) {
        return false;
    }

    std::wstring cmdLine = command.empty() ? L"powershell.exe" : command;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(
        nullptr,
        &cmdLine[0],
        nullptr,
        nullptr,
        FALSE,
        EXTENDED_STARTUPINFO_PRESENT,
        nullptr,
        nullptr,
        &startupInfo.StartupInfo,
        &pi)) {
        return false;
    }

    m_hProcess = pi.hProcess;
    CloseHandle(pi.hThread);
    // Cleanup attribute list
    DeleteProcThreadAttributeList(startupInfo.lpAttributeList);
    free(startupInfo.lpAttributeList);

    return true;
}

void PseudoConsole::Close() {
    if (m_hPC) {
        ClosePseudoConsole(m_hPC);
        m_hPC = nullptr;
    }
    if (m_hPipeInWrite) {
        CloseHandle(m_hPipeInWrite);
        m_hPipeInWrite = nullptr;
    }
    if (m_hPipeOutRead) {
        CloseHandle(m_hPipeOutRead);
        m_hPipeOutRead = nullptr;
    }
    if (m_hProcess) {
        CloseHandle(m_hProcess);
        m_hProcess = nullptr;
    }
}

void PseudoConsole::Write(const std::string& data) {
    if (m_hPipeInWrite) {
        DWORD dwWritten;
        WriteFile(m_hPipeInWrite, data.c_str(), (DWORD)data.length(), &dwWritten, nullptr);
    }
}

void PseudoConsole::Resize(int width, int height) {
    if (m_hPC) {
        COORD size = { (SHORT)width, (SHORT)height };
        ResizePseudoConsole(m_hPC, size);
    }
}

HANDLE PseudoConsole::GetPipeOutRead() const { 
    return m_hPipeOutRead; 
}

HANDLE PseudoConsole::GetProcess() const { 
    return m_hProcess; 
}

HRESULT PseudoConsole::CreatePseudoConsoleAndPipes(HPCON* phPC, HANDLE* phPipeIn, HANDLE* phPipeOut, int width, int height) {
    HANDLE hPipePTYIn = INVALID_HANDLE_VALUE;
    HANDLE hPipePTYOut = INVALID_HANDLE_VALUE;

    // Create the pipes to which the Pseudo Console will attach
    if (!CreatePipe(&hPipePTYIn, phPipeIn, nullptr, 0)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    if (!CreatePipe(phPipeOut, &hPipePTYOut, nullptr, 0)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    COORD consoleSize = { (SHORT)width, (SHORT)height };
    HRESULT hr = CreatePseudoConsole(consoleSize, hPipePTYIn, hPipePTYOut, 0, phPC);

    // Close the handles to the PTY end of the pipes, as the PTY now owns them
    if (hPipePTYIn != INVALID_HANDLE_VALUE) CloseHandle(hPipePTYIn);
    if (hPipePTYOut != INVALID_HANDLE_VALUE) CloseHandle(hPipePTYOut);

    return hr;
}

HRESULT PseudoConsole::InitializeStartupInfoAttachedToPseudoConsole(STARTUPINFOEX* pStartupInfo, HPCON hPC) {
    pStartupInfo->StartupInfo.cb = sizeof(STARTUPINFOEX);
    
    size_t attrListSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrListSize);

    pStartupInfo->lpAttributeList = (PPROC_THREAD_ATTRIBUTE_LIST)malloc(attrListSize);
    if (!pStartupInfo->lpAttributeList) {
        return E_OUTOFMEMORY;
    }

    if (!InitializeProcThreadAttributeList(pStartupInfo->lpAttributeList, 1, 0, &attrListSize)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    if (!UpdateProcThreadAttribute(
        pStartupInfo->lpAttributeList,
        0,
        PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
        hPC,
        sizeof(HPCON),
        nullptr,
        nullptr)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    return S_OK;
}