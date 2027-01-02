#pragma once
#include "editor/app/apps/web/WebApp.h"
namespace editor_app {
  class EDITOR_APP_CLASS SettingApp:public WebApp
  {
  public:
    SettingApp(view* _view);
    ~SettingApp();
    std::string GetName() override { return "SettingApp"; }
   
  };
}