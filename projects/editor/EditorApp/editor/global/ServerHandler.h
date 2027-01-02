#pragma once

namespace editor_app {
class ServerHandler
{
public:
    ServerHandler();
    void HttpUploadFiles(const std::wstring &path);
    void HandleDmpFiles();
    void DownloadNewPackage(const std::string &version, const std::string &url, const std::string &md5);
    void CurlDownloadNewPackage(const std::string &version, const std::string &url, const std::string &md5);
    void HandleDownloadSuccess(const std::wstring &outPath, const std::string &new_ver,
        const std::string &md5, const std::wstring &outFileName);

    bool InstallNewPackage();
    void initialize();
    void SendTelemetry();
    void OnIdle();

private:
    std::chrono::steady_clock::time_point m_lastVersionCheckTime;
    const std::chrono::minutes m_versionCheckInterval = std::chrono::minutes(500);
    std::string calculateSha256(const std::string &input);
    void checkForNewVersion();
    // Silently downloads the common grammar plugins in the background once per
    // client version. No UI; failures are retried on the next launch.
    void PrewarmSyntaxPlugins();
    // Checks for a newer web app bundle (webapps.zip) in the background so new
    // web app pages reach installed clients without a full update.
    void PrewarmWebAppBundle();
};
} // namespace editor_app