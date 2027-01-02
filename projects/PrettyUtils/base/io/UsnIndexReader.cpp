#include "stdafx.h"
#include "UsnIndexReader.h"

#include "../../../PrettyTextSrv/src/ipc/protocol.h"
#include "../../../PrettyTextSrv/src/mmf/mmf_store.h"
#include "CleanupPolicy.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace usn_index {
namespace {

using pti::mmf::Header;
using pti::mmf::RecId;
using pti::mmf::Record;
using pti::mmf::Store;

std::wstring EnvVarW(const wchar_t* name) {
  wchar_t buffer[1024] = {0};
  const DWORD length = ::GetEnvironmentVariableW(name, buffer, _countof(buffer));
  if (length == 0 || length >= _countof(buffer)) return {};
  return std::wstring(buffer, length);
}

std::wstring ServiceDbDir() {
  const std::wstring overridePath = EnvVarW(L"PRETTYTEXT_MMF_DB");
  if (!overridePath.empty()) {
    const size_t sep = overridePath.find_last_of(L"\\/");
    if (sep != std::wstring::npos && sep >= 2) return overridePath.substr(0, sep);
  }
  std::wstring base = EnvVarW(L"APPDATA");
  if (base.empty()) {
    wchar_t exePath[MAX_PATH] = {0};
    if (::GetModuleFileNameW(nullptr, exePath, _countof(exePath)) > 0) {
      std::wstring dir(exePath);
      const size_t sep = dir.find_last_of(L"\\/");
      if (sep != std::wstring::npos) dir.resize(sep);
      base = dir;
    }
  }
  return base + L"\\prettytext\\file_index" + pti::ipc::instanceSuffix();
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) return {};
  const int length = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(),
                                           nullptr, 0, nullptr, nullptr);
  if (length <= 0) return {};
  std::string out((size_t)length, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), out.data(), length,
                        nullptr, nullptr);
  return out;
}

std::string AsciiLower(std::string text) {
  for (char& ch : text) {
    const unsigned char c = (unsigned char)ch;
    if (c >= 'A' && c <= 'Z') ch = (char)(c - 'A' + 'a');
  }
  return text;
}

std::string NormalizeRootUtf8(const std::string& root) {
  std::string out = root;
  for (char& ch : out) {
    if (ch == '/') ch = '\\';
  }
  while (out.size() > 3 && !out.empty() && out.back() == '\\') out.pop_back();
  return out;
}

bool PathUnderRoot(const std::string& path, const std::string& normalizedRoot) {
  if (normalizedRoot.empty()) return false;
  const std::string p = AsciiLower(path);
  const std::string r = AsciiLower(normalizedRoot);
  if (r.back() == '\\') return p.compare(0, r.size(), r) == 0 && p.size() > r.size();
  if (p.size() <= r.size()) return false;
  if (p.compare(0, r.size(), r) != 0) return false;
  return p[r.size()] == '\\';
}

bool DriveLetterOf(const std::wstring& root, wchar_t& letter) {
  if (root.size() < 2) return false;
  const wchar_t c = root[0];
  if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) || root[1] != L':') return false;
  letter = (c >= L'a') ? (wchar_t)(c - L'a' + L'A') : c;
  return true;
}

bool HeaderMatchesDrive(const Header* h, wchar_t letter) {
  if (h == nullptr || h->labelLen == 0 || h->labelLen > sizeof(h->label)) return false;
  const size_t len = h->labelLen;
  if (len < 2) return false;
  const char first = h->label[0];
  const char up = (first >= 'a' && first <= 'z') ? (char)(first - 'a' + 'A') : first;
  return up == (char)letter && h->label[1] == ':';
}

// Maps the generation file of the volume that holds \`root\`. Fails closed: no
// index file, no result (the callers never walk the disk as a fallback).
std::unique_ptr<Store> OpenVolumeStore(const std::wstring& root, std::string& error) {
  wchar_t letter = 0;
  if (!DriveLetterOf(root, letter)) {
    error = "unsupported_root";
    return nullptr;
  }
  const std::wstring dbDir = ServiceDbDir();
  WIN32_FIND_DATAW fd = {};
  const std::wstring pattern = dbDir + L"\\prettytext_srv.*.db";
  HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
  if (hFind == INVALID_HANDLE_VALUE) {
    error = "index_unavailable";
    return nullptr;
  }
  std::unique_ptr<Store> found;
  do {
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
    const std::wstring path = dbDir + L"\\" + fd.cFileName;
    auto store = std::make_unique<Store>();
    std::string openError;
    if (!store->openReadOnly(path, openError)) continue;
    if (HeaderMatchesDrive(store->header(), letter)) {
      found = std::move(store);
      break;
    }
  } while (::FindNextFileW(hFind, &fd));
  ::FindClose(hFind);
  if (!found) error = "index_unavailable";
  return found;
}

uint64_t MtimeUnixMs(uint64_t filetime) {
  if (filetime < 116444736000000000ULL) return 0;
  return filetime / 10000ULL - 11644473600000ULL;
}

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return {};
  const int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(),
                                           nullptr, 0);
  if (length <= 0) return {};
  std::wstring out((size_t)length, L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), length);
  return out;
}

// NTFS volume metadata lives at the volume root (and below \$Extend). It is not
// user data and must never appear in space analysis results.
bool IsNtfsMetadataName(const std::string& segment) {
  std::string name = AsciiLower(segment);
  const size_t colon = name.find(':');
  if (colon != std::string::npos) name.resize(colon);
  static const char* const kNames[] = {
      "$mft",     "$mftmirr", "$logfile", "$volume", "$attrdef", "$bitmap",
      "$boot",    "$badclus",  "$secure",  "$upcase", "$extend",  "$usnjrnl",
      "$txf",     "$txflog",   "$reparse", "$objid",  "$quota",   "$deleted",
      "$max",
  };
  for (const char* known : kNames) {
    if (name == known) return true;
  }
  return false;
}

bool IsNtfsMetadataPath(const std::string& full) {
  if (full.size() < 4 || full[1] != ':' || full[2] != '\\') return false;
  const size_t end = full.find('\\', 3);
  const std::string first =
      full.substr(3, end == std::string::npos ? std::string::npos : end - 3);
  return IsNtfsMetadataName(first);
}

// Short reason code for paths that Windows owns; empty when the file is an
// ordinary user file.
std::string ProtectionReason(const std::string& fullPath) {
  if (fullPath.size() < 4 || fullPath[1] != ':' || fullPath[2] != '\\') return {};
  const std::string lower = AsciiLower(fullPath);
  const std::string rel   = lower.substr(3);
  const size_t sep        = rel.find('\\');
  const std::string first = sep == std::string::npos ? rel : rel.substr(0, sep);

  if (rel == "pagefile.sys" || rel == "swapfile.sys") return "pagefile";
  if (rel == "hiberfil.sys") return "hibernation";
  if (first == "windows.old" || first == "$windows.~bt" || first == "$windows.~ws") {
    return "windows_old";
  }
  if (first == "$winreagent") return "winre";
  if (first == "$recycle.bin") return "recycle_bin";
  if (first == "system volume information") return "system_volume";

  if (first == "windows" && sep != std::string::npos) {
    const std::string sub = rel.substr(sep + 1);
    if (sub == "winsxs" || sub.rfind("winsxs\\", 0) == 0) return "winsxs";
    if (sub == "installer" || sub.rfind("installer\\", 0) == 0) return "installer";
    if (sub == "softwaredistribution\\download" ||
        sub.rfind("softwaredistribution\\download\\", 0) == 0) {
      return "update_cache";
    }
  }
  if (rel.find("\\deliveryoptimization\\") != std::string::npos ||
      rel.rfind("deliveryoptimization\\", 0) == 0) {
    return "update_cache";
  }
  if (cleanup::IsProtectedPath(Utf8ToWide(fullPath))) return "protected";
  return {};
}

}  // namespace

LargeFilesResult FindLargeFiles(const std::wstring& root, uint64_t minSize,
                                const std::vector<std::wstring>& exts, size_t limit) {
  LargeFilesResult result;
  if (limit == 0) limit = 1;

  std::string error;
  std::unique_ptr<Store> store = OpenVolumeStore(root, error);
  if (!store) {
    result.error = error;
    return result;
  }

  const std::string rootU8 = NormalizeRootUtf8(WideToUtf8(root));
  std::unordered_set<std::string> extSet;
  for (const std::wstring& ext : exts) {
    std::string lower = AsciiLower(WideToUtf8(ext));
    if (lower.empty()) continue;
    if (lower[0] != '.') lower.insert(lower.begin(), '.');
    extSet.insert(std::move(lower));
  }

  struct HeapCompare {
    bool operator()(const LargeFile& a, const LargeFile& b) const { return a.size > b.size; }
  };
  std::priority_queue<LargeFile, std::vector<LargeFile>, HeapCompare> heap;

  const Header* h = store->header();
  const RecId count = (RecId)h->count;
  for (RecId id = 0; id < count; ++id) {
    const Record* r = store->record(id);
    if (r == nullptr) continue;
    if (pti::mmf::tombstoned(*r) || r->nextVersion != 0) continue;
    if ((r->attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
    const uint64_t size = pti::mmf::recSize(*r);
    if (size < minSize) continue;

    if (!extSet.empty()) {
      const std::string name = AsciiLower(std::string(store->name(*r), r->nameLen));
      const size_t dot = name.find_last_of('.');
      if (dot == std::string::npos || extSet.find(name.substr(dot)) == extSet.end()) continue;
    }

    std::string full = store->fullPath(id);
    if (full.empty() || !PathUnderRoot(full, rootU8)) continue;
    if (IsNtfsMetadataPath(full)) continue;

    ++result.matchedFiles;
    result.matchedBytes += size;
    LargeFile file;
    file.path    = std::move(full);
    file.size    = size;
    file.mtimeMs = MtimeUnixMs(pti::mmf::recMtime(*r));
    if (heap.size() < limit) {
      heap.push(std::move(file));
    } else if (file.size > heap.top().size) {
      heap.pop();
      heap.push(std::move(file));
    }
  }

  result.files.reserve(heap.size());
  while (!heap.empty()) {
    result.files.push_back(heap.top());
    heap.pop();
  }
  std::sort(result.files.begin(), result.files.end(),
            [](const LargeFile& a, const LargeFile& b) { return a.size > b.size; });
  for (LargeFile& file : result.files) file.protection = ProtectionReason(file.path);
  result.truncated = result.matchedFiles > limit;
  result.ok = true;
  return result;
}

DirSizesResult DirectorySizes(const std::wstring& root, int depth) {
  DirSizesResult result;
  if (depth < 1) depth = 1;
  if (depth > 8) depth = 8;

  const std::string rootU8 = NormalizeRootUtf8(WideToUtf8(root));
  const bool isVolumeRoot = rootU8.size() == 3 && rootU8[1] == ':' && rootU8[2] == '\\';
  if (!isVolumeRoot) {
    result.error = "unsupported_root";
    return result;
  }

  std::string error;
  std::unique_ptr<Store> store = OpenVolumeStore(root, error);
  if (!store) {
    result.error = error;
    return result;
  }

  struct Group {
    uint64_t bytes = 0;
    uint64_t files = 0;
  };
  std::unordered_map<std::string, Group> groups;

  const Header* h = store->header();
  const RecId count = (RecId)h->count;
  for (RecId id = 0; id < count; ++id) {
    const Record* r = store->record(id);
    if (r == nullptr) continue;
    if (pti::mmf::tombstoned(*r) || r->nextVersion != 0) continue;
    if ((r->attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;

    const uint64_t size = pti::mmf::recSize(*r);
    RecId cur = store->resolveLive(r->parent);
    if (cur == pti::mmf::INVALID_REC) continue;

    std::vector<std::string> segments;
    bool valid = true;
    while (segments.size() < (size_t)depth) {
      const Record* pr = store->record(cur);
      if (pr == nullptr || pti::mmf::tombstoned(*pr)) {
        valid = false;
        break;
      }
      const char* nm = store->name(*pr);
      const bool rootName = (pr->nameLen == 1 && nm[0] == '.');
      if (pr->nameLen > 0 && !rootName) {
        segments.emplace_back(nm, pr->nameLen);
      }
      if (pr->parent == pti::mmf::INVALID_REC) break;
      const RecId next = store->resolveLive(pr->parent);
      const Record* ppr = next == pti::mmf::INVALID_REC ? nullptr : store->record(next);
      if (ppr == nullptr || next == cur || ppr->frn != pr->parentFrn) {
        valid = false;
        break;
      }
      cur = next;
    }
    if (!valid) continue;

    if (IsNtfsMetadataPath(store->fullPath(id))) continue;

    ++result.totalFiles;
    result.totalBytes += size;
    if (segments.empty()) continue;
    std::string key;
    for (auto it = segments.rbegin(); it != segments.rend(); ++it) {
      if (!key.empty()) key += '\\';
      key += *it;
    }
    Group& g = groups[key];
    g.bytes += size;
    ++g.files;
  }

  result.dirs.reserve(groups.size());
  for (auto& entry : groups) {
    DirSize d;
    d.name  = entry.first;
    d.bytes = entry.second.bytes;
    d.files = entry.second.files;
    result.dirs.push_back(std::move(d));
  }
  std::sort(result.dirs.begin(), result.dirs.end(),
            [](const DirSize& a, const DirSize& b) { return a.bytes > b.bytes; });
  result.ok = true;
  return result;
}

}  // namespace usn_index
