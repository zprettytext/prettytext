#pragma once
#include <string>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include "BaseMessageHander.h"

using json = nlohmann::json;
using CommandHandler = std::function<json(const json& payload)>;
// Async handlers receive the full JsCallInfo (callbackId/inst) and are responsible
// for replying themselves (e.g. after dispatching to a worker thread).
using AsyncCommandHandler = std::function<void(const JsCallInfo& callInfo)>;

class TauriBridge : public BaseRequestMessageHander {
public:
    void RegisterHandler(const std::string& cmd, CommandHandler handler);
    void RegisterAsyncHandler(const std::string& cmd, AsyncCommandHandler handler);
    bool HanderJsCall(const JsCallInfo& callInfo) override;

private:
    std::map<std::string, CommandHandler> tauriHandlers_;
    std::map<std::string, AsyncCommandHandler> asyncHandlers_;
};
