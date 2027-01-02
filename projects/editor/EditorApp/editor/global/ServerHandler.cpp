#include "stdafx.h"
#include "ServerHandler.h"
#include "chromium/base/hash/sha1.h"
#include "nlohmann/json.hpp"
#include "elements/element/dialog.hpp"
#include "PrettyUtils/base/webservice/AriaDowloadMgr.h"
#include "PrettyUtils/base/io/syncdb/RemoteSyncDb.h"
#include "PrettyUtils/helper/wintools.h"
#include "base/version.h"
#include "editor/EditorModel/syntax/SyntaxService.h"
#include "PrettyUtils/ui/webview/WebAppBundle.h"

namespace fs = std::filesystem;

namespace editor_app {
using json = nlohmann::json;

void ServerHandler::HttpUploadFiles(const std::wstring &path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return;

    fs::path uploadPath(path);
    std::wstring fileName = uploadPath.filename().wstring();
    ;
    std::vector<char> fileData((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    file.close();

    std::string boundary = "----MyBoundary123456";
    std::string content;
    content += "--" + boundary + "\r\n";
    content += "Content-Disposition: form-data; name=\"files\"; filename=\"" + ZW_W2UTF(fileName) + "\"\r\n";
    content += "Content-Type: application/octet-stream\r\n\r\n";

    std::string end = "\r\n--" + boundary + "--\r\n";

    DWORD totalSize = content.size() + fileData.size() + end.size();
    std::string postData;
    postData.insert(postData.end(), content.begin(), content.end());
    postData.insert(postData.end(), fileData.begin(), fileData.end());
    postData.insert(postData.end(), end.begin(), end.end());

    std::string requestId;
    ZwStringW url = L"https://prettytext.cc/upload";
    AriaDowloadMgr::getInstance().Post(url, postData,
        {{L"Content-Type", L"multipart/form-data; boundary=" + ZW_UTF2W(boundary)}}, requestId,
        [this, uploadPath](const std::string &reqId, const PrettyUtil::HttpResponse &res) {
            LOG(INFO) << __FUNCTION__ << " errorCode: " << res.errorCode << " httpStatus: " << res.httpStatus;
            if (res.errorCode == PrettyUtil::ErrorCode::OK && res.httpStatus == 200) {
                std::error_code ec;
                fs::remove(uploadPath, ec);
                LOG(INFO) << L"upload successful and delete DMP file: " << uploadPath;
            }
            else {
                LOG(WARNING) << __FUNCTION__ << " upload DMP failed, keep local file: " << uploadPath
                             << " errorCode: " << res.errorCode << " httpStatus: " << res.httpStatus
                             << " errorMsg: " << res.errorMessage;
            }
        });
}

void ServerHandler::HandleDmpFiles()
{
    // Development mode keeps raw dumps locally for analysis; never upload them.
    if (editor_model::EditorSetting::SingleInstance().KeepRawDump()) {
        return;
    }

    TaskManager::Singleton().PostWorkerTask([this] {
        std::wstring directoryPath = GetAppDataFolderSubPath(L"dump");
        for (const auto &entry : fs::directory_iterator(directoryPath)) {
            if (!entry.is_regular_file())
                continue;

            const auto &path = entry.path();
            if (path.extension() == L".zst") {
                LOG(INFO) << L"find DMP file: " << path;
                HttpUploadFiles(path);
            }
        }
    });
}

ServerHandler::ServerHandler()
{
    m_lastVersionCheckTime = (std::chrono::steady_clock::now() - m_versionCheckInterval);
}

void ServerHandler::DownloadNewPackage(const std::string &version, const std::string &url,
    const std::string &md5)
{
    LOG(INFO) << __FUNCTION__ << "  version: " << version << "  current version: " << CLIENT_VERSION
              << " url: " << url;

    if (base::Version(version) <= base::Version(CLIENT_VERSION)) {
        LOG(INFO) << __FUNCTION__ << "already in newest!";
        return;
    }

#ifndef FINAL_RELEASE
    static bool checkDownloading = true;
    if (checkDownloading) {
        basic_dialog::show_msg_box(*EditorSI.GetView(), button_ok | button_cancel, "",
            PR_STR(PR_STR_DLG_NEW_VERSION_AVAILABLE),
            [](int64_t btn_id, std::string &text) {
                if (btn_id == common_control_ok) {
                    WCHAR exePath[MAX_PATH];
                    GetModuleFileNameW(NULL, exePath, MAX_PATH);
                    fs::path batPath = fs::path(exePath).parent_path() / L"update_and_run.bat";
                    ShellExecuteW(nullptr, L"open", batPath.c_str(), nullptr,
                        fs::path(exePath).parent_path().c_str(), SW_SHOW);
                }
                else {
                    checkDownloading = false;
                }
            });
    }
    return;
#endif
    LOG(INFO) << __FUNCTION__ << "start download";
    std::string requestId;
    std::wstring outPath     = GetAppDataFolderSubPath(L"packages");
    std::wstring outFileName = L"prettytext_";
    outFileName += ZW_UTF2W(version);
    outFileName += L".exe";

    outPath += L"\\";
    outPath += outFileName;

    if (PathFileExists(outPath.c_str())) {
        return;
    }
    auto new_ver        = version;
    std::string fileMd5 = md5;

    AriaDowloadMgr::getInstance().URLDownloadFile(
        url, outPath, {}, requestId,
        [this, outPath, new_ver, fileMd5, outFileName, copyUrl = url](const std::string &reqId,
            const PrettyUtil::HttpResponse &res) {
            LOG(INFO) << __FUNCTION__ << " errorCode: " << res.errorCode << " httpStatus: " << res.httpStatus
                      << " errorMsg: " << res.errorMessage;

            if (res.errorCode == PrettyUtil::ErrorCode::OK && PathFileExists(outPath.c_str())) {

                std::string md5 = ComputeFileMD5(outPath);
                if (fileMd5 != md5) {
                    LOG(INFO) << __FUNCTION__ << "  fileMd5 check failed: " << fileMd5;
                    DeleteFile(outPath.c_str());
                    return;
                }
                HandleDownloadSuccess(outPath, new_ver, md5, outFileName);
            }
            else {
                CurlDownloadNewPackage(new_ver, copyUrl, fileMd5);
            }
        },
        [](const std::string &reqId, int d, int t) {
            LOG(INFO) << __FUNCTION__ << " total: " << t << "  downloaded: " << d;
        });
}

void ServerHandler::CurlDownloadNewPackage(const std::string &version, const std::string &url,
    const std::string &md5)
{
    LOG(INFO) << __FUNCTION__ << "  version: " << version << "  current version: " << CLIENT_VERSION
              << " url: " << url;

    if (base::Version(version) <= base::Version(CLIENT_VERSION)) {
        LOG(INFO) << __FUNCTION__ << "already in newest!";
        return;
    }

    std::string requestId;
    std::wstring outPath     = GetAppDataFolderSubPath(L"packages");
    std::wstring outFileName = L"prettytext_";
    outFileName += ZW_UTF2W(version);
    outFileName += L".exe";

    outPath += L"\\";
    outPath += outFileName;

    if (PathFileExists(outPath.c_str())) {
        return;
    }
    auto new_ver        = version;
    std::string fileMd5 = md5;

    AriaDowloadMgr::getInstance().CurlDownloadFile(
        url, outPath, {}, requestId,
        [this, outPath, new_ver, fileMd5, outFileName](const std::string &reqId,
            const PrettyUtil::HttpResponse &res) {
            LOG(INFO) << __FUNCTION__ << " errorCode: " << res.errorCode << " httpStatus: " << res.httpStatus
                      << " errorMsg: " << res.errorMessage;

            if (res.errorCode == PrettyUtil::ErrorCode::OK && PathFileExists(outPath.c_str())) {

                std::string md5 = ComputeFileMD5(outPath);
                if (fileMd5 != md5) {
                    LOG(INFO) << __FUNCTION__ << "  fileMd5 check failed: " << fileMd5;
                    DeleteFile(outPath.c_str());
                    return;
                }
                HandleDownloadSuccess(outPath, new_ver, md5, outFileName);
            }
        },
        [](const std::string &reqId, int d, int t) {
            LOG(INFO) << __FUNCTION__ << " total: " << t << "  downloaded: " << d;
        });
}


bool ServerHandler::InstallNewPackage()
{
    auto outPath  = EditorAppDb::Singleton().GetProperty("package_install_path");
    auto version  = EditorAppDb::Singleton().GetProperty("package_install_version");
    auto md5      = EditorAppDb::Singleton().GetProperty("package_install_md5");
    auto fileName = ZW_UTF2W(EditorAppDb::Singleton().GetProperty("package_install_fileName"));

    std::wstring installPath = GetAppDataFolderSubPath(L"packages",true);
    for (const auto &entry : std::filesystem::directory_iterator(installPath)) {
        if (entry.is_regular_file()) {
            if (entry.path().filename().wstring() != fileName || outPath.empty()) {
                std::error_code ec;
                std::filesystem::remove(entry.path(), ec);
                if (ec) {
                    LOG(WARNING) << "Failed to delete file: " << entry.path().string()
                                 << ", error: " << ec.message();
                }
                else {
                    LOG(INFO) << "Deleted old package file: " << entry.path().string();
                }
            }
        }
    }

    if (!outPath.empty()) {
        auto installPackage = ZW_UTF2W(outPath);
        if (PathFileExists(installPackage.c_str())) {
            base::Version verNew(version);
            base::Version verCurrent(CLIENT_VERSION);

            if (verNew > verCurrent && md5 == ComputeFileMD5(installPackage)) {
                ShellExecute(nullptr, L"open", ZW_UTF2W(outPath).c_str(), L"/S", nullptr, SW_HIDE);
                return true;
            }
            else {
                EditorAppDb::Singleton().DeleteProperty("package_install_path");
                EditorAppDb::Singleton().DeleteProperty("package_install_version");
                fs::path uploadPath(ZW_UTF2W(outPath));
                std::error_code ec;
                fs::remove(uploadPath, ec);
                LOG(INFO) << "remove path: " << outPath << " error code: " << ec;
            }
        }
    }
    return false;
}

void ServerHandler::initialize()
{
    LOG(INFO) << __FUNCTION__;
    HandleDmpFiles();
    PrewarmSyntaxPlugins();
    PrewarmWebAppBundle();
}

void ServerHandler::PrewarmSyntaxPlugins()
{
    auto& db = EditorAppDb::Singleton();
    if (db.GetProperty("syntax_plugin_prewarm_version") == CLIENT_VERSION) {
        return;
    }

    TaskManager::Singleton().PostWorkerTask([] {
        if (!syntax::SyntaxService::Instance().Initialize()) {
            LOG(WARNING) << "PrewarmSyntaxPlugins: syntax service init failed, retry on next launch";
            return;
        }
        static const char* kLanguages[] = {"c", "cpp", "python", "javascript"};
        bool all_ready = true;
        for (const char* language : kLanguages) {
            std::string error;
            if (!syntax::SyntaxService::Instance().EnsureLanguageReady(language, &error)) {
                LOG(WARNING) << "PrewarmSyntaxPlugins: prewarm language failed: " << language
                             << " error: " << error;
                all_ready = false;
            }
        }
        if (!all_ready) {
            return;  // retry on the next launch
        }
        TaskManager::Singleton().PostUITask([] {
            EditorAppDb::Singleton().AddProperty("syntax_plugin_prewarm_version", CLIENT_VERSION);
        });
    });
}

void ServerHandler::PrewarmWebAppBundle()
{
    // New web app pages ship as a downloadable bundle; check once per launch so
    // an old client picks them up without a full update.
    TaskManager::Singleton().PostWorkerTask([] {
        std::string error;
        if (!WebAppBundle::Instance().EnsureLatest(&error)) {
            LOG(WARNING) << "PrewarmWebAppBundle: webapp bundle refresh failed: " << error;
        }
        else if (!error.empty()) {
            LOG(WARNING) << "PrewarmWebAppBundle: webapp bundle kept current: " << error;
        }
    });
}

void ServerHandler::SendTelemetry()
{
    // Attribute this batch to whoever is signed in at flush time (the account
    // may change mid-session). Empty when logged out.
    std::string account_id;
    auto& syncDb = PrettyUtil::RemoteSyncDb::Singleton();
    if (syncDb.HasSession()) {
        account_id = syncDb.Session().accountId;
    }
    telemetry::Telemetry::set_account_id(account_id);

    auto telemetry = telemetry::Telemetry::flush();
    if (telemetry.empty()) {
        return;
    }

    std::string requestId;
    ZwStringW url = L"https://prettytext.cc/telemetry/v1";

    AriaDowloadMgr::getInstance().Post(url, telemetry, {{L"Content-Type", L"application/json"}}, requestId,
        [this](const std::string &reqId, const PrettyUtil::HttpResponse &res) {
            if (res.errorCode != PrettyUtil::ErrorCode::OK ||
                res.httpStatus < 200 || res.httpStatus >= 300) {
                LOG(WARNING) << __FUNCTION__ << " telemetry upload failed"
                             << " errorCode: " << res.errorCode << " httpStatus: " << res.httpStatus
                             << " errorMsg: " << res.errorMessage;
            }
        });
}

void ServerHandler::OnIdle()
{
    SendTelemetry();
    checkForNewVersion();
}

std::string ServerHandler::calculateSha256(const std::string &input)
{
    std::string hash = base::SHA1HashString(input);

    std::stringstream ss;
    for (unsigned char c : hash) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)c;
    }

    return ss.str();
}

void ServerHandler::checkForNewVersion()
{
    auto now = std::chrono::steady_clock::now();
    if (now - m_lastVersionCheckTime < m_versionCheckInterval) {
        return;
    }

    m_lastVersionCheckTime = now;

    if (ZwBaseGetGlobalData()->IsRunningAsMSIX()) {
        LOG(INFO) << __FUNCTION__ << "  IsRunningAsMSIX return";
        return;
    }

    std::string requestId;
    std::string installType = "Public";
    if (!IsPublicInstall()) {
        installType = "Zoom";
    }
    LOG(INFO) << __FUNCTION__ << " installType: " << installType;

    AriaDowloadMgr::getInstance().Get(L"https://prettytext.cc/update/latest", {}, requestId,
        [this, installType, packType = GetInstallPackType()](const std::string &reqId,
            const PrettyUtil::HttpResponse &res) {
            LOG(INFO) << __FUNCTION__ << "  errorCode: " << res.errorCode << "  res: " << res.response;
            if (res.errorCode != PrettyUtil::ErrorCode::OK || res.httpStatus != 200) {
                LOG(WARNING) << __FUNCTION__ << "  update check failed"
                             << "  errorCode: " << res.errorCode << "  httpStatus: " << res.httpStatus
                             << "  errorMsg: " << res.errorMessage;
            }
            if (res.errorCode == PrettyUtil::ErrorCode::OK) {
                json j = json::parse(res.response, nullptr, false);
                if (j.is_discarded()) {
                    LOG(WARNING) << __FUNCTION__ << "  update response is not valid json: " << res.response;
                    return;
                }

                // The update payload may carry the sync endpoint; prefer it over
                // the local default. Handled before the version checks so it
                // applies even when no package is offered.
                std::string syncUrl;
                auto readSyncUrl = [](const json& node, std::string& out) {
                    if (!node.is_object()) return;
                    auto direct = node.find("sync.server_url");
                    if (direct != node.end() && direct->is_string()) {
                        out = direct->get<std::string>();
                        return;
                    }
                    auto sync = node.find("sync");
                    if (sync != node.end() && sync->is_object()) {
                        auto url = sync->find("server_url");
                        if (url != sync->end() && url->is_string()) out = url->get<std::string>();
                    }
                };
                if (j.contains(installType)) readSyncUrl(j[installType], syncUrl);
                if (syncUrl.empty()) readSyncUrl(j, syncUrl);
                if (!syncUrl.empty()) {
                    std::string syncError;
                    if (!PrettyUtil::RemoteSyncDb::Singleton().UpdateServerUrl(syncUrl, &syncError)) {
                        LOG(WARNING) << __FUNCTION__ << "  sync.server_url apply failed: " << syncError;
                    }
                }

                if (!j.contains(installType)) {
                    return;
                }
                auto v = j[installType];
                if (!v.contains("version")) {
                    return;
                }
                const std::string packKey = (packType == "Min") ? "Min" : "Full";
                if (!v.contains(packKey)) {
                    return;
                }
                auto pack = v[packKey];
                if (pack.contains("url") && pack.contains("md5")) {
                    DownloadNewPackage(v["version"],
                        "https://prettytext.cc" + std::string(pack["url"]),
                        std::string(pack["md5"]));
                }
            }
        });
}

void ServerHandler::HandleDownloadSuccess(const std::wstring &outPath, const std::string &new_ver,
    const std::string &md5, const std::wstring &outFileName)
{
    EditorAppDb::Singleton().AddProperty("package_install_path", ZW_W2UTF(outPath));
    EditorAppDb::Singleton().AddProperty("package_install_version", new_ver);
    EditorAppDb::Singleton().AddProperty("package_install_md5", md5);
    EditorAppDb::Singleton().AddProperty("package_install_fileName", ZW_W2UTF(outFileName));

    basic_dialog::show_msg_box(*EditorSI.GetView(), button_ok | button_cancel, "",
        PR_STR(PR_STR_DLG_NEW_VERSION_AVAILABLE),
        [outPath](int64_t btn_id, std::string &text) {
            if (btn_id == common_control_ok) {
                ZwBaseGetGlobalData()->SetExitClosure(
                    [outPath] { ShellExecute(nullptr, L"open", outPath.c_str(), L"/S", nullptr, SW_HIDE); });
                // The update runs inside a dialog and has no window of its own: ask the
                // host to run its exit path (the installer starts from the exit closure).
                BaseAppSink* sink = AppImpl::Singleton().GetHostSink();
                if (nullptr == sink) {
                    LOG(ERROR) << "update: host sink is missing, cannot request exit";
                    return;
                }
                InvokeParas para;
                sink->OnEditorAppNotify(EditorAppNotifySinkCmd_RequestExit, para);
            }
        });
}

} // namespace editor_app
