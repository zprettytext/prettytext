#include "stdafx.h"
#include "BaseApp.h"
#include "EditorApp/editor/global/EditorStatusBar.h"
BaseApp::BaseApp(view* view_) :_view(view_)
{
   static int64_t id = 0;
   _id = ++id;
}

intptr_t BaseApp::Invoke(EditorApp_Cmd cmd, const InvokeParas &notifyParas)
{
    switch (cmd) {
    case EditorAppCmd_SwitchForeground: {
        _lastActiveTime = GetTickCount64();
        // The status bar is shared: whenever an app leaves the foreground, drop the items a
        // text editor fills (file size, tab width, line:column, encoding, ...) so the next
        // app does not inherit them. Every app republishes what it owns when it becomes
        // foreground.
        if (0 == notifyParas.iv) {
            editor_app::EditorStatusBar::ClearTextItems();
        }
        break;
    }
    default: break;
    }
    return {};
}
