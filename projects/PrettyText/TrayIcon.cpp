#include "pch.h"
#include "TrayIcon.h"

namespace {
// Messages sent to the main window by the shell for this icon. The exit
// request lives in EditorAppApi.h, so keep this one clear of it.
constexpr UINT kTrayCallbackMessage = WM_APP + 0x52;
constexpr UINT kTrayIconId          = 1;
} // namespace

TrayIcon::~TrayIcon()
{
    Destroy();
}

bool TrayIcon::Create(HWND owner, HICON icon, const std::wstring& tooltip,
                      const std::function<void(UINT)>& on_command)
{
    Destroy();
    if (nullptr == owner || nullptr == icon) {
        LOG(ERROR) << "TrayIcon: invalid owner window or icon";
        return false;
    }

    _owner                   = owner;
    _icon                    = icon;
    _tooltip                 = tooltip;
    _on_command              = on_command;
    _callback_message        = kTrayCallbackMessage;
    _taskbar_created_message = ::RegisterWindowMessageW(L"TaskbarCreated");

    AddIcon();
    return _created;
}

void TrayIcon::AddIcon()
{
    if (nullptr == _owner || nullptr == _icon) {
        return;
    }

    NOTIFYICONDATAW data = {};
    data.cbSize           = sizeof(data);
    data.hWnd             = _owner;
    data.uID              = kTrayIconId;
    data.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = _callback_message;
    data.hIcon            = _icon;
    ::wcsncpy_s(data.szTip, _tooltip.c_str(), _TRUNCATE);

    if (!::Shell_NotifyIconW(NIM_ADD, &data)) {
        LOG(ERROR) << "TrayIcon: NIM_ADD failed, error=" << ::GetLastError();
        _created = false;
        return;
    }
    _created = true;
}

void TrayIcon::Destroy()
{
    if (_created) {
        NOTIFYICONDATAW data = {};
        data.cbSize           = sizeof(data);
        data.hWnd             = _owner;
        data.uID              = kTrayIconId;
        if (!::Shell_NotifyIconW(NIM_DELETE, &data)) {
            LOG(ERROR) << "TrayIcon: NIM_DELETE failed, error=" << ::GetLastError();
        }
        _created = false;
    }
    _owner                   = nullptr;
    _icon                    = nullptr;
    _callback_message        = 0;
    _taskbar_created_message = 0;
    _on_command              = {};
}

void TrayIcon::ShowMenu()
{
    HMENU menu = ::CreatePopupMenu();
    if (nullptr == menu) {
        LOG(ERROR) << "TrayIcon: CreatePopupMenu failed, error=" << ::GetLastError();
        return;
    }

    const std::wstring showText = ZW_UTF2W(PR_STR(PR_STR_TRAY_SHOW_WINDOW));
    const std::wstring exitText = ZW_UTF2W(PR_STR(PR_STR_MENU_FILE_EXIT));
    ::AppendMenuW(menu, MF_STRING, command_show_window, showText.c_str());
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, command_exit, exitText.c_str());
    ::SetMenuDefaultItem(menu, command_show_window, FALSE);

    POINT pt;
    ::GetCursorPos(&pt);

    // The owner has to be foreground while the menu is tracked, otherwise the
    // menu stays on screen after the next click lands somewhere else.
    ::SetForegroundWindow(_owner);
    const UINT cmd = ::TrackPopupMenu(
        menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, _owner, nullptr);
    ::PostMessageW(_owner, WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    if (0 != cmd && _on_command) {
        _on_command(cmd);
    }
}

bool TrayIcon::HandleWindowMessage(UINT msg, WPARAM /*wparam*/, LPARAM lparam)
{
    if (0 != _taskbar_created_message && msg == _taskbar_created_message) {
        // Explorer restarted and dropped the icon; register it again.
        AddIcon();
        return true;
    }

    if (0 == _callback_message || msg != _callback_message) {
        return false;
    }

    switch (static_cast<UINT>(lparam)) {
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
        if (_on_command) {
            _on_command(command_show_window);
        }
        break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        ShowMenu();
        break;
    default:
        break;
    }
    // Every message sent to the callback window belongs to the icon.
    return true;
}
