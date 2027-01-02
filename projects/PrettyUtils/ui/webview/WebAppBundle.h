#pragma once
#include <memory>
#include <mutex>
#include <string>
#include "PrettyUtils/PrettyUtilsDefine.h"

class CZipArchive;

// Manages the on-disk web app bundle (webapps.zip) so new web app pages can be
// delivered without a full client update.
//
// The copy embedded in PrettyRes.dll is kept as the offline fallback. A bundle
// installed under %AppData%\PrettyText\webapp\<version>\ takes precedence once
// its version marker has been written; the marker is replaced atomically, so a
// half-installed bundle is never served.
//
// EnsureLatest/RefreshManifest do blocking network and disk work and must run
// off the UI thread. ReadActiveBytes/HasActiveBundle are cheap and safe on any
// thread; the archive is copied into memory so the on-disk zip can be replaced
// while a webview is still showing an older bundle.
class PRETTYTEXT_CLASS WebAppBundle {
public:
  static WebAppBundle& Instance();

  // Host-side bundle API this client can serve. A remote bundle advertising a
  // higher `api` is refused so an old client never runs web apps that expect
  // native commands it does not implement. Bump alongside the front end.
  static constexpr int kHostApi = 5;

  // Resolves the active on-disk bundle once. Idempotent.
  void Initialize();

  // Fills `bytes` with the active on-disk webapps.zip. Returns false when only
  // the embedded resource bundle is available (or the file cannot be read).
  bool ReadActiveBytes(std::string& bytes);

  // Archive for the active bundle, loaded once and shared by every webview. It
  // is rebuilt automatically when the active bundle changes, so callers should
  // fetch it per navigation rather than cache it. Returns null when neither an
  // on-disk bundle nor the embedded resource can be read.
  std::shared_ptr<CZipArchive> AcquireActiveArchive();

  // True when an on-disk bundle is active; false when the embedded resource is
  // used (ActiveVersion then reports the embedded baseline version).
  bool HasActiveBundle();
  std::string ActiveVersion();

  // Host API the embedded baseline was built against. Zero when the resource is
  // missing. A value above kHostApi means the client and the bundled webapp are
  // mismatched; Initialize() logs it so the misbuild surfaces early.
  int BaselineApi();

  // Fetches and parses the remote manifest into the cache. Blocking.
  bool RefreshManifest(std::string* error);

  // Downloads, verifies and activates a newer bundle when the remote manifest
  // advertises one. Blocking; call from a worker thread. Returns true when the
  // active bundle is current afterwards (including "already current").
  bool EnsureLatest(std::string* error);

private:
  WebAppBundle() = default;
  ~WebAppBundle() = default;
  WebAppBundle(const WebAppBundle&) = delete;
  WebAppBundle& operator=(const WebAppBundle&) = delete;

  void ResolveActiveLocked();
  std::string ActiveCacheKey();

  struct Manifest {
    int api = 0;
    std::string base_url;
    std::string version;
    std::string file;
    std::string sha256;
    unsigned long long size = 0;
  };

  mutable std::mutex mutex_;
  std::mutex install_mutex_;
  bool initialized_ = false;
  std::wstring active_path_;
  // Empty when no on-disk bundle is active; otherwise the on-disk version.
  std::string active_version_;
  // Version of the copy embedded in PrettyRes.dll (IDR_JSON_WEBAPP_VERSION).
  // Used as the floor so a downloaded bundle can never downgrade the baseline.
  std::string baseline_version_;
  int baseline_api_ = 0;
  Manifest remote_;
  std::string remote_text_;

  // Shared archive cache. `archive_key_` identifies the bundle the cached
  // archive was built from, so a bundle change transparently rebuilds it.
  std::mutex archive_mutex_;
  std::shared_ptr<CZipArchive> archive_;
  std::string archive_key_;
};
