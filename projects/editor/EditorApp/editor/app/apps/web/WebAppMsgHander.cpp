#include "stdafx.h"
#include <mutex>
#include "WebAppMsgHander.h"
#include "WebApp.h"
#include "PrettyUtils/base/io/PrettyUtilsDb.h"
//#include "PrettyUtils/base/string/Encrypt.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"
#include "PrettyUtils/ui/webview/messageroute/AppHandlers.h"
#include "PrettyUtils/base/string/StringHelper.h"
#include "PrettyUtils/base/buffer/PrettyBuffer.h"
#include "PrettyUtils/base/shape/ZwRect.h"
#include "PrettyUtils/ui/theme/ThemeManager.h"
#include "editor/global/AppImpl.h"
#include "editor/app/home/HomeApp.h"
#include "editor/app/home/HomeRecent.h"
#include "editor/mvc/EditorApp.h"
#include "editor/mvc/EditorView.h"
#include "editor/logic/LineHandler.h"
#include "editor/mvc/EditorModel.h"
#include "editor/logic/Selection.h"

#define  REGISTER_JS_HANDER(api,f)  jsHanders_.insert(std::make_pair(api, std::bind(&WebAppMsgHander::f, this, std::placeholders::_1)))

namespace {
// Tell the webview layer which language the pages should show. The `language` setting wins
// ('en' / 'zh'); "system" (and an unset value) leaves the OS UI language in charge. Pages read
// it once, before their first render, so this has to be in place before they navigate.
void ApplyUiLanguageSetting()
{
  const std::string value = editor_model::EditorSetting::SingleInstance().GetLanguage();
  std::string       code;
  if (value == "zh") {
    code = "zh-CN";
  } else if (value == "en") {
    code = "en-US";
  }
  SetUiLanguageOverride(code);
}
} // namespace
WebAppMsgHander::WebAppMsgHander()
{
  // A web app is created before its page navigates, which is exactly when the page asks for
  // the language; refresh the override here so a changed setting applies to the next page.
  ApplyUiLanguageSetting();

  REGISTER_JS_HANDER("property_get", OnJs2C_ReadProperty);
  REGISTER_JS_HANDER("property_set", OnJs2C_SetProperty);
  REGISTER_JS_HANDER("setting_get", OnJs2C_ReadSetting);
  REGISTER_JS_HANDER("setting_set", OnJs2C_SetSetting);
  REGISTER_JS_HANDER("theme_list", OnJs2C_GetThemeList);
  REGISTER_JS_HANDER("get_system_fonts", OnJs2C_GetSystemFonts);
  REGISTER_JS_HANDER("open_web_app", OnJs2C_OpenWebApp);
  REGISTER_JS_HANDER("editor_selection_get", OnJs2C_EditorSelection);
  REGISTER_JS_HANDER("editor_selection_replace", OnJs2C_EditorSelectionReplace);
  REGISTER_JS_HANDER("home_apps_list", OnJs2C_HomeAppsList);
  REGISTER_JS_HANDER("home_app_launch", OnJs2C_HomeAppLaunch);
  REGISTER_JS_HANDER("ai_take_pending", OnJs2C_AiTakePending);
}

// Open a web app page in a new in-app tab.  Raised as
// EditorAppNotify_OpenWebApp so the host container creates the app, the same
// path the native Apps tree uses.
void WebAppMsgHander::OnJs2C_OpenWebApp(const JsCallInfo& callInfo)
{
  std::string url;
  std::string title;
  if (callInfo.paras.is_object()) {
    url   = callInfo.paras.value("url", std::string());
    title = callInfo.paras.value("title", std::string());
  }

  view* hostView = (nullptr != _owner) ? _owner->GetView() : nullptr;
  if (url.empty() || nullptr == hostView) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "open_web_app: invalid url or host view");
    return;
  }

  if (title.empty()) {
    title = url;
  }

  // The view and the tab bar are owned by the UI thread.
  const uint32_t notifyCode = EditorAppNotify_OpenWebApp;
  hostView->PostTask([hostView, url, title, notifyCode]() {
    event_para ep(notifyCode, 0, -1);
    ep.text = url;
    ep.custom_paras.push_back(title);
    hostView->notify(ep);
  });

  JsCallParser::InvokeTauriCallback(callInfo, json(true));
}

// Selection of the last focused document tab.
//
// The AI page exposes this to the model as the `get_editor_selection` tool: the user
// writes "translate the selected text" and the model asks for it. The foreground id only
// moves between document tabs (EditorAppCmd_SwitchForeground), so it still points at the
// text the user had selected even after the webview took focus.
void WebAppMsgHander::OnJs2C_EditorSelection(const JsCallInfo& callInfo)
{
  view* hostView = (nullptr != _owner) ? _owner->GetView() : nullptr;
  if (nullptr == hostView) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "editor_selection_get: no host view");
    return;
  }

  // The view and every editor model belong to the UI thread.
  hostView->PostTask([callInfo]() {
    json result = json::object();

    // This file is at global scope, so the AppImpl entry point is qualified here
    // instead of using the EditorSI macro.
    editor_app::AppImpl& appImpl = editor_app::AppImpl::Singleton();
    editor_app::EditorApp* app =
        appImpl.GetAppMgr().FindEditorApp(appImpl.GetAppMgr().GetForegroundApp());
    editor_app::EditorView* editView = (nullptr != app) ? app->GetEditView() : nullptr;
    if (nullptr == editView) {
      result["ok"]     = false;
      result["reason"] = "no-editor";
      JsCallParser::InvokeTauriCallback(callInfo, result);
      return;
    }

    editor_app::Selection& selection = editView->GetSelection();
    PrettyBuffer           buffer;
    if (!selection.GetSelectText(buffer) || buffer.Size() <= 0) {
      result["ok"]     = false;
      result["reason"] = "no-selection";
      JsCallParser::InvokeTauriCallback(callInfo, result);
      return;
    }

    // Long selections are cut; never cut in the middle of a UTF-8 sequence.
    constexpr int kMaxChars = 20000;
    int           size      = buffer.Size();
    const bool    truncated = size > kMaxChars;
    if (truncated) {
      size = kMaxChars;
      const char* data = buffer.CharData();
      while (size > 0 && (static_cast<unsigned char>(data[size]) & 0xC0) == 0x80) {
        --size;
      }
    }

    result["ok"]        = true;
    result["text"]      = std::string(buffer.CharData(), static_cast<size_t>(size));
    result["truncated"] = truncated;

    ZwPoint start;
    ZwPoint end;
    if (selection.GetSelectRegion(start, end)) {
      result["start_line"]   = start.y + 1;
      result["start_column"] = start.x + 1;
      result["end_line"]     = end.y + 1;
      result["end_column"]   = end.x + 1;
    }
    if (editor_app::EditorModel* model = app->GetEditModel()) {
      result["file"] = w2utf(model->GetFilePath());
    }

    JsCallParser::InvokeTauriCallback(callInfo, result);
  });
}

// The home page's app catalog, handed to the AI page so the assistant can offer — and
// open — exactly the apps the user sees on the home screen.
void WebAppMsgHander::OnJs2C_HomeAppsList(const JsCallInfo& callInfo)
{
  json apps = json::array();
  for (const auto& def : editor_app::HomeAppCatalog()) {
    json item = json::object();
    item["id"]       = def.id;
    item["name"]     = def.name;
    item["category"] = def.category;
    item["keywords"] = def.keywords;
    apps.push_back(std::move(item));
  }
  json out = json::object();
  out["apps"] = std::move(apps);
  JsCallParser::InvokeTauriCallback(callInfo, out);
}

// Open one home app by id or name. Runs on the UI thread: the launch path notifies the
// container (web apps, app types) and records the app in the home recents.
void WebAppMsgHander::OnJs2C_HomeAppLaunch(const JsCallInfo& callInfo)
{
  std::string name;
  if (callInfo.paras.is_object()) {
    name = callInfo.paras.value("name", std::string());
  }
  view* hostView = (nullptr != _owner) ? _owner->GetView() : nullptr;
  if (name.empty() || nullptr == hostView) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "home_app_launch: missing name or host view");
    return;
  }

  hostView->PostTask([callInfo, name, hostView]() {
    json out = json::object();
    const editor_app::HomeTileDef* def = editor_app::FindHomeApp(name);
    if (nullptr == def) {
      out["ok"]    = false;
      out["error"] = "not-found";
      JsCallParser::InvokeTauriCallback(callInfo, out);
      return;
    }
    if (!editor_app::LaunchHomeApp(*def, hostView)) {
      out["ok"]    = false;
      out["error"] = "launch-failed";
      out["name"]  = def->name;
      JsCallParser::InvokeTauriCallback(callInfo, out);
      return;
    }
    out["ok"]     = true;
    out["id"]     = def->id;
    out["name"]   = def->name;
    out["category"] = def->category;
    JsCallParser::InvokeTauriCallback(callInfo, out);
  });
}

// Replace the selection of the last focused document tab with `text`.
//
// The AI page exposes this to the model as `replace_selection`. InsertTextAtCaret with
// deleteSelection = true is the same path the "insert time/date" commands use: it deletes
// the selection and inserts in one modify group, so a single Ctrl+Z restores the original.
void WebAppMsgHander::OnJs2C_EditorSelectionReplace(const JsCallInfo& callInfo)
{
  std::string text;
  if (callInfo.paras.is_object()) {
    text = callInfo.paras.value("text", std::string());
  }
  view* hostView = (nullptr != _owner) ? _owner->GetView() : nullptr;
  if (nullptr == hostView) {
    JsCallParser::InvokeTauriErrorCallback(callInfo, "editor_selection_replace: no host view");
    return;
  }
  if (text.empty()) {
    JsCallParser::InvokeTauriErrorCallback(
        callInfo, "editor_selection_replace: missing or empty 'text'");
    return;
  }

  // Document models and selection state belong to the UI thread.
  hostView->PostTask([callInfo, text]() {
    json result = json::object();

    editor_app::AppImpl& appImpl = editor_app::AppImpl::Singleton();
    editor_app::EditorApp* app =
        appImpl.GetAppMgr().FindEditorApp(appImpl.GetAppMgr().GetForegroundApp());
    editor_app::EditorView* editView = (nullptr != app) ? app->GetEditView() : nullptr;
    if (nullptr == editView) {
      result["ok"]     = false;
      result["reason"] = "no-editor";
      JsCallParser::InvokeTauriCallback(callInfo, result);
      return;
    }
    if (!editView->_selection.HasSelectRegion()) {
      result["ok"]     = false;
      result["reason"] = "no-selection";
      JsCallParser::InvokeTauriCallback(callInfo, result);
      return;
    }
    if (editView->_viewAttri.GetStatus(EditorAppAttri_ReadOnly)) {
      result["ok"]     = false;
      result["reason"] = "read-only";
      JsCallParser::InvokeTauriCallback(callInfo, result);
      return;
    }

    editView->_lineHandler.InsertTextAtCaret(
        ZwStringA(text.c_str(), static_cast<int>(text.size())), true);

    result["ok"]    = true;
    result["chars"] = static_cast<int>(text.size());
    JsCallParser::InvokeTauriCallback(callInfo, result);
  });
}

void WebAppMsgHander::OnJs2C_ReadSetting(const JsCallInfo &callInfo)
{
    json res;
    if (editor_model::EditorSetting::SingleInstance().GetKey(callInfo.paras["key"], &res)) {
        JsCallParser::InvokeTauriCallback(callInfo, res);
    }
    else {
        JsCallParser::InvokeTauriErrorCallback(callInfo, res);
    }
}

void WebAppMsgHander::OnJs2C_SetSetting(const JsCallInfo &callInfo)
{
    const std::string key = callInfo.paras["key"];
    json res = callInfo.paras["value"];
    if (editor_model::EditorSetting::SingleInstance().SetKey(key, &res)) {
        // A theme change applies immediately (no restart): remember the id and
        // re-resolve the theme; ThemeManager then notifies the chrome and every
        // open view through its change callback.
        if (key == "language") {
            // Takes effect for pages opened afterwards (the pages read the language once, at
            // startup), so a restart is not strictly needed but is what the item advertises.
            ApplyUiLanguageSetting();
        }
        if (key == "theme" && res.is_string()) {
            const std::string id = res.get<std::string>();
            // Only remember a theme that actually applied (unknown ids are a
            // no-op), so the in-memory value stays consistent with the UI.
            if (pretty_theme::ThemeManager::Instance().SetActive(id)) {
                editor_model::EditorSetting::SingleInstance().SetThemeName(id);
            }
        }
        JsCallParser::InvokeTauriCallback(callInfo, {});
    }
    else {
        JsCallParser::InvokeTauriErrorCallback(callInfo, {});
    }
}

// Enumerates the themes ThemeManager found in the user theme directory, so the
// settings app can list the real themes instead of a hard-coded dark/light pair.
void WebAppMsgHander::OnJs2C_GetThemeList(const JsCallInfo &callInfo)
{
    auto& mgr = pretty_theme::ThemeManager::Instance();
    json res;
    res["active"] = mgr.ActiveId();
    res["isDark"] = mgr.IsDark();
    json themes = json::array();
    for (const auto& theme : mgr.List()) {
        themes.push_back({{"id", theme.id}, {"name", theme.name}, {"isDark", theme.is_dark}});
    }
    res["themes"] = std::move(themes);
    JsCallParser::InvokeTauriCallback(callInfo, res);
}


void WebAppMsgHander::OnJs2C_ReadProperty(const JsCallInfo& callInfo)
{
  json res;
  std::string tokenVal;

  int error = -1;
  if (PrettyUtilsDb::Singleton().GetProperty(callInfo.paras["key"], tokenVal))
  {
    res["content"] = tokenVal;
    error = 0;
  }

  if (error == 0) {
    JsCallParser::InvokeTauriCallback(callInfo, res);
  } else {
    JsCallParser::InvokeTauriErrorCallback(callInfo, res);
  }
}

void WebAppMsgHander::OnJs2C_SetProperty(const JsCallInfo &callInfo)
{
    PrettyUtilKV kv;
    kv.key = callInfo.paras["key"];
    kv.value = callInfo.paras["value"].dump();
    kv.encrypted = callInfo.paras["encrypted"];
    PrettyUtilsDb::Singleton().AddProperty(kv);
    EditorAppDb::Singleton().AddProperty(kv.key, kv.value,kv.encrypted);
    json res;
    res["content"] = true;
    JsCallParser::InvokeTauriCallback(callInfo, res);
}

void WebAppMsgHander::OnJs2C_GetSystemFonts(const JsCallInfo& callInfo)
{
    std::vector<std::wstring> fonts;

    HDC hdc = GetDC(nullptr);
    if (hdc)
    {
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfPitchAndFamily = FF_DONTCARE;
        lf.lfFaceName[0] = L'\0';

        EnumFontFamiliesExW(hdc, &lf, [](const LOGFONTW* lplf, const TEXTMETRICW* /*lptm*/, DWORD /*fontType*/, LPARAM lParam) -> int {
            auto* fonts = reinterpret_cast<std::vector<std::wstring>*>(lParam);
            if (lplf->lfFaceName[0] != L'@')
            {
                std::wstring name(lplf->lfFaceName);
                auto it = std::find(fonts->begin(), fonts->end(), name);
                if (it == fonts->end())
                {
                    fonts->push_back(name);
                }
            }
            return 1;
        }, reinterpret_cast<LPARAM>(&fonts), 0);

        ReleaseDC(nullptr, hdc);
    }

    json fontArray = json::array();
    fontArray.push_back("Droid Sans Mono");
    for (const auto& font : fonts)
    {
        fontArray.push_back(w2utf(font));
    }
    JsCallParser::InvokeTauriCallback(callInfo, fontArray);
}



// A question asked from the native UI (home search box, AI pill, "summarise" chip). It
// lives here because the AI page is a WebView: the native side stores it, and the page
// pulls it through `ai_take_pending` when it is ready, so nothing depends on the page
// having finished loading. Guarded because WebView callbacks are not the UI thread.
namespace {
   std::mutex  g_aiAskMutex;
   std::string g_aiAsk;
}

void WebAppMsgHander::SetPendingAiAsk(std::string question)
{
  std::lock_guard<std::mutex> lock(g_aiAskMutex);
  g_aiAsk = std::move(question);
}

std::string WebAppMsgHander::TakePendingAiAsk()
{
  std::lock_guard<std::mutex> lock(g_aiAskMutex);
  std::string question = std::move(g_aiAsk);
  g_aiAsk.clear();
  return question;
}

void WebAppMsgHander::OnJs2C_AiTakePending(const JsCallInfo& callInfo)
{
  json out = json::object();
  out["text"] = TakePendingAiAsk();
  JsCallParser::InvokeTauriCallback(callInfo, out);
}
