#include "stdafx.h"
#include "SettingApp.h"

namespace editor_app {

SettingApp::SettingApp(view *_view) : WebApp(_view)
{
    editor_model::EditorSetting::SingleInstance().LoadSettingCache();
}

SettingApp::~SettingApp()
{
    auto &si = editor_model::EditorSetting::SingleInstance();
    si.ReleaseSettingCache();
}

} // namespace editor_app
