#pragma once
#include "PrettyUtils/ui/webview/JsCallParser.h"
#include "PrettyUtils/ui/webview/messageroute/BaseMessageHander.h"

namespace editor_app { class WebApp; }

class WebAppMsgHander:public BaseRequestMessageHander
{
public:
  WebAppMsgHander();

  // Owning app, used to reach the host view when a page asks to open another
  // web app in a new tab.
  void SetOwner(editor_app::WebApp* owner) { _owner = owner; }
 
private:
  void OnJs2C_ReadProperty(const JsCallInfo& callInfo);
  void OnJs2C_SetProperty(const JsCallInfo& callInfo);
  void OnJs2C_ReadSetting(const JsCallInfo &callInfo);
  void OnJs2C_SetSetting(const JsCallInfo &callInfo);
  void OnJs2C_GetThemeList(const JsCallInfo& callInfo);
  void OnJs2C_GetSystemFonts(const JsCallInfo& callInfo);
  void OnJs2C_OpenWebApp(const JsCallInfo& callInfo);
  // Selection of the last focused document tab, for the AI page's tool call.
  void OnJs2C_EditorSelection(const JsCallInfo& callInfo);
  // Replace that selection with the given text (AI `replace_selection` tool).
  void OnJs2C_EditorSelectionReplace(const JsCallInfo& callInfo);
  // Apps shown on the home page, and opening one by id/name (AI `open_app` tool).
  void OnJs2C_HomeAppsList(const JsCallInfo& callInfo);
  void OnJs2C_HomeAppLaunch(const JsCallInfo& callInfo);
  // A question the host asked from the native UI (home search box / chips). The AI page
  // pulls it when it mounts, or when the host pings it, and only one of them gets it.
  void OnJs2C_AiTakePending(const JsCallInfo& callInfo);
  bool GetProperty(const std::string& key, std::string& value);

public:
  // Hand a question to the AI page. Called from the native side; the page consumes it
  // through `ai_take_pending`, so it survives a pane that is still loading.
  static void SetPendingAiAsk(std::string question);
  static std::string TakePendingAiAsk();

private:
  editor_app::WebApp* _owner = nullptr;
};
