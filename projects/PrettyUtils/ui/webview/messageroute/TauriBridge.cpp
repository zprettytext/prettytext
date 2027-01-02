#include "stdafx.h"
#include "TauriBridge.h"


void TauriBridge::RegisterHandler(const std::string& cmd, CommandHandler handler) {
    tauriHandlers_[cmd] = std::move(handler);
}

void TauriBridge::RegisterAsyncHandler(const std::string& cmd, AsyncCommandHandler handler) {
    asyncHandlers_[cmd] = std::move(handler);
}

bool TauriBridge::HanderJsCall(const JsCallInfo& callInfo) {
    try {
        std::string cmd = callInfo.apiName;

        // Async handlers reply themselves after doing work on a worker thread;
        // do not auto-reply here.
        auto itAsync = asyncHandlers_.find(cmd);
        if (itAsync != asyncHandlers_.end()) {
            itAsync->second(callInfo);
            return true;
        }

        auto it = tauriHandlers_.find(cmd);
        if (it != tauriHandlers_.end()) {
            json responseData = it->second(callInfo.paras);
            JsCallParser::InvokeTauriCallback(callInfo, responseData);
            return true;
        }
    } catch (const std::exception& e) {
        JsCallParser::InvokeTauriErrorCallback(callInfo, std::string("JSON Parse/Handler Error: ") + e.what());
        return true; // We processed the known command but it faulted.
    }
    return false;
}
