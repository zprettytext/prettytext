#pragma once
#include "BaseMessageHander.h"
class IWebViewInst;

/**
 * Native side of the Tauri event plugin used by `@tauri-apps/api/event`.
 *
 * `listen()` invokes `plugin:event|listen` with the id of a JS callback
 * registered through `__TAURI_INTERNALS__.transformCallback`. That id is kept
 * per event and replayed through `JsCallParser::InvokeTauriCallback` whenever
 * the event is emitted; `plugin:event|unlisten` removes it again.
 */
class PRETTYTEXT_CLASS TauriEventBridge : public IWebViewMessageHander
{
public:
  static TauriEventBridge& Instance();

  bool HanderJsCall(const JsCallInfo& callInfo) override;

  /** Remove every subscription owned by the webview instance with this guid. */
  void OnUnifyWebViewInstanceDestroyed(const std::wstring& guid);

  /** Push `payload` to every webview listening for `event`. */
  static void Emit(const std::string& event, const json& payload);

  /** Push `payload` only to listeners on `target` (webview-scoped emit). */
  static void EmitTo(IWebViewInst* target, const std::string& event, const json& payload);

private:
  TauriEventBridge() = default;
  TauriEventBridge(const TauriEventBridge&) = delete;
  TauriEventBridge& operator=(const TauriEventBridge&) = delete;

  struct Listener
  {
    uint64_t eventId = 0;
    uint64_t handlerId = 0;
    IWebViewInst* inst = nullptr;
    std::wstring instGuid;
  };

  void OnListen(const JsCallInfo& callInfo);
  void OnUnlisten(const JsCallInfo& callInfo);

  static void Dispatch(IWebViewInst* target, const std::string& event, const json& payload);

  std::mutex mutex_;
  std::map<std::string, std::vector<Listener>> listeners_;
  uint64_t nextEventId_ = 1;
};
