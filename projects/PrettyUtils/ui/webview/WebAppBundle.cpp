#include "stdafx.h"
#include "WebAppBundle.h"

#include "PrettyUtils/base/webservice/HttpRequestMgr.h"
#include "PrettyUtils/helper/ZwWinApiHelp.h"
#include "ZipArchive.h"

#include <bcrypt.h>
#include <nlohmann/json.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// Manifest channel for the web app bundle. Mirrors the tree-sitter plugin
// channel; a future incompatible format adds a sibling version directory.
constexpr char kBundleHostBase[] = "https://plugin.prettytext.cc/webapp/";
constexpr wchar_t kBundleFolder[] = L"webapp";
constexpr wchar_t kZipName[] = L"webapps.zip";
constexpr wchar_t kCurrentMarker[] = L"current.json";

// Dev switch. The downloaded bundle wins whenever its marker records the same
// client version, which is normally right but hides a locally rebuilt
// webapps.zip behind the bundle published for that version. Setting
// PRETTYTEXT_WEBAPP_NO_DOWNLOAD=1 keeps the built-in bundle authoritative and
// stops the manifest check entirely.
bool DownloadDisabled() {
  wchar_t value[2] = {0};
  return ::GetEnvironmentVariableW(L"PRETTYTEXT_WEBAPP_NO_DOWNLOAD", value, 2) > 0;
}

// Compatibility gate lives in the URL: a client only ever reads the channel that
// matches the host API it implements, so it can never pull a bundle built for a
// newer API. The manifest `api` field is kept as a secondary sanity check.
std::string BundleBaseUrl() {
  return std::string(kBundleHostBase) + "api" + std::to_string(WebAppBundle::kHostApi) + "/";
}

std::string ManifestUrl() {
  return BundleBaseUrl() + "manifest.json";
}

std::wstring BundleRoot() {
  return GetAppDataFolderSubPath(kBundleFolder, true);
}

void SetError(std::string* error, const std::string& message) {
  if (error != nullptr) *error = message;
}

bool ReadBinary(const fs::path& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return true;
}

struct BaselineInfo {
  std::string version;
  int api = 0;
};

// Version and host API of the bundle compiled into PrettyRes.dll. Read from its
// own resource so neither requires opening the zip.
BaselineInfo ReadBaselineInfo() {
  BaselineInfo info;
  int size = 0;
  void* data = nullptr;
  if (!PrettyRes_GetRes(IDR_JSON_WEBAPP_VERSION, L"JSON", data, size) || data == nullptr ||
      size <= 0) {
    return info;
  }
  const char* begin = static_cast<const char*>(data);
  const json root = json::parse(begin, begin + size, nullptr, false);
  if (root.is_discarded() || !root.is_object()) return info;
  const auto version_it = root.find("version");
  if (version_it != root.end() && version_it->is_string()) {
    info.version = version_it->get<std::string>();
  }
  const auto api_it = root.find("api");
  if (api_it != root.end() && api_it->is_number_integer()) {
    info.api = api_it->get<int>();
  }
  return info;
}

// Compares two dotted numeric versions, component by component. Non-numeric
// components contribute 0, which is enough for the bundle stamp.
int CompareVersion(const std::string& a, const std::string& b) {
  size_t ia = 0;
  size_t ib = 0;
  while (ia < a.size() || ib < b.size()) {
    long long va = 0;
    long long vb = 0;
    while (ia < a.size() && a[ia] != '.') {
      if (a[ia] >= '0' && a[ia] <= '9') va = va * 10 + (a[ia] - '0');
      ++ia;
    }
    while (ib < b.size() && b[ib] != '.') {
      if (b[ib] >= '0' && b[ib] <= '9') vb = vb * 10 + (b[ib] - '0');
      ++ib;
    }
    if (va != vb) return va < vb ? -1 : 1;
    if (ia < a.size()) ++ia;
    if (ib < b.size()) ++ib;
  }
  return 0;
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
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_length),
                          sizeof(object_length), &written, 0) < 0) {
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

bool ParseManifest(const std::string& text, int* api, std::string* base_url,
                   std::string* version, std::string* file, std::string* sha256,
                   unsigned long long* size, std::string* error) {
  json root = json::parse(text, nullptr, false);
  if (root.is_discarded() || !root.is_object()) {
    SetError(error, "webapp manifest is not valid JSON");
    return false;
  }
  const auto bundle_it = root.find("bundle");
  if (bundle_it == root.end() || !bundle_it->is_object()) {
    SetError(error, "webapp manifest has no bundle object");
    return false;
  }
  try {
    *api = root.value("api", 0);
    *base_url = root.value("base_url", std::string());
    *version = bundle_it->value("version", std::string());
    *file = bundle_it->value("file", std::string());
    *sha256 = bundle_it->value("sha256", std::string());
    *size = bundle_it->value("size", 0ULL);
  } catch (const json::exception&) {
    SetError(error, "webapp manifest has unexpected field types");
    return false;
  }
  if (version->empty() || file->empty()) {
    SetError(error, "webapp manifest bundle is incomplete");
    return false;
  }
  return true;
}

}  // namespace

WebAppBundle& WebAppBundle::Instance() {
  static WebAppBundle instance;
  return instance;
}

void WebAppBundle::Initialize() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (initialized_) return;
  initialized_ = true;
  const BaselineInfo baseline = ReadBaselineInfo();
  baseline_version_ = baseline.version;
  baseline_api_ = baseline.api;
  if (baseline_api_ > kHostApi) {
    // The bundled webapp is newer than the native command set: the release was
    // built in the wrong order. Keep serving it (there is no other bundle) but
    // surface the mismatch here instead of failing later inside web app JS.
    LOG(WARNING) << "webapp baseline requires api " << baseline_api_
                 << " but this client implements " << kHostApi;
  }
  ResolveActiveLocked();
}

void WebAppBundle::ResolveActiveLocked() {
  active_path_.clear();
  active_version_ = baseline_version_;

  if (DownloadDisabled()) {
    LOG(INFO) << "webapp bundle: baseline " << baseline_version_ << " (download disabled)";
    return;
  }

  const std::wstring root = BundleRoot();
  if (root.empty()) return;

  std::string marker_text;
  if (!ReadBinary(root + L"\\" + kCurrentMarker, marker_text)) return;

  // The marker records which client produced the bundle. After a client update
  // the built-in baseline is authoritative until the background check confirms
  // the server still publishes this bundle, so a bundle left over from an older
  // client can never shadow a newer baseline.
  const json marker = json::parse(marker_text, nullptr, false);
  if (marker.is_discarded() || !marker.is_object()) return;
  const auto client_it = marker.find("client");
  const auto bundle_it = marker.find("bundle");
  if (client_it == marker.end() || !client_it->is_string() ||
      client_it->get<std::string>() != CLIENT_VERSION) {
    return;
  }
  if (bundle_it == marker.end() || !bundle_it->is_string()) return;

  const std::string version = bundle_it->get<std::string>();
  if (version.empty()) return;

  if (CompareVersion(baseline_version_, version) > 0) {
    // The embedded bundle is newer than the published one on this api channel
    // (normal while a page is developed against a local build). Keep the local
    // bundle instead of letting the download shadow it.
    LOG(INFO) << "webapp bundle: baseline " << baseline_version_ << " is newer than "
               << version << ", ignoring the downloaded bundle";
    return;
  }

  const std::wstring zip = root + L"\\" + ZW_UTF2W(version) + L"\\" + kZipName;
  if (::GetFileAttributesW(zip.c_str()) == INVALID_FILE_ATTRIBUTES) return;

  active_path_ = zip;
  active_version_ = version;
  LOG(INFO) << "webapp bundle: downloaded " << version;
}

bool WebAppBundle::ReadActiveBytes(std::string& bytes) {
  Initialize();
  std::wstring path;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    path = active_path_;
  }
  if (path.empty()) return false;

  if (!ReadBinary(path, bytes) || bytes.empty()) {
    // The bundle vanished or is being replaced; fall back to the resource.
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_path_ == path) {
      active_path_.clear();
      active_version_ = baseline_version_;
    }
    return false;
  }
  return true;
}

bool WebAppBundle::HasActiveBundle() {
  Initialize();
  std::lock_guard<std::mutex> lock(mutex_);
  return !active_path_.empty();
}

std::string WebAppBundle::ActiveVersion() {
  Initialize();
  std::lock_guard<std::mutex> lock(mutex_);
  return active_version_;
}

std::string WebAppBundle::ActiveCacheKey() {
  std::lock_guard<std::mutex> lock(mutex_);
  return active_path_.empty() ? ("baseline:" + baseline_version_)
                              : ("disk:" + active_version_);
}

std::shared_ptr<CZipArchive> WebAppBundle::AcquireActiveArchive() {
  Initialize();

  std::lock_guard<std::mutex> archive_lock(archive_mutex_);

  std::string key = ActiveCacheKey();
  if (archive_ != nullptr && archive_key_ == key) {
    return archive_;
  }

  std::string bytes;
  if (ReadActiveBytes(bytes)) {
    // The active bundle may have changed between the cache check and the read.
    key = ActiveCacheKey();
  } else {
    int res_size = 0;
    void* res_data = nullptr;
    if (!PrettyRes_GetRes(IDR_ZIP_PRETTY_WEBAPP, L"ZIP", res_data, res_size) ||
        res_data == nullptr || res_size <= 0) {
      archive_.reset();
      archive_key_.clear();
      return nullptr;
    }
    bytes.assign(static_cast<const char*>(res_data), static_cast<size_t>(res_size));
    std::lock_guard<std::mutex> lock(mutex_);
    key = "baseline:" + baseline_version_;
  }

  const std::shared_ptr<StreamReader> stream =
      StreamReader::CreateForData(bytes.data(), bytes.size());
  auto archive = std::make_shared<CZipArchive>();
  if (stream == nullptr || archive == nullptr || !archive->Load(stream, "", true)) {
    return nullptr;
  }

  archive_ = archive;
  archive_key_ = key;
  return archive_;
}

int WebAppBundle::BaselineApi() {
  Initialize();
  std::lock_guard<std::mutex> lock(mutex_);
  return baseline_api_;
}

bool WebAppBundle::RefreshManifest(std::string* error) {
  if (DownloadDisabled()) {
    SetError(error, "webapp download disabled");
    return false;
  }
  PrettyUtil::HttpResponse response;
  if (!PrettyUtil::HttpRequestMgr::Singleton().GetSync(ManifestUrl(), {}, response)) {
    SetError(error, "webapp manifest request failed");
    return false;
  }
  if (response.httpStatus != 200 || response.errorCode != PrettyUtil::ErrorCode::OK) {
    SetError(error, "webapp manifest HTTP status " + std::to_string(response.httpStatus));
    return false;
  }

  Manifest manifest;
  std::string parse_error;
  if (!ParseManifest(response.response, &manifest.api, &manifest.base_url, &manifest.version,
                     &manifest.file, &manifest.sha256, &manifest.size, &parse_error)) {
    SetError(error, parse_error);
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  remote_ = std::move(manifest);
  remote_text_ = response.response;
  return true;
}

bool WebAppBundle::EnsureLatest(std::string* error) {
  Initialize();
  std::lock_guard<std::mutex> install_lock(install_mutex_);

  if (!RefreshManifest(error)) return false;

  Manifest manifest;
  std::string manifest_text;
  std::string current_version;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    manifest = remote_;
    manifest_text = remote_text_;
    current_version = active_version_;
  }

  if (manifest.api > kHostApi) {
    // The client is older than the bundle; keep what we have rather than
    // serving web apps that expect native commands this build lacks.
    SetError(error, "webapp bundle requires api " + std::to_string(manifest.api));
    return true;
  }

  if (!current_version.empty() && CompareVersion(manifest.version, current_version) <= 0) {
    return true;
  }

  std::string base = manifest.base_url.empty() ? BundleBaseUrl() : manifest.base_url;
  if (!base.empty() && base.back() != '/') base.push_back('/');
  const std::string url = base + manifest.file;

  PrettyUtil::HttpResponse response;
  if (!PrettyUtil::HttpRequestMgr::Singleton().GetSync(url, {}, response)) {
    SetError(error, "webapp bundle download failed: " + manifest.version);
    return false;
  }
  if (response.httpStatus != 200 || response.errorCode != PrettyUtil::ErrorCode::OK) {
    SetError(error, "webapp bundle download HTTP status " +
                        std::to_string(response.httpStatus) + ": " + manifest.version);
    return false;
  }

  const std::string& bytes = response.response;
  if (manifest.size != 0 && bytes.size() != manifest.size) {
    SetError(error, "webapp bundle size mismatch: " + manifest.version);
    return false;
  }
  if (!manifest.sha256.empty()) {
    std::string digest;
    if (!Sha256Hex(bytes.data(), bytes.size(), digest) ||
        _stricmp(digest.c_str(), manifest.sha256.c_str()) != 0) {
      SetError(error, "webapp bundle hash mismatch: " + manifest.version);
      return false;
    }
  }

  const fs::path root = BundleRoot();
  if (root.empty()) {
    SetError(error, "webapp bundle directory is unavailable");
    return false;
  }
  const fs::path version_dir = root / ZW_UTF2W(manifest.version);
  const fs::path staging_dir = root / ZW_UTF2W(".staging-" + manifest.version);

  std::error_code ec;
  fs::create_directories(root, ec);
  fs::remove_all(staging_dir, ec);
  fs::create_directories(staging_dir, ec);
  if (ec) {
    SetError(error, "cannot create webapp staging directory");
    return false;
  }

  {
    std::ofstream out(staging_dir / kZipName, std::ios::binary | std::ios::trunc);
    if (!out) {
      SetError(error, "cannot write webapp bundle archive");
      fs::remove_all(staging_dir, ec);
      return false;
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
      SetError(error, "cannot write webapp bundle archive");
      fs::remove_all(staging_dir, ec);
      return false;
    }
  }
  {
    std::ofstream out(staging_dir / L"manifest.json", std::ios::binary | std::ios::trunc);
    out.write(manifest_text.data(), static_cast<std::streamsize>(manifest_text.size()));
  }

  // Publish the whole version directory in one step, then flip the marker.
  fs::remove_all(version_dir, ec);
  fs::rename(staging_dir, version_dir, ec);
  if (ec) {
    SetError(error, "cannot activate webapp bundle: " + manifest.version);
    fs::remove_all(staging_dir, ec);
    return false;
  }

  const fs::path marker = root / kCurrentMarker;
  const fs::path marker_tmp = root / L"current.json.tmp";
  {
    json marker_json = json::object();
    marker_json["client"] = CLIENT_VERSION;
    marker_json["bundle"] = manifest.version;
    std::ofstream out(marker_tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      SetError(error, "cannot write webapp bundle marker");
      return false;
    }
    out << marker_json.dump();
  }
  if (!::MoveFileExW(marker_tmp.c_str(), marker.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    SetError(error, "cannot activate webapp bundle marker");
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    active_path_ = (version_dir / kZipName).wstring();
    active_version_ = manifest.version;
  }
  return true;
}
