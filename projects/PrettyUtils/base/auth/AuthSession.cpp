#include "stdafx.h"
#include "AuthSession.h"

#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"
#include "PrettyUtils/ui/webview/messageroute/TauriEventBridge.h"

namespace prettytext_auth {
namespace {

std::string Field(const json& object, const char* key) {
    return JsonString(object, key);
}

// Stores the session issued by register/login and announces the new account.
AccountResult ApplyAuthResponse(const Result& result, const std::string& server) {
    AccountResult out;
    out.status = result.status;

    const std::string access = JsonString(result.body, "access_token");
    const std::string refresh = JsonString(result.body, "refresh_token");
    const json account = (result.body.contains("account") && result.body["account"].is_object())
                             ? result.body["account"]
                             : json::object();
    out.account = account;
    out.accountId = Field(account, "id");
    out.email = Field(account, "email");
    out.displayName = Field(account, "display_name");

    PrettyUtil::SyncSession session;
    session.accountId = out.accountId;
    session.email = out.email;
    session.displayName = out.displayName;
    session.accessToken = access;
    session.refreshToken = refresh;
    session.expiresAt = ParseIso8601Ms(JsonString(result.body, "expires_at"));

    if (access.empty() || refresh.empty() || session.accountId.empty()) {
        out.error = "auth response is incomplete";
        return out;
    }

    std::string error;
    if (!PrettyUtil::RemoteSyncDb::Singleton().SetSession(server, session, &error)) {
        out.error = error.empty() ? "could not open the account store" : error;
        return out;
    }
    PrettyUtil::RemoteSyncDb::Singleton().EnsureBackgroundSync();
    PublishAuthChanged(true, session.accountId, session.email);

    out.ok = true;
    return out;
}

AccountResult Failure(const Result& result) {
    AccountResult out;
    out.status = result.status;
    out.error = result.error;
    out.code = JsonString(result.body, "error");
    return out;
}

}  // namespace

std::string DefaultServerUrl() {
    return AuthBaseFromSyncUrl(PrettyUtil::RemoteSyncDb::Singleton().ServerUrl());
}

AccountStatus QueryAccountStatus() {
    AccountStatus status;
    auto& store = PrettyUtil::RemoteSyncDb::Singleton();
    std::string error;
    if (!store.IsReady()) {
        store.Init(&error);
    }

    const PrettyUtil::SyncSession session = store.Session();
    status.configured = store.HasServerConfig();
    status.accountId = session.accountId;
    status.email = session.email;
    status.displayName = session.displayName;
    status.expiresAt = session.expiresAt;
    status.serverUrl = AuthBaseFromSyncUrl(store.ServerUrl());
    status.error = error;
    return status;
}

AccountResult SignIn(const std::string& server, const std::string& email,
                     const std::string& password) {
    const auto result = Login(server, email, password, "desktop");
    if (!result.ok) return Failure(result);
    return ApplyAuthResponse(result, server);
}

AccountResult SignUp(const std::string& server, const std::string& email,
                     const std::string& password, const std::string& displayName) {
    const auto result = Register(server, email, password, displayName);
    if (!result.ok) return Failure(result);
    return ApplyAuthResponse(result, server);
}

AccountResult SignOut() {
    AccountResult out;
    auto& store = PrettyUtil::RemoteSyncDb::Singleton();
    const PrettyUtil::SyncSession session = store.Session();
    if (!session.refreshToken.empty()) {
        Logout(AuthBaseFromSyncUrl(store.ServerUrl()), session.refreshToken);
    }
    store.ClearSession();
    PublishAuthChanged(false, std::string(), std::string());
    out.ok = true;
    return out;
}

AccountResult RequestPasswordReset(const std::string& server, const std::string& email) {
    const auto result = ForgotPassword(server, email);
    if (!result.ok) return Failure(result);
    AccountResult out;
    out.ok = true;
    out.status = result.status;
    return out;
}

void PublishAuthChanged(bool configured, const std::string& accountId,
                        const std::string& email) {
    json payload = json::object();
    payload["configured"] = configured;
    payload["accountId"] = accountId;
    payload["email"] = email;
    TauriEventBridge::Emit("authChanged", payload);
}

}  // namespace prettytext_auth
