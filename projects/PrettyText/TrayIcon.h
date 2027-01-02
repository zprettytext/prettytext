#pragma once
#include <windows.h>
#include <functional>
#include <string>

// Notification-area icon of the main window. A click brings the window back,
// a right click opens the menu. Explorer drops every registration when it
// restarts, so the icon is re-added on the registered TaskbarCreated message.
class TrayIcon {
public:
    enum Command {
        command_show_window = 1,
        command_exit,
    };

    TrayIcon() = default;
    ~TrayIcon();
    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // The command handler receives one of Command and runs on the UI thread.
    bool Create(HWND owner, HICON icon, const std::wstring& tooltip,
                const std::function<void(UINT)>& on_command);
    void Destroy();
    bool IsCreated() const { return _created; }
    // True when the message belongs to the tray icon and must not be dispatched.
    bool HandleWindowMessage(UINT msg, WPARAM wparam, LPARAM lparam);

private:
    void AddIcon();
    void ShowMenu();

    HWND _owner = nullptr;
    HICON _icon = nullptr;
    UINT _callback_message = 0;
    UINT _taskbar_created_message = 0;
    std::wstring _tooltip;
    std::function<void(UINT)> _on_command;
    bool _created = false;
};
