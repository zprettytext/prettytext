#include "stdafx.h"
#include "TauriEventBridge.h"
#include "PrettyUtils/ui/webview/UnifyWebView.h"

namespace
{
constexpr const char* kEventListen = "plugin:event|listen";
constexpr const char* kEventUnlisten = "plugin:event|unlisten";
}

TauriEventBridge& TauriEventBridge::Instance()
{
  static TauriEventBridge instance;
  return instance;
}

bool TauriEventBridge::HanderJsCall(const JsCallInfo& callInfo)
{
  if (callInfo.apiName == kEventListen)
  {
    OnListen(callInfo);
    return true;
  }
  if (callInfo.apiName == kEventUnlisten)
  {
    OnUnlisten(callInfo);
    return true;
  }
  return false;
}

void TauriEventBridge::OnListen(const JsCallInfo& callInfo)
{
  const std::string event = callInfo.paras.value("event", std::string());
  const uint64_t handlerId = callInfo.paras.value("handler", 0ULL);
  if (event.empty() || handlerId == 0 || callInfo.inst == nullptr)
  {
    JsCallParser::InvokeTauriErrorCallback(callInfo, json("invalid event listener"));
    return;
  }

  uint64_t eventId = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    eventId = nextEventId_++;
    Listener listener;
    listener.eventId = eventId;
    listener.handlerId = handlerId;
    listener.inst = callInfo.inst;
    listener.instGuid = callInfo.inst->GetGuid();
    listeners_[event].push_back(std::move(listener));
  }

  JsCallParser::InvokeTauriCallback(callInfo, eventId);
}

void TauriEventBridge::OnUnlisten(const JsCallInfo& callInfo)
{
  const std::string event = callInfo.paras.value("event", std::string());
  const uint64_t eventId = callInfo.paras.value("eventId", 0ULL);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = listeners_.find(event);
    if (it != listeners_.end())
    {
      auto& list = it->second;
      list.erase(std::remove_if(list.begin(), list.end(),
                                [eventId](const Listener& l) { return l.eventId == eventId; }),
                 list.end());
      if (list.empty()) listeners_.erase(it);
    }
  }

  JsCallParser::InvokeTauriCallback(callInfo, json());
}

void TauriEventBridge::OnUnifyWebViewInstanceDestroyed(const std::wstring& guid)
{
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = listeners_.begin(); it != listeners_.end();)
  {
    auto& list = it->second;
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&guid](const Listener& l) { return l.instGuid == guid; }),
               list.end());
    if (list.empty()) it = listeners_.erase(it);
    else ++it;
  }
}

void TauriEventBridge::Emit(const std::string& event, const json& payload)
{
  Dispatch(nullptr, event, payload);
}

void TauriEventBridge::EmitTo(IWebViewInst* target, const std::string& event, const json& payload)
{
  if (target == nullptr) return;
  Dispatch(target, event, payload);
}

void TauriEventBridge::Dispatch(IWebViewInst* target, const std::string& event, const json& payload)
{
  // Subscriptions are mutated on the webview UI thread; hop onto it before
  // reading so register / unregister / delivery stay serialized.
  TaskManager::Singleton().PostUITask([target, event, payload]() {
    std::vector<Listener> subscribers;
    {
      TauriEventBridge& self = Instance();
      std::lock_guard<std::mutex> lock(self.mutex_);
      const auto it = self.listeners_.find(event);
      if (it == self.listeners_.end()) return;
      for (const Listener& listener : it->second)
      {
        if (target == nullptr || listener.inst == target) subscribers.push_back(listener);
      }
    }

    for (const Listener& listener : subscribers)
    {
      if (listener.inst == nullptr) continue;
      json eventData;
      eventData["event"] = event;
      eventData["id"] = listener.eventId;
      eventData["payload"] = payload;

      JsCallInfo call;
      call.callbackId = listener.handlerId;
      call.inst = listener.inst;
      JsCallParser::InvokeTauriCallback(call, eventData);
    }
  });
}
