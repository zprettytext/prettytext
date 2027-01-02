#include "stdafx.h"
#include "GifRecorder.h"

#include "PrettyUtils/base/string/StringHelper.h"

#include <shlwapi.h>

#include <string>

namespace gifrecorder {

namespace {

// Nothing exists at `path`.  The repository has no shared helper for this.
bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// `<dir>\<name>`, or the first free `<dir>\<stem> (n).<ext>` after it.  Empty
// when none of them is free.  The write that follows opens with truncation, so
// a collision has to be resolved here or an earlier recording is destroyed
// without a word.
std::wstring UniquePath(const std::wstring& dir, const std::wstring& name) {
  if (dir.empty() || name.empty()) return std::wstring();

  std::wstring prefix = dir;
  if (prefix.back() != L'\\' && prefix.back() != L'/') prefix += L'\\';

  std::wstring candidate = prefix + name;
  if (!FileExists(candidate)) return candidate;

  const wchar_t* ext = PathFindExtensionW(name.c_str());
  const bool hasExt = (ext != nullptr && *ext != L'\0');
  const std::wstring stem =
      hasExt ? name.substr(0, (size_t)(ext - name.c_str())) : name;
  const std::wstring tail = hasExt ? std::wstring(ext) : std::wstring();

  const int kMaxAttempts = 1000;
  for (int n = 2; n <= kMaxAttempts; ++n) {
    candidate = prefix + stem + L" (" + std::to_wstring(n) + L")" + tail;
    if (!FileExists(candidate)) return candidate;
  }
  return std::wstring();
}

}  // namespace

void RegisterGifRecorderHandlers(TauriBridge& bridge) {
  // Naming the output file before it is written.  Synchronous: it is a handful
  // of GetFileAttributesW calls, and the caller is about to write the bytes
  // anyway.  The reasons are kept apart from one another so the page can tell
  // "the folder is gone, pick it again" from a failed write.
  bridge.RegisterHandler("recorder_unique_path", [](const json& payload) -> json {
    std::string dir;
    std::string name;
    if (payload.is_object()) {
      auto d = payload.find("dir");
      if (d != payload.end() && d->is_string()) dir = d->get<std::string>();
      auto n = payload.find("name");
      if (n != payload.end() && n->is_string()) name = n->get<std::string>();
    }

    json res = json::object();
    if (dir.empty() || name.empty()) {
      res["ok"] = false;
      res["reason"] = "bad-args";
      res["path"] = std::string();
      return res;
    }

    const std::wstring dirW = utf2w(dir);
    const DWORD attrs = GetFileAttributesW(dirW.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      res["ok"] = false;
      res["reason"] = "missing-dir";
      res["path"] = std::string();
      return res;
    }

    const std::wstring path = UniquePath(dirW, utf2w(name));
    res["ok"] = !path.empty();
    res["path"] = w2utf(path);
    if (path.empty()) res["reason"] = "no-free-name";
    return res;
  });
}

}  // namespace gifrecorder
