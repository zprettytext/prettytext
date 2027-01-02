#pragma once
#include <cstdint>
#include <string>

#include "PrettyUtils/PrettyUtilsDefine.h"
#include "PrettyUtils/base/auth/AuthApi.h"

namespace prettytext_auth {

// Signed-in account as the UI needs it.
struct AccountStatus {
    bool        configured = false;
    std::string accountId;
    std::string email;
    std::string displayName;
    std::string serverUrl;   // auth base, without the /api/v1 suffix
    int64_t     expiresAt = 0;
    std::string error;
};

// Outcome of a sign-in / sign-up / sign-out / password-reset request.
struct AccountResult {
    bool        ok = false;
    int         status = 0;
    std::string error;       // displayable message
    std::string code;        // server error code, when the server sent one
    std::string accountId;
    std::string email;
    std::string displayName;
    json        account = json::object();   // raw account object of the response
};

// Auth base ("https://host") of the sync url configured in the account store.
PRETTYTEXT_CLASS std::string DefaultServerUrl();

// Reads the stored session. Touches the disk, so call it off the UI thread.
PRETTYTEXT_CLASS AccountStatus QueryAccountStatus();

// The operations below perform a blocking HTTP request and write the session
// store, so callers must run them on a worker thread.
PRETTYTEXT_CLASS AccountResult SignIn(const std::string& server,
                                      const std::string& email,
                                      const std::string& password);
PRETTYTEXT_CLASS AccountResult SignUp(const std::string& server,
                                      const std::string& email,
                                      const std::string& password,
                                      const std::string& displayName);
PRETTYTEXT_CLASS AccountResult SignOut();
PRETTYTEXT_CLASS AccountResult RequestPasswordReset(const std::string& server,
                                                    const std::string& email);

// Publishes authChanged to the web pages listening for it.
PRETTYTEXT_CLASS void PublishAuthChanged(bool configured,
                                         const std::string& accountId,
                                         const std::string& email);

}  // namespace prettytext_auth
