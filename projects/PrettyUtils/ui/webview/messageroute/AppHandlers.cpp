#include "stdafx.h"
#include <ws2tcpip.h>
#include "AppHandlers.h"
#include "CalendarHandlers.h"
#include "FileMessageHander.h"
#include "FileUnlock.h"
#include "DiskCleanup.h"
#include "GifRecorder.h"
#include "ProcessSampler.h"
#include "PrettyUtils/base/common/TaskManager.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"
#include "PrettyUtils/helper/wintools.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"
#include "PrettyUtils/ui/webview/WebAppBundle.h"
#include "PrettyUtils/base/auth/AuthApi.h"
#include "PrettyUtils/base/auth/AuthSession.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"
#include "TauriEventBridge.h"
#include "PrettyUtils/ui/print/ImagePrint.h"
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <mutex>
#include <psapi.h>
#include <winhttp.h>
#include <shellapi.h>
#include <shlobj.h>
#include <fstream>
#include <filesystem>
#include <stdexcept>

namespace fs = std::filesystem;

// UI language chosen in the app's settings (see SetUiLanguageOverride). Guarded by a mutex
// because the bridge handler may run on a different thread than the settings write.
namespace {
std::mutex& UiLanguageMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::string& UiLanguageValue()
{
    static std::string value;
    return value;
}
} // namespace

void SetUiLanguageOverride(const std::string& code)
{
    std::lock_guard<std::mutex> lock(UiLanguageMutex());
    UiLanguageValue() = code;
}

// Global tracking variables
static FILETIME g_preIdleTime = {0}, g_preKernelTime = {0}, g_preUserTime = {0};

ULONGLONG SubtractTimes(const FILETIME& a, const FILETIME& b) {
    LARGE_INTEGER la, lb;
    la.LowPart = a.dwLowDateTime; la.HighPart = a.dwHighDateTime;
    lb.LowPart = b.dwLowDateTime; lb.HighPart = b.dwHighDateTime;
    return la.QuadPart - lb.QuadPart;
}

double GetGlobalCPUUsage() {
    FILETIME idleTime, kernelTime, userTime;
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime)) return 0.0;
    ULONGLONG idleDiff = SubtractTimes(idleTime, g_preIdleTime);
    ULONGLONG kernelDiff = SubtractTimes(kernelTime, g_preKernelTime);
    ULONGLONG userDiff = SubtractTimes(userTime, g_preUserTime);
    ULONGLONG totalDiff = kernelDiff + userDiff;
    double usage = 0.0;
    if (totalDiff > 0) usage = 100.0 * (double)(totalDiff - idleDiff) / (double)totalDiff;
    g_preIdleTime = idleTime; g_preKernelTime = kernelTime; g_preUserTime = userTime;
    return usage;
}

void InitializeSystemMonitors() {
    GetGlobalCPUUsage();
}

json GetSystemStats() {
    double cpu_usage = GetGlobalCPUUsage();

    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    GlobalMemoryStatusEx(&memInfo);
    uint64_t total_memory = memInfo.ullTotalPhys;
    uint64_t used_memory = memInfo.ullTotalPhys - memInfo.ullAvailPhys;

    ULONG64 currInBytes = 0, currOutBytes = 0;
    PMIB_IF_TABLE2 pIfTable = NULL;
    if (GetIfTable2(&pIfTable) == NO_ERROR) {
        for (ULONG i = 0; i < pIfTable->NumEntries; i++) {
            if (pIfTable->Table[i].Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (pIfTable->Table[i].OperStatus != IfOperStatusUp) continue;
            currInBytes += pIfTable->Table[i].InOctets;
            currOutBytes += pIfTable->Table[i].OutOctets;
        }
        FreeMibTable(pIfTable);
    }
    
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);

    std::string ip_address = "Disconnected";
    ULONG outBufLen = 15000;
    PIP_ADAPTER_ADDRESSES pAddresses = (IP_ADAPTER_ADDRESSES*)malloc(outBufLen);
    if (pAddresses) {
        if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME, NULL, pAddresses, &outBufLen) == NO_ERROR) {
            for (PIP_ADAPTER_ADDRESSES pCurrAddresses = pAddresses; pCurrAddresses != NULL; pCurrAddresses = pCurrAddresses->Next) {
                if (pCurrAddresses->OperStatus != IfOperStatusUp) continue;
                if (pCurrAddresses->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;

                for (PIP_ADAPTER_UNICAST_ADDRESS pUnicast = pCurrAddresses->FirstUnicastAddress; pUnicast != NULL; pUnicast = pUnicast->Next) {
                    if (pUnicast->Address.lpSockaddr->sa_family == AF_INET) {
                        char buf[INET_ADDRSTRLEN];
                        sockaddr_in* sa_in = (sockaddr_in*)pUnicast->Address.lpSockaddr;
                        inet_ntop(AF_INET, &(sa_in->sin_addr), buf, sizeof(buf));
                        ip_address = buf;
                        goto found_ip;
                    }
                }
            }
        }
    found_ip:
        free(pAddresses);
    }
    
    json js;
    js["cpu_usage"] = cpu_usage;
    js["total_memory"] = total_memory;
    js["used_memory"] = used_memory;
    js["cpus_count"] = sysInfo.dwNumberOfProcessors;
    js["rx_bytes"] = currInBytes;
    js["tx_bytes"] = currOutBytes;
    js["ip_address"] = ip_address;
    return js;
}

json GetProcesses() {
    json j_processes = json::array();
    
    HANDLE hProcessSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hProcessSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe32;
        pe32.dwSize = sizeof(PROCESSENTRY32W);
        if (Process32FirstW(hProcessSnap, &pe32)) {
            do {
                if(pe32.th32ProcessID == 0) continue;
                json p;
                p["pid"] = pe32.th32ProcessID;
                p["parent_pid"] = pe32.th32ParentProcessID;
                
                std::wstring wname(pe32.szExeFile);
                std::string name(wname.begin(), wname.end());
                p["name"] = name;
                p["cpu_usage"] = 0.0; // Pseudo
                
                uint64_t mem = 0;
                HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe32.th32ProcessID);
                if (hProcess) {
                    PROCESS_MEMORY_COUNTERS_EX pmc = {};
                    pmc.cb = sizeof(pmc);
                    if (GetProcessMemoryInfo(hProcess,
                          reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                          sizeof(pmc))) {
                        mem = pmc.PrivateUsage;
                    }
                    CloseHandle(hProcess);
                }
                p["memory"] = mem;
                
                j_processes.push_back(p);
            } while (Process32NextW(hProcessSnap, &pe32));
        }
        CloseHandle(hProcessSnap);
    }
    
    json res;
    res["processes"] = j_processes;
    res["stats"] = GetSystemStats();
    return res;
}

json GetDiskUsage() {
    json j_disks = json::array();
    DWORD mydrives = 105;
    wchar_t lpBuffer[105];
    DWORD res = GetLogicalDriveStringsW(mydrives, lpBuffer);

    if (res > 0 && res <= mydrives) {
        wchar_t* drive = lpBuffer;
        while (*drive) {
            UINT type = GetDriveTypeW(drive);
            if (type == DRIVE_FIXED || type == DRIVE_REMOVABLE) {
                ULARGE_INTEGER freeBytes, totalBytes, totalFreeBytes;
                if (GetDiskFreeSpaceExW(drive, &freeBytes, &totalBytes, &totalFreeBytes)) {
                    json d;
                    std::wstring driveW(drive);
                    std::string drivePath(driveW.begin(), driveW.end());
                    d["path"] = drivePath.substr(0,1);
                    d["total"] = totalBytes.QuadPart;
                    d["free"] = freeBytes.QuadPart;
                    d["used"] = totalBytes.QuadPart - freeBytes.QuadPart;
                    j_disks.push_back(d);
                }
            }
            drive += lstrlenW(drive) + 1;
        }
    }
    return j_disks;
}

// The host window of the calling webview, falling back to the active window.
static HWND ResolveMainWindow(IWebViewInst* inst) {
    if (inst != nullptr) {
        HWND parent = inst->GetParentWindow();
        if (parent != nullptr) return parent;
    }
    HWND mainWin = ::GetActiveWindow();
    if (mainWin == nullptr) mainWin = ::GetForegroundWindow();
    return mainWin;
}

// Dispatch `job` to the worker thread and reply on the UI thread.  Mirrors the
// helper of the same name in ProcessSampler.cpp.
static void RunInWorkerAndReply(const JsCallInfo& callInfo,
                                const std::function<json()>& job) {
    TaskManager::Singleton().PostWorkerTask([callInfo, job]() {
        json res;
        try {
            res = job();
        } catch (const std::exception& e) {
            JsCallParser::InvokeTauriErrorCallback(
                callInfo, std::string("app handler error: ") + e.what());
            return;
        } catch (...) {
            JsCallParser::InvokeTauriErrorCallback(callInfo, "app handler error");
            return;
        }
        TaskManager::Singleton().PostUITask([callInfo, res]() {
            JsCallParser::InvokeTauriCallback(callInfo, res);
        });
    });
}


namespace {

std::string AuthField(const json& object, const char* key) {
    if (!object.is_object()) return std::string();
    auto it = object.find(key);
    return (it != object.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

std::string AuthServerOrDefault(const json& payload) {
    std::string server = AuthField(payload, "serverUrl");
    if (server.empty()) {
        server = PrettyUtil::RemoteSyncDb::Singleton().ServerUrl();
    }
    return prettytext_auth::AuthBaseFromSyncUrl(server);
}

// Web pages get the account operations as JSON; the work itself lives in
// AuthSession so the native account UI runs the exact same code path.
json AccountResultJson(const prettytext_auth::AccountResult& result) {
    json out = json::object();
    out["ok"] = result.ok;
    out["status"] = result.status;
    if (!result.error.empty()) out["error"] = result.error;
    if (!result.code.empty()) out["code"] = result.code;
    if (result.ok) out["account"] = result.account;
    return out;
}

json MissingFields() {
    json out = json::object();
    out["ok"] = false;
    out["error"] = "missing fields";
    return out;
}

// Password reset still reports the raw request result.
json AuthFailure(const prettytext_auth::Result& result) {
    json out = json::object();
    out["ok"] = false;
    out["status"] = result.status;
    out["error"] = result.error;
    const std::string code = prettytext_auth::JsonString(result.body, "error");
    if (!code.empty()) out["code"] = code;
    return out;
}

}  // namespace


// Auth changes reopen the sync database. Run them on the serial worker so they
// cannot overlap a manual sync round, which uses the same store.
static void RunInSerialWorkerAndReply(const JsCallInfo& callInfo,
                                      const std::function<json()>& job) {
    TaskManager::Singleton().PostSerialWorkerTask([callInfo, job]() {
        json res;
        try {
            res = job();
        } catch (const std::exception& e) {
            JsCallParser::InvokeTauriErrorCallback(
                callInfo, std::string("auth handler error: ") + e.what());
            return;
        } catch (...) {
            JsCallParser::InvokeTauriErrorCallback(callInfo, "auth handler error");
            return;
        }
        TaskManager::Singleton().PostUITask([callInfo, res]() {
            JsCallParser::InvokeTauriCallback(callInfo, res);
        });
    });
}


void RegisterAppHandlers(TauriBridge& bridge) {
    // Web app bundle (webapps.zip) upgrade: report the host API and active
    // bundle so the front end can gate features, and allow an on-demand check.
    bridge.RegisterHandler("webapp_bundle_info", [](const json&) -> json {
        auto& bundle = WebAppBundle::Instance();
        bundle.Initialize();
        json out = json::object();
        out["api"] = WebAppBundle::kHostApi;
        out["builtinApi"] = bundle.BaselineApi();
        out["version"] = bundle.ActiveVersion();
        out["fromDisk"] = bundle.HasActiveBundle();
        return out;
    });

    // Identifier of this process run. Pages use it to scope data that must not live past a
    // restart: the AI page keeps its conversation in localStorage, but only for this run.
    bridge.RegisterHandler("app_session_id", [](const json&) -> json {
        static const std::string id = []() {
            LARGE_INTEGER counter{};
            ::QueryPerformanceCounter(&counter);
            char buf[64] = {};
            std::snprintf(buf, sizeof(buf), "%llx-%llx",
                static_cast<unsigned long long>(counter.QuadPart),
                static_cast<unsigned long long>(::GetCurrentProcessId()));
            return std::string(buf);
        }();
        return id;
    });

    // Download and activate a newer web app bundle when one is published.
    // Blocking network work, so it runs on a worker thread; the reply is posted
    // back to the UI thread by RunInWorkerAndReply.
    bridge.RegisterAsyncHandler("webapp_bundle_check", [](const JsCallInfo& ci) {
        RunInWorkerAndReply(ci, []() -> json {
            std::string error;
            const bool ok = WebAppBundle::Instance().EnsureLatest(&error);
            json out = json::object();
            out["ok"] = ok;
            out["api"] = WebAppBundle::kHostApi;
            out["builtinApi"] = WebAppBundle::Instance().BaselineApi();
            out["version"] = WebAppBundle::Instance().ActiveVersion();
            out["fromDisk"] = WebAppBundle::Instance().HasActiveBundle();
            if (!ok && !error.empty()) out["error"] = error;
            return out;
        });
    });

    // ---- account login / registration -------------------------------------
    bridge.RegisterHandler("auth_status", [](const json&) -> json {
        const prettytext_auth::AccountStatus status = prettytext_auth::QueryAccountStatus();

        json out = json::object();
        out["configured"] = status.configured;
        out["accountId"] = status.accountId;
        out["email"] = status.email;
        out["displayName"] = status.displayName;
        out["expiresAt"] = status.expiresAt;
        out["serverUrl"] = status.serverUrl;
        if (!status.error.empty()) out["error"] = status.error;
        return out;
    });

    bridge.RegisterAsyncHandler("auth_register", [](const JsCallInfo& ci) {
        RunInSerialWorkerAndReply(ci, [paras = ci.paras]() -> json {
            const std::string server = AuthServerOrDefault(paras);
            const std::string email = AuthField(paras, "email");
            const std::string password = AuthField(paras, "password");
            const std::string name = AuthField(paras, "displayName");
            if (server.empty() || email.empty() || password.empty()) {
                return MissingFields();
            }

            return AccountResultJson(prettytext_auth::SignUp(server, email, password, name));
        });
    });

    bridge.RegisterAsyncHandler("auth_login", [](const JsCallInfo& ci) {
        RunInSerialWorkerAndReply(ci, [paras = ci.paras]() -> json {
            const std::string server = AuthServerOrDefault(paras);
            const std::string email = AuthField(paras, "email");
            const std::string password = AuthField(paras, "password");
            if (server.empty() || email.empty() || password.empty()) {
                return MissingFields();
            }

            return AccountResultJson(prettytext_auth::SignIn(server, email, password));
        });
    });

    bridge.RegisterAsyncHandler("auth_logout", [](const JsCallInfo& ci) {
        RunInSerialWorkerAndReply(ci, []() -> json {
            return AccountResultJson(prettytext_auth::SignOut());
        });
    });

    bridge.RegisterAsyncHandler("auth_forgot_password", [](const JsCallInfo& ci) {
        RunInSerialWorkerAndReply(ci, [paras = ci.paras]() -> json {
            return AccountResultJson(prettytext_auth::RequestPasswordReset(
                AuthServerOrDefault(paras), AuthField(paras, "email")));
        });
    });

    bridge.RegisterAsyncHandler("auth_reset_password", [](const JsCallInfo& ci) {
        RunInSerialWorkerAndReply(ci, [paras = ci.paras]() -> json {
            const auto result = prettytext_auth::ResetPassword(
                AuthServerOrDefault(paras), AuthField(paras, "token"),
                AuthField(paras, "newPassword"));
            if (!result.ok) return AuthFailure(result);
            json out = json::object();
            out["ok"] = true;
            return out;
        });
    });

    bridge.RegisterHandler("get_system_stats", [](const json& payload) -> json {
        return GetSystemStats();
    });

    // Current user UI language as a BCP-47 locale name, e.g. "zh-CN".
    //
    // The language picked in Settings wins: the pages ask for this before their first
    // render, so a stored choice has to be answered here. "system" (and an unset value)
    // leaves the OS in charge, which is the default.
    bridge.RegisterHandler("get_system_language", [](const json& payload) -> json {
        {
            std::lock_guard<std::mutex> lock(UiLanguageMutex());
            if (!UiLanguageValue().empty()) return UiLanguageValue();
        }
        const LANGID langId = GetUserDefaultUILanguage();
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
        if (LCIDToLocaleName(MAKELCID(langId, SORT_DEFAULT), locale,
                             LOCALE_NAME_MAX_LENGTH, 0) == 0) {
            return std::string();
        }
        return w2utf(locale);
    });

    // Account name of the user the client runs as (e.g. for the launcher greeting). Empty
    // when Windows does not expose one, which the callers treat as "no name to show".
    bridge.RegisterHandler("get_system_user", [](const json& payload) -> json {
        wchar_t name[256] = {};
        DWORD   size      = 256;
        if (!::GetUserNameW(name, &size)) return std::string();
        return w2utf(name);
    });

    bridge.RegisterHandler("get_processes", [](const json& payload) -> json {
        return GetProcesses();
    });

    bridge.RegisterHandler("kill_process", [](const json& payload) -> json {
        bool killed = false;
        if (payload.is_object()) {
            uint32_t pid = payload.value("pid", 0);
            if(pid != 0) {
                HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
                if(hp) {
                    killed = (TerminateProcess(hp, 1) != 0);
                    CloseHandle(hp);
                }
            }
        }
        return killed;
    });

    bridge.RegisterHandler("get_disk_usage", [](const json& payload) -> json {
        return GetDiskUsage();
    });



    bridge.RegisterHandler("open_system_setting", [](const json& payload) -> json {

        if (payload.is_object()) {
            std::string setting = payload.value("setting", "");
            if(setting == "network") ShellExecuteA(NULL, "open", "ms-settings:network", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "apps") ShellExecuteA(NULL, "open", "ms-settings:appsfeatures", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "control_panel") ShellExecuteA(NULL, "open", "control", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "env_vars") ShellExecuteA(NULL, "open", "rundll32.exe", "sysdm.cpl,EditEnvironmentVariables", NULL, SW_SHOWNORMAL);
            else if(setting == "network_connections")
                ShellExecuteA(NULL, "open", "control.exe", "ncpa.cpl", NULL, SW_SHOWNORMAL);
            else if(setting == "network_proxy") ShellExecuteA(NULL, "open", "ms-settings:network-proxy", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "desktop_settings") ShellExecuteA(NULL, "open", "desk.cpl", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "mouse_settings") ShellExecuteA(NULL, "open", "main.cpl", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "power_options") ShellExecuteA(NULL, "open", "control", "/name Microsoft.PowerOptions", NULL, SW_SHOWNORMAL);
            else if(setting == "event_viewer") ShellExecuteA(NULL, "open", "eventvwr", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "task_manager") ShellExecuteA(NULL, "open", "taskmgr", NULL, NULL, SW_SHOWNORMAL);
            else if(setting == "resource_monitor") ShellExecuteA(NULL, "open", "resmon", NULL, NULL, SW_SHOWNORMAL);
        }
        return nullptr;
    });

    // System Hub webapp: open a Windows settings URI (ms-settings:...), a
    // control-panel applet or an MMC/EXE tool. The page owns the catalogue, so
    // native just hands the target and optional arguments to the shell.
    // Raise the app window and give it focus.  Async: it has to run on the UI
    // thread, which owns the window and whose input queue is joined.
    bridge.RegisterAsyncHandler("bring_app_to_front", [](const JsCallInfo& ci) {
        const JsCallInfo info = ci;
        TaskManager::Singleton().PostUITask([info]() {
            BringToFront(ResolveMainWindow(info.inst));
            JsCallParser::InvokeTauriCallback(info, json(true));
        });
    });

    // Minimize the app window; async because a window belongs to the UI thread.
    bridge.RegisterAsyncHandler("minimize_app_window", [](const JsCallInfo& ci) {
        const JsCallInfo info = ci;
        TaskManager::Singleton().PostUITask([info]() {
            ShowWindow(ResolveMainWindow(info.inst), SW_MINIMIZE);
            JsCallParser::InvokeTauriCallback(info, json(true));
        });
    });

    // Restart the whole client so settings that only apply at startup take
    // effect. Mark the restart flag and run the host's normal exit path; the
    // host launches the fresh process once its message loop has stopped, so the
    // current instance saves and closes before the replacement starts.
    bridge.RegisterAsyncHandler("restart_app", [](const JsCallInfo& ci) {
        TaskManager::Singleton().PostUITask([] {
            auto* globalData = ZwBaseGetGlobalData();
            globalData->SetIsNeedRestart(true);
            if (!globalData->RequestExit()) {
                globalData->SetIsNeedRestart(false);
                LOG(ERROR) << "restart: host exit request is unavailable";
            }
        });
    });

    // Select a file in a File Explorer window.  ShellExecuteW goes to the worker
    // thread; the reply comes back on the UI thread.
    bridge.RegisterAsyncHandler("select_file_in_explorer", [](const JsCallInfo& ci) {
        std::string path;
        if (ci.paras.is_object()) {
            auto it = ci.paras.find("path");
            if (it != ci.paras.end() && it->is_string()) path = it->get<std::string>();
        }
        if (path.empty()) {
            JsCallParser::InvokeTauriErrorCallback(
                ci, "select_file_in_explorer: missing or invalid 'path'");
            return;
        }
        RunInWorkerAndReply(ci, [path]() { return taskmgr::OpenFileLocation(0, path); });
    });

    // Open a file with its associated default program (ShellExecuteW "open").
    bridge.RegisterHandler("open_file", [](const json& payload) -> json {
        std::string path;
        if (payload.is_object()) {
            auto it = payload.find("path");
            if (it != payload.end() && it->is_string()) path = it->get<std::string>();
        }
        if (path.empty()) return false;
        const std::wstring wide = utf2w(path);
        const HINSTANCE r = ::ShellExecuteW(nullptr, L"open", wide.c_str(),
                                            nullptr, nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<intptr_t>(r) > 32;
    });


    bridge.RegisterHandler("run_command", [](const json& payload) -> json {
        if (payload.is_object() && payload.contains("cmd")) {
            std::string cmd = payload["cmd"].get<std::string>();
            // Use _popen to execute command and capture stdout
            // Note: This is a synchronous call within the bridge's handler thread
            FILE* pipe = _popen(cmd.c_str(), "r");
            if (!pipe) return "Error: Could not execute command.";

            char buffer[256];
            std::string output;
            while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
                output += buffer;
            }
            _pclose(pipe);
            return output;
        }
        return "Error: Invalid command payload.";
    });

    // Task Manager webapp (independent page): process tree sampling, per-process
    // detail, end task / kill tree / open file location. All registered async.
    taskmgr::RegisterTaskManagerHandlers(bridge);

   

    // GIF Recorder webapp (independent page): the capture and GIF encoding are
    // client-side; only the Save As dialog and the Explorer reveal are native.
    gifrecorder::RegisterGifRecorderHandlers(bridge);

    // File Unlock webapp (independent page): scan a dropped file for locking
    // processes and terminate them to release the lock.
    fileunlock::RegisterFileUnlockHandlers(bridge);

    // Disk Cleanup webapp (independent page): the category catalog lives here;
    // scanning and deleting arrive with the later phases.
    diskcleanup::RegisterDiskCleanupHandlers(bridge);

    // Calendar webapp (independent page): event CRUD over the shared sync store.
    calendar::RegisterCalendarHandlers(bridge);

    // Common dir_* commands that need the async path (modal dialogs): dir_select.
    FileMessageHander::RegisterAsyncHandlers(bridge);

    // Print the currently viewed image: native preview + settings + GDI print.
    // The page passes a decodable file path (the original image, or a PNG it
    // exported); the preview window then drives the actual job itself.
    bridge.RegisterAsyncHandler("print_image", [](const JsCallInfo& ci) {
        const JsCallInfo info = ci;
        std::wstring path;
        std::wstring title;
        if (ci.paras.is_object()) {
            auto pathIt = ci.paras.find("path");
            if (pathIt != ci.paras.end() && pathIt->is_string()) {
                path = utf2w(pathIt->get<std::string>());
            }
            auto titleIt = ci.paras.find("title");
            if (titleIt != ci.paras.end() && titleIt->is_string()) {
                title = utf2w(titleIt->get<std::string>());
            }
        }
        IWebViewInst* inst = ci.inst;
        TaskManager::Singleton().PostUITask([info, inst, path, title]() {
            image_print::PrintSource source;
            source.path = path;
            source.title = title;
            const HWND owner = (inst != nullptr) ? inst->GetParentWindow() : nullptr;
            const bool ok = image_print::ShowPrintPreview(owner, source);
            JsCallParser::InvokeTauriCallback(info, json(ok));
        });
    });
}
