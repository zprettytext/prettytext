#include "stdafx.h"
#include "LanguagePluginManager.h"

#include "PluginVersion.h"
#include "PrettyUtils/base/io/ZipExtract.h"
#include "PrettyUtils/base/webservice/HttpRequestMgr.h"
#include "editor/EditorModel/syntax/TreeSitterLanguageLoader.h"

#include <bcrypt.h>

#include <cstring>
#include <filesystem>
#include <fstream>

#pragma comment(lib, "bcrypt.lib")

namespace syntax {
namespace {

namespace fs = std::filesystem;

// Grammar ABI this build is compiled against. Plugins are served from the
// matching `.../tree-sitter/v<abi>/` channel so a future ABI bump can coexist
// with clients pinned to this one. Keep in sync with scripts/syntax_plugins.py
// (ABI).
constexpr int kGrammarAbi = 15;
constexpr char kPluginHostBase[] = "https://plugin.prettytext.cc/tree-sitter/";

std::string AbiChannelBaseUrl() {
  return std::string(kPluginHostBase) + "v" + std::to_string(kGrammarAbi) + "/";
}

std::string ManifestUrl() {
  return AbiChannelBaseUrl() + "manifest.json";
}

// Downloaded plugins live under a per-ABI directory that mirrors the remote
// v<abi> channel, so an ABI bump can never load a module built against a
// different core. The bundled grammar DLLs stay in the parent directory.
std::wstring LocalPluginRoot() {
  return SyntaxPluginRoot() + L"v" + std::to_wstring(kGrammarAbi) + L"\\";
}

std::string WideToUtf8(const std::wstring& text) {
  if (text.empty()) return std::string();
  const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
  if (size <= 0) return std::string();
  std::string out(static_cast<size_t>(size), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                        nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int size = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0);
  if (size <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
  return out;
}

bool ReadFileToString(const fs::path& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return true;
}

bool Sha256Hex(const void* data, size_t size, std::string& out) {
  out.clear();
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;

  DWORD object_length = 0;
  DWORD hash_length = 0;
  DWORD written = 0;
  std::vector<unsigned char> object;
  do {
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&object_length), sizeof(object_length), &written,
                          0) < 0) {
      break;
    }
    object.resize(object_length);
    if (BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_length),
                          sizeof(hash_length), &written, 0) < 0) {
      break;
    }
    if (BCryptCreateHash(alg, &hash, object.data(), object_length, nullptr, 0, 0) < 0) break;
    if (size > 0 &&
        BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)),
                       static_cast<ULONG>(size), 0) < 0) {
      break;
    }
    std::vector<unsigned char> digest(hash_length);
    if (BCryptFinishHash(hash, digest.data(), hash_length, 0) < 0) break;

    static const char kHex[] = "0123456789abcdef";
    out.reserve(digest.size() * 2);
    for (const unsigned char byte : digest) {
      out.push_back(kHex[byte >> 4]);
      out.push_back(kHex[byte & 0x0F]);
    }
    ok = true;
  } while (false);

  if (hash != nullptr) BCryptDestroyHash(hash);
  if (alg != nullptr) BCryptCloseAlgorithmProvider(alg, 0);
  return ok;
}

void SetError(std::string* error, const std::string& message) {
  if (error != nullptr) *error = message;
}

}  // namespace

LanguagePluginManager& LanguagePluginManager::Instance() {
  static LanguagePluginManager instance;
  return instance;
}

void LanguagePluginManager::Initialize() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (initialized_) return;
  initialized_ = true;
  RescanInstalledLocked();
}

void LanguagePluginManager::RefreshInstalled() {
  RescanInstalled();
}

const LanguagePluginManager::InstalledPlugin* LanguagePluginManager::FindInstalled(
    const std::string& normalized_language) const {
  const auto lang_it = language_to_plugin_.find(normalized_language);
  if (lang_it == language_to_plugin_.end()) return nullptr;
  const auto plugin_it = installed_.find(lang_it->second);
  return plugin_it == installed_.end() ? nullptr : &plugin_it->second;
}

// Owns `mutex_` itself so the install path cannot forget to take it.
void LanguagePluginManager::RescanInstalled() {
  std::lock_guard<std::mutex> lock(mutex_);
  RescanInstalledLocked();
}

void LanguagePluginManager::RescanInstalledLocked() {
  installed_.clear();
  language_to_plugin_.clear();

  const std::wstring root = LocalPluginRoot();
  std::error_code ec;
  if (root.empty() || !fs::is_directory(root, ec)) return;

  for (const auto& id_entry : fs::directory_iterator(root, ec)) {
    if (ec) break;
    if (!id_entry.is_directory(ec)) continue;

    std::wstring best_dir;
    std::string best_version;
    for (const auto& version_entry : fs::directory_iterator(id_entry.path(), ec)) {
      if (ec) break;
      if (!version_entry.is_directory(ec)) continue;
      // Installs are published atomically by renaming the staging directory, so a
      // version directory that contains a manifest is a complete install.
      if (!fs::exists(version_entry.path() / L"manifest.json", ec)) continue;
      const std::string version = WideToUtf8(version_entry.path().filename().wstring());
      if (best_dir.empty() || plugin::CompareVersions(version, best_version) > 0) {
        best_dir = version_entry.path().wstring();
        best_version = version;
      }
    }
    if (best_dir.empty()) continue;

    std::string manifest_text;
    if (!ReadFileToString(fs::path(best_dir) / L"manifest.json", manifest_text)) continue;
    PluginManifest manifest;
    if (!manifest.Parse(manifest_text, nullptr)) continue;
    // The directory is already ABI-scoped; this also rejects a hand-copied or
    // stale install that somehow landed in the current channel.
    if (manifest.abi != 0 && manifest.abi != kGrammarAbi) continue;

    const auto plugin_it = manifest.plugins.find(WideToUtf8(id_entry.path().filename().wstring()));
    if (plugin_it == manifest.plugins.end()) continue;
    const PluginPackage& package = plugin_it->second;

    const std::wstring dll_path = (fs::path(best_dir) / Utf8ToWide(package.dll)).wstring();
    if (package.dll.empty() || !fs::exists(dll_path, ec)) continue;

    InstalledPlugin installed;
    installed.id = plugin_it->first;
    installed.version = package.version;
    installed.dir = best_dir;
    installed.entry = package.entry;
    installed.dll_path = dll_path;
    for (const std::string& highlight : package.highlights) {
      installed.highlights.push_back((fs::path(best_dir) / Utf8ToWide(highlight)).wstring());
    }
    if (!package.fold.empty()) {
      installed.fold = (fs::path(best_dir) / Utf8ToWide(package.fold)).wstring();
    }
    installed.languages = package.languages;

    installed_[installed.id] = installed;
    for (const std::string& language : installed.languages) {
      language_to_plugin_[language] = installed.id;
    }
  }
}

LanguagePluginManager::Status LanguagePluginManager::GetStatus(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const InstalledPlugin* installed = FindInstalled(normalized_language);
  if (installed != nullptr) {
    const auto lang_it = language_to_plugin_.find(normalized_language);
    if (lang_it != language_to_plugin_.end()) {
      const auto manifest_it = remote_.plugins.find(lang_it->second);
      // An install older than the manifest needs a download too. Report it as
      // NotInstalled so callers use the same path as a first-time language.
      if (manifest_it != remote_.plugins.end() &&
          plugin::CompareVersions(installed->version, manifest_it->second.version) < 0) {
        return Status::NotInstalled;
      }
    }
    return Status::Installed;
  }
  if (!FindPluginIdInManifest(normalized_language).empty()) return Status::NotInstalled;
  return Status::Unknown;
}

bool LanguagePluginManager::HasRemoteManifest() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return remote_loaded_;
}

bool LanguagePluginManager::HasPluginLanguage(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return FindInstalled(normalized_language) != nullptr ||
         !FindPluginIdInManifest(normalized_language).empty();
}

std::string LanguagePluginManager::FindPluginIdInManifest(
    const std::string& normalized_language) const {
  for (const auto& entry : remote_.plugins) {
    for (const std::string& language : entry.second.languages) {
      if (language == normalized_language) return entry.first;
    }
  }
  return std::string();
}

std::string LanguagePluginManager::PluginIdForLanguage(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto lang_it = language_to_plugin_.find(normalized_language);
  if (lang_it != language_to_plugin_.end()) return lang_it->second;
  return FindPluginIdInManifest(normalized_language);
}

std::wstring LanguagePluginManager::InstalledDllPath(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const InstalledPlugin* installed = FindInstalled(normalized_language);
  return installed != nullptr ? installed->dll_path : std::wstring();
}

std::string LanguagePluginManager::InstalledEntry(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const InstalledPlugin* installed = FindInstalled(normalized_language);
  return installed != nullptr ? installed->entry : std::string();
}

std::vector<std::wstring> LanguagePluginManager::InstalledHighlightQueries(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const InstalledPlugin* installed = FindInstalled(normalized_language);
  return installed != nullptr ? installed->highlights : std::vector<std::wstring>();
}

std::wstring LanguagePluginManager::InstalledFoldQuery(
    const std::string& normalized_language) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const InstalledPlugin* installed = FindInstalled(normalized_language);
  return installed != nullptr ? installed->fold : std::wstring();
}

bool LanguagePluginManager::RefreshManifest(std::string* error) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    remote_attempted_ = true;
  }
  PrettyUtil::HttpResponse response;
  const std::map<std::string, std::string> headers;
  if (!PrettyUtil::HttpRequestMgr::Singleton().GetSync(ManifestUrl(), headers, response)) {
    SetError(error, "manifest request failed");
    return false;
  }
  if (response.httpStatus != 200 || response.errorCode != PrettyUtil::ErrorCode::OK) {
    SetError(error, "manifest HTTP status " + std::to_string(response.httpStatus));
    return false;
  }
  return ApplyManifest(response.response, error);
}

bool LanguagePluginManager::ApplyManifest(const std::string& json_utf8, std::string* error) {
  PluginManifest manifest;
  std::string parse_error;
  if (!manifest.Parse(json_utf8, &parse_error)) {
    SetError(error, "manifest parse failed: " + parse_error);
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    remote_ = std::move(manifest);
    remote_loaded_ = true;
    remote_attempted_ = true;
  }
  return true;
}

bool LanguagePluginManager::EnsureRemoteManifest(std::string* error) {
  if (HasRemoteManifest()) return true;
  bool attempted = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    attempted = remote_attempted_;
  }
  if (attempted) {
    SetError(error, "manifest unavailable");
    return false;
  }
  return RefreshManifest(error);
}

bool LanguagePluginManager::EnsureInstalled(const std::string& normalized_language,
                                            std::string* error) {
  Initialize();
  std::lock_guard<std::mutex> install_lock(install_mutex_);

  // The manifest decides whether an installed copy is up to date, so it must be
  // available before the early return. A failed fetch is only attempted once
  // per session; offline clients still use a locally installed plugin.
  std::string manifest_error;
  if (!EnsureRemoteManifest(&manifest_error)) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (FindInstalled(normalized_language) != nullptr) return true;
    SetError(error, manifest_error);
    return false;
  }

  std::string plugin_id;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    plugin_id = FindPluginIdInManifest(normalized_language);
    // A manually installed plugin may be absent from the remote manifest.
    if (plugin_id.empty() && FindInstalled(normalized_language) != nullptr) return true;
  }
  if (plugin_id.empty()) {
    SetError(error, "no plugin provides language: " + normalized_language);
    return false;
  }
  return EnsureInstalledById(plugin_id, error);
}

bool LanguagePluginManager::EnsureInstalledById(const std::string& plugin_id,
                                               std::string* error) {
  PluginPackage package;
  std::string base_url;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (remote_.abi != 0 && remote_.abi != kGrammarAbi) {
      SetError(error, "plugin ABI " + std::to_string(remote_.abi) + " is not compatible");
      return false;
    }
    const auto it = remote_.plugins.find(plugin_id);
    if (it == remote_.plugins.end()) {
      SetError(error, "plugin not in manifest: " + plugin_id);
      return false;
    }
    package = it->second;
    base_url = remote_.base_url.empty() ? AbiChannelBaseUrl() : remote_.base_url;

    const auto installed_it = installed_.find(plugin_id);
    if (installed_it != installed_.end() &&
        plugin::CompareVersions(installed_it->second.version, package.version) >= 0) {
      return true;  // already at, or ahead of, the published version
    }
  }

  // Do not retry a recently failed install (offline / repository down).
  {
    std::lock_guard<std::mutex> lock(attempt_mutex_);
    const auto now = std::chrono::steady_clock::now();
    const auto it = last_attempt_.find(plugin_id);
    if (it != last_attempt_.end() && now - it->second < std::chrono::minutes(10)) {
      SetError(error, "install attempt is cooling down: " + plugin_id);
      return false;
    }
    last_attempt_[plugin_id] = now;
  }

  if (!base_url.empty() && base_url.back() != '/') base_url.push_back('/');

  for (const std::string& dependency : package.dependencies) {
    if (!EnsureInstalledById(dependency, error)) return false;
  }

  if (package.file.empty() || package.version.empty()) {
    SetError(error, "plugin manifest entry is incomplete: " + plugin_id);
    return false;
  }

  PrettyUtil::HttpResponse response;
  const std::map<std::string, std::string> headers;
  const std::string url = base_url + package.file;
  if (!PrettyUtil::HttpRequestMgr::Singleton().GetSync(url, headers, response)) {
    SetError(error, "download failed: " + plugin_id);
    return false;
  }
  if (response.httpStatus != 200 || response.errorCode != PrettyUtil::ErrorCode::OK) {
    SetError(error, "download HTTP status " + std::to_string(response.httpStatus) + ": " +
                        plugin_id);
    return false;
  }
  const std::string& bytes = response.response;
  if (package.size != 0 && bytes.size() != package.size) {
    SetError(error, "plugin size mismatch: " + plugin_id);
    return false;
  }
  std::string digest;
  if (!Sha256Hex(bytes.data(), bytes.size(), digest)) {
    SetError(error, "cannot hash plugin: " + plugin_id);
    return false;
  }
  if (!package.sha256.empty() && _stricmp(digest.c_str(), package.sha256.c_str()) != 0) {
    SetError(error, "plugin hash mismatch: " + plugin_id);
    return false;
  }

  const fs::path plugin_dir = fs::path(LocalPluginRoot()) / Utf8ToWide(plugin_id);
  const fs::path version_dir = plugin_dir / Utf8ToWide(package.version);
  const fs::path staging_dir = plugin_dir / (L".staging-" + Utf8ToWide(package.version));
  const fs::path zip_path = plugin_dir / (L".download-" + Utf8ToWide(package.version) + L".zip");

  std::error_code ec;
  fs::create_directories(plugin_dir, ec);
  if (ec) {
    SetError(error, "cannot create plugin directory");
    return false;
  }
  fs::remove_all(staging_dir, ec);

  {
    std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      SetError(error, "cannot write plugin archive");
      return false;
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
      SetError(error, "cannot write plugin archive");
      return false;
    }
  }

  std::string extract_error;
  if (!PrettyUtil::ExtractZipToDirectory(zip_path.wstring(), staging_dir.wstring(),
                                         &extract_error)) {
    SetError(error, "cannot extract plugin: " + extract_error);
    fs::remove(zip_path, ec);
    fs::remove_all(staging_dir, ec);
    return false;
  }

  if (!fs::exists(staging_dir / L"manifest.json", ec)) {
    SetError(error, "plugin package has no manifest.json");
    fs::remove(zip_path, ec);
    fs::remove_all(staging_dir, ec);
    return false;
  }

  fs::remove_all(version_dir, ec);
  fs::rename(staging_dir, version_dir, ec);
  fs::remove(zip_path, ec);
  if (ec) {
    SetError(error, "cannot activate plugin: " + plugin_id);
    fs::remove_all(staging_dir, ec);
    return false;
  }

  RescanInstalled();
  return true;
}

}  // namespace syntax
