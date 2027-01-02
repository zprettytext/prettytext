// ---------------------------------------------------------------------------
// svc_main.cpp - windowless entry point for prettytext_srv.exe.
//
// The serve process has no console, so stdout/stderr are redirected to a log
// file (default: <db dir>\prettytext_srv.log, i.e. the directory given on the
// command line, else <exe dir>).
// `--console` mirrors the same log to a terminal as well: it attaches to the console of the
// shell that started the process, and allocates a console when there is none (the GUI
// start). The log file is still written in that case.
// The command line is converted to UTF-8 and forwarded to prettytextSrvMain().
// ---------------------------------------------------------------------------
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "service.h"

extern "C" int prettytextSrvMain(int argc, char** argv);

namespace {

std::wstring exeDir() {
    wchar_t buf[MAX_PATH] = { 0 };
    ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p = buf;
    const size_t s = p.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? std::wstring() : p.substr(0, s);
}


// Appends log output to a file handle. A windowless, elevated process may start
// without usable std handles, so stdio redirection is not reliable there; the sink
// writes straight to the handle instead.
HANDLE g_log = INVALID_HANDLE_VALUE;

void fileSink(const char* data, size_t len) {
    if (g_log == INVALID_HANDLE_VALUE || 0 == len) return;
    DWORD written = 0;
    ::WriteFile(g_log, data, (DWORD)len, &written, nullptr);
}

bool openLog(const std::wstring& path) {
    g_log = ::CreateFileW(path.c_str(), FILE_APPEND_DATA,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return g_log != INVALID_HANDLE_VALUE;
}

std::wstring tempLogPath() {
    wchar_t dir[MAX_PATH] = { 0 };
    const DWORD n = ::GetTempPathW(MAX_PATH, dir);
    const std::wstring base = (n && n < MAX_PATH) ? dir : std::wstring();
    return base + L"prettytext_srv_" + std::to_wstring(::GetCurrentProcessId()) + L".log";
}

bool haveArg(int argc, LPWSTR* wargv, const wchar_t* name) {
    for (int i = 1; i < argc; ++i) {
        // Same matching as the parser in main.cpp: an exact switch name.
        if (std::wstring(wargv[i]) == name) return true;
    }
    return false;
}

// A standard handle is usable when it was inherited from a redirect, a pipe or a console.
// A windowless process started by the GUI has none.
bool stdHandleUsable(DWORD which) {
    const HANDLE h = ::GetStdHandle(which);
    return h != nullptr && h != INVALID_HANDLE_VALUE;
}

// True when the stream is a console (FILE_TYPE_CHAR) rather than a redirect or a pipe.
bool stdStreamIsConsole(DWORD which) {
    const HANDLE h = ::GetStdHandle(which);
    if (h == nullptr || h == INVALID_HANDLE_VALUE) return false;
    return ::GetFileType(h) == FILE_TYPE_CHAR;
}

// ---------------------------------------------------------------------------
// Console mirroring (--console)
// ---------------------------------------------------------------------------
// The console is written by one background thread through a bounded queue. A console window in
// QuickEdit selection mode blocks every write until the selection is released, and a blocked log
// write stalls whichever thread logged - which for the journal worker means indexing stops
// entirely (that is exactly how a run once sat idle for minutes with a dirty checkpoint).
// Lines that do not fit in the queue are dropped and reported once; losing console output is
// always better than losing the index.
constexpr size_t kConsoleQueueBytes = 1u << 20;   // pending console output

HANDLE                  g_con     = INVALID_HANDLE_VALUE;
std::mutex              g_conMtx;
std::condition_variable g_conCv;
std::deque<std::string> g_conQueue;
size_t                  g_conBytes   = 0;
size_t                  g_conDropped = 0;
bool                    g_conStop    = false;
std::thread             g_conThread;

void consoleWriteRaw(const std::string& s) {
    if (g_con == INVALID_HANDLE_VALUE || s.empty()) return;
    DWORD wrote = 0;
    ::WriteFile(g_con, s.data(), (DWORD)s.size(), &wrote, nullptr);
}

void consoleWriteDropped() {
    size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lk(g_conMtx);
        dropped = g_conDropped;
        g_conDropped = 0;
    }
    if (!dropped) return;
    char buf[128];
    std::snprintf(buf, sizeof(buf),
                  "[svc] --console: %llu line(s) of terminal output dropped (console busy)\n",
                  (unsigned long long)dropped);
    consoleWriteRaw(buf);
}

void consoleThreadMain() {
    for (;;) {
        std::string line;
        bool        stop = false;
        {
            std::unique_lock<std::mutex> lk(g_conMtx);
            g_conCv.wait(lk, [] { return g_conStop || !g_conQueue.empty(); });
            if (g_conQueue.empty() && g_conStop) return;   // drained
            line.swap(g_conQueue.front());
            g_conQueue.pop_front();
            g_conBytes -= line.size();
            stop = g_conStop && g_conQueue.empty();
        }
        consoleWriteRaw(line);
        consoleWriteDropped();
        if (stop) return;
    }
}

void consolePost(const char* data, size_t len) {
    if (g_con == INVALID_HANDLE_VALUE || !len) return;
    std::lock_guard<std::mutex> lk(g_conMtx);
    if (g_conBytes + len > kConsoleQueueBytes) { ++g_conDropped; return; }
    g_conQueue.emplace_back(data, len);
    g_conBytes += len;
    g_conCv.notify_one();
}

// File log plus the terminal mirror. Never blocks on the console.
void fileAndConsoleSink(const char* data, size_t len) {
    fileSink(data, len);
    consolePost(data, len);
}

void stopConsoleWriter() {
    if (g_conThread.joinable()) {
        {
            std::lock_guard<std::mutex> lk(g_conMtx);
            g_conStop = true;
        }
        g_conCv.notify_all();
        g_conThread.join();
    }
    if (g_con != INVALID_HANDLE_VALUE) {
        ::CloseHandle(g_con);
        g_con = INVALID_HANDLE_VALUE;
    }
}

// --console: give the process a console to mirror the log into.
//
// The file log keeps its own sink; the terminal output comes from the normal stdio path in
// logWrite(). That is why the CRT streams have to be on the console. Two things matter here:
//   - a GUI-subsystem process can own a console and still start with no usable std handles,
//     and the CRT binds stdout/stderr to the handle table early, so "the handle is valid now"
//     says nothing about the stream; whether to reopen is decided from the state *before* the
//     console exists.
//   - streams that already pointed somewhere useful (a shell redirect, a pipe) are left
//     alone, so `prettytext_srv.exe --console > out.txt` still redirects.
// `savedCp` receives the console output code page to restore on exit.
bool openConsole(UINT& savedCp) {
    // Must be sampled before AttachConsole/AllocConsole can install console handles. A stream
    // that is a console (or unusable) is taken over by the queued writer below; a redirect or a
    // pipe is left alone, so `prettytext_srv.exe --console > out.txt` still writes that file.
    const bool reopenOut = stdStreamIsConsole(STD_OUTPUT_HANDLE) || !stdHandleUsable(STD_OUTPUT_HANDLE);
    const bool reopenErr = stdStreamIsConsole(STD_ERROR_HANDLE) || !stdHandleUsable(STD_ERROR_HANDLE);
    savedCp = ::GetConsoleOutputCP();

    if (!::GetConsoleWindow() && !::AttachConsole(ATTACH_PARENT_PROCESS)) {
        // No console of our own: attach to the one of the shell that started the process
        // (cmd/PowerShell), or allocate one for a GUI start. ERROR_ACCESS_DENIED means the
        // process is already attached to a console that has no window (a pseudo console).
        const DWORD attachError = ::GetLastError();
        if (attachError != ERROR_ACCESS_DENIED && !::AllocConsole()) {
            pti::logErr("[svc] --console: no console (AttachConsole: %s, AllocConsole: %s)\n",
                        pti::lastErrorText(attachError).c_str(),
                        pti::lastErrorText(::GetLastError()).c_str());
            return false;
        }
    }
    // The log carries UTF-8 file names; 65001 is the only code page that renders them.
    if (!::SetConsoleOutputCP(CP_UTF8)) {
        pti::logErr("[svc] --console: SetConsoleOutputCP(UTF-8) failed (%s)\n",
                    pti::lastErrorText(::GetLastError()).c_str());
        return false;
    }

    // A separate handle, so reopening the stdio streams below cannot affect the mirror.
    g_con = ::CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, 0, nullptr);
    if (g_con == INVALID_HANDLE_VALUE) {
        pti::logErr("[svc] --console: cannot open CONOUT$ (%s)\n",
                    pti::lastErrorText(::GetLastError()).c_str());
        return false;
    }
    // QuickEdit is what makes a console write block while text is selected; the mirroring must
    // work without the user having to know that.
    DWORD mode = 0;
    if (::GetConsoleMode(g_con, &mode))
        ::SetConsoleMode(g_con, (mode & ~ENABLE_QUICK_EDIT_MODE) | ENABLE_EXTENDED_FLAGS);

    g_conThread = std::thread(&consoleThreadMain);

    bool       ok       = true;
    std::FILE* reopened = nullptr;
    // A console handle would block this thread (and with it the journal worker, which logs from
    // its own thread); the queued writer above is the only console output path.
    if (reopenOut) {
        const int rc = ::_wfreopen_s(&reopened, L"NUL", L"w", stdout);
        if (rc != 0) {
            pti::logErr("[svc] --console: cannot detach stdout from CONOUT$ (errno %d)\n", rc);
            ok = false;
        }
    }
    if (reopenErr) {
        const int rc = ::_wfreopen_s(&reopened, L"NUL", L"w", stderr);
        if (rc != 0) {
            pti::logErr("[svc] --console: cannot detach stderr from CONOUT$ (errno %d)\n", rc);
            ok = false;
        }
    }
    return ok;
}

// Creates every missing directory on the way to `dir` ("D:\a\b").
void ensureDir(const std::wstring& dir) {
    for (size_t i = 3; i <= dir.size(); ++i) {
        if (i < dir.size() && dir[i] != L'\\' && dir[i] != L'/') continue;
        ::CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
    }
}

} // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* wargv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!wargv) return 1;

    // A windowless resident process has no console: if the runtime terminates the
    // process (unhandled exception, joinable std::thread destroyed), record why in
    // the log before the fail-fast, otherwise the only evidence is an exit code.
    std::set_terminate([] {
        if (auto ep = std::current_exception()) {
            try {
                std::rethrow_exception(ep);
            } catch (const std::exception& e) {
                pti::logErr("[svc] terminate: exception: %s\n", e.what());
            } catch (...) {
                pti::logErr("[svc] terminate: non-standard exception\n");
            }
        } else {
            pti::logErr("[svc] terminate without an active exception "
                        "(joinable std::thread destroyed?)\n");
        }
        if (g_log != INVALID_HANDLE_VALUE) ::FlushFileBuffers(g_log);
        std::abort();
    });

    std::wstring logPath;
    // The first argument that is not a switch is the database directory (see service.h);
    // the log lives next to the database so a support report has both in one place.
    for (int i = 1; i < argc; ++i) {
        if (wargv[i][0] == L'-') continue;
        std::wstring dir = wargv[i];
        while (dir.size() > 3 && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        if (!dir.empty()) {
            ensureDir(dir);
            logPath = dir + L"\\prettytext_srv.log";
        }
        break;
    }
    if (logPath.empty()) logPath = exeDir() + L"\\prettytext_srv.log";

    // Open the log through a handle and log via the sink. If the requested path is
    // unusable, fall back to %TEMP% so the service is never silent.
    bool opened = openLog(logPath);
    std::wstring usedLog = logPath;
    if (!opened) {
        usedLog = tempLogPath();
        opened = openLog(usedLog);
    }
    if (opened && !pti::registerInternalHandle(g_log)) { ::CloseHandle(g_log); return 1; }
    pti::setLogSink(fileSink);

    // The terminal mirror of --console. Set up after the sink (so a failure can be logged to
    // the file) and before the first line, so nothing is lost or printed twice.
    const bool wantConsole = haveArg(argc, wargv, L"--console");
    UINT       savedCp     = 0;
    const bool haveConsole = wantConsole && openConsole(savedCp);
    // Mirror to the terminal only through the queue (see consolePost); the file log is written by
    // the same sink, so both always show the same lines.
    if (haveConsole) pti::setLogSink(fileAndConsoleSink);

    std::vector<std::string> args;
    args.reserve((size_t)argc);
    for (int i = 0; i < argc; ++i) args.push_back(pti::toUtf8(std::wstring(wargv[i])));
    ::LocalFree(wargv);

    std::vector<char*> argv;
    argv.reserve(args.size());
    for (auto& s : args) argv.push_back(const_cast<char*>(s.c_str()));

    pti::logMsg("[svc] start (log=%ls, redirected=%d, requested=%ls, argc=%d)\n",
                usedLog.c_str(), opened ? 1 : 0, logPath.c_str(), argc);
    if (wantConsole) {
        if (haveConsole)
            pti::logMsg("[svc] --console: log mirrored to the terminal\n");
        else
            pti::logMsg("[svc] --console: terminal mirror unavailable; logging to the file "
                        "only\n");
    }
    const int rc = prettytextSrvMain(argc, argv.data());
    pti::logMsg("[svc] exit rc=%d\n", rc);
    // Drain the queued terminal output before the log handle goes away.
    stopConsoleWriter();
    if (haveConsole && savedCp) ::SetConsoleOutputCP(savedCp);
    if (g_log != INVALID_HANDLE_VALUE) {
        ::FlushFileBuffers(g_log);
        ::CloseHandle(g_log);
        g_log = INVALID_HANDLE_VALUE;
    }
    return rc;
}
