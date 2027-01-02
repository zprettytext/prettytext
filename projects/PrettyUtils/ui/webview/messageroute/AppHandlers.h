#pragma once
#include <string>
#include "TauriBridge.h"
#include "PrettyUtils/PrettyUtilsDefine.h"

// Warm up system CPU times tracker
void InitializeSystemMonitors();

// UI language chosen in the app's settings, as a BCP-47 code ("zh-CN" / "en-US"). It takes
// precedence over the OS UI language for `get_system_language`. Empty (the default) means
// "follow the OS". The editor app owns the settings store, so it pushes the value here.
// PRETTYTEXT_CLASS: the editor app calls this across the module boundary.
PRETTYTEXT_CLASS void SetUiLanguageOverride(const std::string& code);

// Register all application specific handlers
void RegisterAppHandlers(TauriBridge& bridge);
