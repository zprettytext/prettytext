#include "pch.h"
#include <appmodel.h>
#include "wil/resource.h"
#include "PrettyUtils/PrettyUtils.h"
#include "chromium/base/command_line.h"

#include <elements/elementui.hpp>
#include <elements/support/resource_paths.hpp>
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"
#include "PrettyUtils/base/common/ZwMiniDump.h"
#include "PrettyUtils/base/algorithm/Encrypt.h"
#include "PrettyTextContainer.h"
#include "Resource.h"
#include "TrayIcon.h"
#include "TaskbarJumpList.h"

#ifndef FINAL_RELEASE
#define SingleInstanceMapFileName L"PrettyTextSingleInstanceDebug"
#else
#define SingleInstanceMapFileName L"PrettyTextSingleInstance"
#endif

typedef struct _tagPrettyTextMapInfo {
    HWND hMainWnd;
    wchar_t szOpenFilePath[1024];
    wchar_t szTask[64];
}PrettyTextMapInfo;

// 用于通知已运行实例打开拖拽到快捷方式上的文件
#define ID_NOTIFY_OPENFILE 22828
// 已运行实例收到任务栏跳转列表任务（--task=<id>）时使用的通知
#define ID_NOTIFY_TASK 22829

// 已运行实例接收"打开文件"通知所需的上下文
struct OpenFileNotifyContext {
    HANDLE hSingleInstMapFile = nullptr;
    PrettyTextContainer *app  = nullptr;
};
static OpenFileNotifyContext g_openFileNotify;
static WNDPROC g_prevMainWndProc = nullptr;

static TrayIcon g_trayIcon;

static HICON LoadTrayIcon()
{
    const int cx = ::GetSystemMetrics(SM_CXSMICON);
    const int cy = ::GetSystemMetrics(SM_CYSMICON);
    HICON icon = static_cast<HICON>(::LoadImageW(::GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(IDI_PRETTYUIDEMO), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR | LR_SHARED));
    if (nullptr == icon) {
        LOG(ERROR) << "PrettyText: failed to load the tray icon, error=" << ::GetLastError();
    }
    return icon;
}

// Brings a hidden or minimized window back. Also runs before the save prompt:
// that prompt is a layer of the main window, so a hidden window would hide it.
static void ShowMainWindow(HWND hwnd)
{
    if (nullptr == hwnd) {
        return;
    }
    if (::IsIconic(hwnd)) {
        ::ShowWindow(hwnd, SW_RESTORE);
    }
    else {
        ::ShowWindow(hwnd, SW_SHOW);
    }
    ::SetForegroundWindow(hwnd);
}

// Runs the shutdown sequence: save prompt, then the tray icon is removed and the
// message loop stops. Cancelling the prompt leaves the app running.
static void RequestExit(HWND hwnd)
{
    PrettyTextContainer* app = g_openFileNotify.app;
    if (nullptr == app || nullptr == hwnd) {
        LOG(ERROR) << "PrettyText: exit requested before the app was ready";
        return;
    }
    ShowMainWindow(hwnd);
    app->OnExitApp([app] {
        g_trayIcon.Destroy();
        app->stop();
    });
}

// Jump list tasks reach the app as --task=<id>; the id constants live in
// TaskbarJumpList.h next to the registration that produces them.
static bool ParseTaskArgument(const wchar_t* arg, std::wstring& task)
{
    static constexpr wchar_t kPrefix[] = L"--task=";
    constexpr size_t kPrefixLength = _countof(kPrefix) - 1;
    if (0 != ::wcsncmp(arg, kPrefix, kPrefixLength)) {
        return false;
    }
    task = arg + kPrefixLength;
    return !task.empty();
}

static void ExecuteTask(const std::wstring& task)
{
    PrettyTextContainer* app = g_openFileNotify.app;
    if (nullptr == app || nullptr == app->GetView()) {
        LOG(WARNING) << "PrettyText: task dispatched before the app is ready";
        return;
    }

    const struct {
        const wchar_t* id;
        int64_t        command;
    } kCommands[] = {
        { kTaskExit, PrettyText_CmdExit },
    };
    for (const auto& entry : kCommands) {
        if (task == entry.id) {
            app->GetView()->notify(event_para(0, entry.command));
            return;
        }
    }
    LOG(WARNING) << "PrettyText: unknown jump list task: " << ZW_W2UTF(task);
}

LRESULT CALLBACK PrettyTextMainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_trayIcon.HandleWindowMessage(msg, wParam, lParam)) {
        return 0;
    }

    if (msg == PRETTYTEXT_WM_EXIT) {
        RequestExit(hWnd);
        return 0;
    }

    if (msg == ID_NOTIFY_TASK) {
        if (g_openFileNotify.hSingleInstMapFile && g_openFileNotify.app) {
            PrettyTextMapInfo *pMapInfo = (PrettyTextMapInfo *)MapViewOfFile(
                g_openFileNotify.hSingleInstMapFile, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
            if (pMapInfo) {
                const std::wstring task = pMapInfo->szTask;
                UnmapViewOfFile(pMapInfo);
                if (!task.empty()) {
                    // Deferred: this message comes from another process and the
                    // command may open a dialog.
                    g_openFileNotify.app->GetView()->PostTask([task] { ExecuteTask(task); });
                }
            }
        }
        return 0;
    }

    if (msg == ID_NOTIFY_OPENFILE) {
        if (g_openFileNotify.hSingleInstMapFile && g_openFileNotify.app) {
            PrettyTextMapInfo *pMapInfo = (PrettyTextMapInfo *)MapViewOfFile(
                g_openFileNotify.hSingleInstMapFile, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
            if (pMapInfo) {
                if (pMapInfo->szOpenFilePath[0] != L'\0') {
                    g_openFileNotify.app->OpenFile(pMapInfo->szOpenFilePath);
                }
                UnmapViewOfFile(pMapInfo);
            }
        }
        return 0;
    }

    if (g_prevMainWndProc) {
        return g_prevMainWndProc(hWnd, msg, wParam, lParam);
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

std::basic_ostream<char, struct std::char_traits<char> >* logging::g_swallow_stream; //fix compile error

bool CheckInstanceAlreadyRun(wil::unique_handle &hSingleInstMapFile)
{
    hSingleInstMapFile.reset(
        CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, SingleInstanceMapFileName));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        PrettyTextMapInfo *pMapInfo
            = (PrettyTextMapInfo *)MapViewOfFile(hSingleInstMapFile.get(), FILE_MAP_ALL_ACCESS, 0, 0, 4096);
        ZWASSERT(pMapInfo != nullptr);

        WINDOWPLACEMENT *pWndpl = NULL;

        WINDOWPLACEMENT wpm;
        pWndpl = &wpm;
        ::GetWindowPlacement(pMapInfo->hMainWnd, &wpm);
        if (pWndpl) {
            LPWSTR *szArglist = NULL;
            int nArgs         = 0;
            szArglist         = CommandLineToArgvW(GetCommandLineW(), &nArgs);
            if (NULL != szArglist) {
                  if (nArgs > 1) {
                      // Only one of the two fields is used per notification; clear
                      // the other so a stale request can never be replayed.
                      pMapInfo->szOpenFilePath[0] = L'\0';
                      pMapInfo->szTask[0]         = L'\0';

                      std::wstring task;
                      if (ParseTaskArgument(szArglist[1], task)) {
                          wcscpy_s(pMapInfo->szTask, task.c_str());
                          ::SendMessage(pMapInfo->hMainWnd, ID_NOTIFY_TASK, 0, 0);
                      }
                      else {
                          wcscpy_s(pMapInfo->szOpenFilePath, szArglist[1]);
                          ::SendMessage(pMapInfo->hMainWnd, ID_NOTIFY_OPENFILE, 0, 0);
                      }
                  }
            }
            LocalFree(szArglist);

            // 最小化或收在托盘时恢复；未最小化时不动窗口大小和位置，下面 SetForegroundWindow 直接激活即可
            if (::IsIconic(pMapInfo->hMainWnd)) {
                ::ShowWindow(pMapInfo->hMainWnd, SW_RESTORE);
            }
            else if (!::IsWindowVisible(pMapInfo->hMainWnd)) {
                ::ShowWindow(pMapInfo->hMainWnd, SW_SHOW);
            }
            //::FlashWindow(*pHwnd,TRUE);

            HWND hCurWnd  = ::GetForegroundWindow();
            DWORD dwMyID  = ::GetCurrentThreadId();
            DWORD dwCurID = ::GetWindowThreadProcessId(hCurWnd, NULL);
            ::AttachThreadInput(dwCurID, dwMyID, TRUE);
            ::SetForegroundWindow(pMapInfo->hMainWnd);
            ::AttachThreadInput(dwCurID, dwMyID, FALSE);
        }

        UnmapViewOfFile(pMapInfo);
        return false;
    }
    return true;
}

//#define  USE_CHROME_LOOP 

void RedirectIOToConsole()
{
  if (AllocConsole()) {
    FILE *pFile = nullptr;

    freopen_s(&pFile, "CONOUT$", "w", stdout);
    freopen_s(&pFile, "CONIN$", "r", stdin);
    freopen_s(&pFile, "CONOUT$", "w", stderr);
    SetConsoleTitle(L"调试输出窗口");
  }
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                     _In_opt_ HINSTANCE hPrevInstance,
                     _In_ LPWSTR    lpCmdLine,
                     _In_ int       nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);
    SetThreadName(L"main_thread");
  
    /*if (IsDebuggerPresent())
    {
      RedirectIOToConsole();
    }*/
   
  wil::unique_handle  hSingleInstMapFile;
  if (!CheckInstanceAlreadyRun(hSingleInstMapFile))
  {
      return -1;
  }

  // The jump list also exists for a closed (pinned) app. Its Exit task must not
  // start a window just to run the shutdown path again.
  {
      int argc = 0;
      LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
      std::wstring task;
      const bool exitRequested =
          nullptr != argv && argc > 1 && ParseTaskArgument(argv[1], task) && task == kTaskExit;
      if (nullptr != argv) {
          LocalFree(argv);
      }
      if (exitRequested) {
          return 0;
      }
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  OleInitialize(nullptr);
  
#ifdef USE_CHROME_LOOP
  base::App::CreateInstance();
#endif

  base::CommandLine::Init(0, nullptr);
  ZwMiniDump  miniDump(_T(BIN_PRODUCT_NAME), IsPublicInstall() || ZwBaseGetGlobalData()->IsRunningAsMSIX());
  miniDump.EnableDump();
  miniDump.SetRestartCleanupFunction([&hSingleInstMapFile] { hSingleInstMapFile.reset(); });
  InitLogging(BIN_PRODUCT_NAME);
  DLOG(INFO) << "prettytext started";

  // Device id for telemetry: the Windows MachineGuid, read with a single
  // registry lookup (no WMI, no COM, no worker thread needed).
  telemetry::TelemetryConfig telemetryConfig;
  telemetryConfig.client_id = GetHardwareSerialNumber();
  telemetry::Telemetry::initialize(telemetryConfig);

  telemetry::Telemetry::record_app_start(true,0);
  //ZWASSERT(false);

  //DLOG(INFO) << "Found cookies";
  //LOG(INFO) << "This is an informational message.";
  /* DLOG_IS_ON(INFO);
   PLOG(ERROR) << "Couldn't do foo";
   DPLOG(ERROR) << "Couldn't do foo";*/
  auto* view_ = new view;
  auto* _app = new PrettyTextContainer("PrettyText", view_);
  //auto pwd = std::filesystem::path("F:/opensrc/elements_master/build/examples/buttons/Debug/resources");
  //add_search_path(pwd);
  TaskManager::Singleton().Init();
  DWriteFontMgr::Singleton().Init();
  EditorApp_Init(view_);
  if (EditorApp_InstallNewPackage()) {
      return 0;
  }

  view_->RegisterEventHandler(win_close, 0, [_app](const event_para &p,event_out_para&, bool &h) {
#ifdef USE_CHROME_LOOP
    base::App::GetInstance()->QuitApp();
#else
      // Closing only hides the window to the notification area. File > Exit and
      // the tray menu post PRETTYTEXT_WM_EXIT, which runs the real shutdown.
      if (g_trayIcon.IsCreated()) {
          ::ShowWindow(_app->GetView()->GetHostWindow(), SW_HIDE);
      }
      else {
          // Without an icon there would be no way back; exit like before.
          _app->OnExitApp([_app] {
              _app->stop();
          });
      }
      h = true;
#endif
    
  });

  view_->RegisterEventHandler(win_active, 0, [&_app](const event_para& p, event_out_para&, bool& h) {
    _app->OnActive((bool)p.lp);
    h = true;
  });
 
 
  auto* _win = new window;
  view_->set_contrainer(_win);
  
  WINDOWPLACEMENT wp = { 0 };
  wp.length = sizeof(WINDOWPLACEMENT);
  WINDOWPLACEMENT* pWp = nullptr;       
  if (EditorApp_GetLastWindowPlacement(wp)) {
      pWp = &wp; 
  }

  _win->create_window(_app->name(), pWp);
  _app->InitView(*view_);
  EditorApp_InitView(view_);
  ZwBaseGetGlobalData()->SetRequestExitClosure([_app] { _app->RequestExit(); });

  // Start on the Home app so the window never opens without a tab.
  _app->OpenApp(EditorAppType_Home);

  // A jump list task is executed once the message loop is running; any other
  // argument keeps the existing behavior of opening it as a file.
  std::wstring startupTask;
  LPWSTR *szArglist = NULL;
  int nArgs         = 0;
  szArglist         = CommandLineToArgvW(GetCommandLineW(), &nArgs);
  if (NULL != szArglist) {
    if (nArgs > 1) {
      if (!ParseTaskArgument(szArglist[1], startupTask)) {
        _app->OpenFile(szArglist[1]);
      }
    }
    LocalFree(szArglist);
  }
  
  HWND* pHwnd = (HWND*)MapViewOfFile(hSingleInstMapFile.get(), FILE_MAP_ALL_ACCESS, 0, 0, 4096);
  *pHwnd = _win->GetHostWindow();

  UnmapViewOfFile(pHwnd);
  EditorApp_SetMainWin(_win->GetHostWindow());

  // 子类化主窗口，处理第二个实例发来的 ID_NOTIFY_OPENFILE，从而打开拖拽到快捷方式上的文件
  HWND hMainWnd = _win->GetHostWindow();
  g_openFileNotify.hSingleInstMapFile = hSingleInstMapFile.get();
  g_openFileNotify.app                = _app;
  g_prevMainWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtr(
      hMainWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&PrettyTextMainWndProc)));

  // The icon lives as long as the process; its commands are dispatched through
  // the window proc installed above.
  g_trayIcon.Create(hMainWnd, LoadTrayIcon(), ZW_UTF2W(_app->name()),
      [hMainWnd](UINT cmd) {
          if (TrayIcon::command_show_window == cmd) {
              ShowMainWindow(hMainWnd);
          }
          else if (TrayIcon::command_exit == cmd) {
              ::PostMessageW(hMainWnd, PRETTYTEXT_WM_EXIT, 0, 0);
          }
      });

  // User task under the taskbar button's jump list: exit.
  InstallTaskbarJumpList();

  if (!startupTask.empty()) {
    view_->PostTask([startupTask] { ExecuteTask(startupTask); });
  }

#ifdef USE_CHROME_LOOP
  base::App::GetInstance()->Run();
#else
  _app->run();
#endif

  element_ui::CommonUI::Singleton().DeInit();
 /* delete view_;
  delete _app;
  delete _win;*/
  Encrypt::GetInstance().DestroyCryptSession();
  DirectDeviceFactory::SingleInstance().DeInit();
  if (ZwBaseGetGlobalData()->GetIsNeedRestart())
  {
    RestartApplication();
  }
  else
  {
    ZwBaseGetGlobalData()->RunExitClosure();
  }
  return 0;
  //CoUninitialize();
}
