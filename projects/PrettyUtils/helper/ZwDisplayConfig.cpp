#include "stdafx.h"
#include "ZwDisplayConfig.h"

#include "PrettyUtils/helper/ZwWinApiHelp.h"

#include <cstdint>
#include <cstring>

namespace {

const char kSnapshotMagic[8] = {'P', 'T', 'M', 'O', 'N', 'C', 'F', 'G'};
const uint32_t kSnapshotVersion = 1;

struct ZwDisplaySnapshotHeader {
  char     magic[8];
  uint32_t version;
  uint32_t pathCount;
  uint32_t modeCount;
  uint32_t pathSize;
  uint32_t modeSize;
};

std::wstring GetSnapshotFilePath() {
  const std::wstring folder = GetAppDataFolderSubPath(L"monitor", true);
  if (folder.empty()) {
    return std::wstring();
  }
  return folder + L"\\monitor_layout.bin";
}

std::wstring FormatDisplayConfigError(LONG code) {
  return L"SetDisplayConfig failed (0x" + StrFormatW(L"%08X", (unsigned)code) + L")";
}

bool ApplySnapshotRaw(const std::vector<DISPLAYCONFIG_PATH_INFO> &paths,
                      const std::vector<DISPLAYCONFIG_MODE_INFO> &modes, DWORD flags, LONG &result) {
  // SetDisplayConfig takes non-const pointers but never writes through them.
  auto *pathPtr = const_cast<DISPLAYCONFIG_PATH_INFO *>(paths.empty() ? nullptr : paths.data());
  auto *modePtr = const_cast<DISPLAYCONFIG_MODE_INFO *>(modes.empty() ? nullptr : modes.data());

  result = ::SetDisplayConfig((UINT32)paths.size(), pathPtr, (UINT32)modes.size(), modePtr, flags);
  return result == ERROR_SUCCESS;
}

}  // namespace

std::wstring ZwGdiNameFromPath(const DISPLAYCONFIG_PATH_INFO &path) {
  // The GDI name is not part of DISPLAYCONFIG_PATH_SOURCE_INFO on current SDKs.
  DISPLAYCONFIG_SOURCE_DEVICE_NAME name = {};
  name.header.type                      = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
  name.header.size                      = sizeof(name);
  name.header.adapterId                 = path.sourceInfo.adapterId;
  name.header.id                        = path.sourceInfo.id;

  if (::DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS) {
    return name.viewGdiDeviceName;
  }
  return std::wstring();
}

bool ZwCaptureDisplaySnapshot(ZwDisplaySnapshot &snapshot, std::wstring &error) {
  UINT32 pathCount = 0;
  UINT32 modeCount = 0;

  LONG result = ::GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
  if (result != ERROR_SUCCESS) {
    error = L"GetDisplayConfigBufferSizes failed (0x" + StrFormatW(L"%08X", (unsigned)result) + L")";
    return false;
  }

  snapshot.paths.assign(pathCount, DISPLAYCONFIG_PATH_INFO());
  snapshot.modes.assign(modeCount, DISPLAYCONFIG_MODE_INFO());

  result = ::QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, snapshot.paths.data(), &modeCount,
                                snapshot.modes.data(), nullptr);
  if (result != ERROR_SUCCESS) {
    error = L"QueryDisplayConfig failed (0x" + StrFormatW(L"%08X", (unsigned)result) + L")";
    snapshot.paths.clear();
    snapshot.modes.clear();
    return false;
  }

  snapshot.paths.resize(pathCount);
  snapshot.modes.resize(modeCount);
  error.clear();
  return true;
}

std::set<std::wstring> ZwActiveGdiNames(const ZwDisplaySnapshot &snapshot) {
  std::set<std::wstring> names;
  for (const DISPLAYCONFIG_PATH_INFO &path : snapshot.paths) {
    const std::wstring name = ZwGdiNameFromPath(path);
    if (!name.empty()) {
      names.insert(name);
    }
  }
  return names;
}

bool ZwApplyDisplaySnapshot(const ZwDisplaySnapshot &snapshot, std::wstring &error) {
  if (snapshot.empty()) {
    error = L"empty display snapshot";
    return false;
  }

  const DWORD baseFlags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG;
  LONG        result    = ERROR_SUCCESS;

  if (ApplySnapshotRaw(snapshot.paths, snapshot.modes, baseFlags | SDC_ALLOW_CHANGES, result)) {
    error.clear();
    return true;
  }

  error = FormatDisplayConfigError(result);
  return false;
}

bool ZwApplyDisplaySnapshotKeeping(const ZwDisplaySnapshot &snapshot,
                                   const std::set<std::wstring> &keepGdiNames, std::wstring &error) {
  std::vector<DISPLAYCONFIG_PATH_INFO> keptPaths;
  std::vector<DISPLAYCONFIG_MODE_INFO> keptModes;
  keptPaths.reserve(snapshot.paths.size());
  keptModes.reserve(snapshot.modes.size());

  for (const DISPLAYCONFIG_PATH_INFO &path : snapshot.paths) {
    if (keepGdiNames.find(ZwGdiNameFromPath(path)) == keepGdiNames.end()) {
      continue;
    }

    DISPLAYCONFIG_PATH_INFO copy = path;

    bool copied = true;
    auto copyMode = [&snapshot, &keptModes, &copied](UINT32 &index) {
      if (index == DISPLAYCONFIG_PATH_MODE_IDX_INVALID) {
        return;
      }
      if (index >= snapshot.modes.size()) {
        copied = false;
        return;
      }
      const UINT32 newIndex = (UINT32)keptModes.size();
      keptModes.push_back(snapshot.modes[index]);
      index = newIndex;
    };

    copyMode(copy.sourceInfo.modeInfoIdx);
    copyMode(copy.targetInfo.modeInfoIdx);
    if (!copied) {
      error = L"display snapshot has out of range mode indices";
      return false;
    }

    keptPaths.push_back(copy);
  }

  if (keptPaths.empty()) {
    error = L"refusing to apply a configuration with no active display";
    return false;
  }

  const DWORD baseFlags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG;
  LONG        result    = ERROR_SUCCESS;

  if (ApplySnapshotRaw(keptPaths, keptModes, baseFlags | SDC_ALLOW_CHANGES, result)) {
    error.clear();
    return true;
  }

  error = FormatDisplayConfigError(result);
  return false;
}

bool ZwExtendAllDisplays(std::wstring &error) {
  const LONG result = ::SetDisplayConfig(0, nullptr, 0, nullptr, SDC_TOPOLOGY_EXTEND | SDC_APPLY);
  if (result == ERROR_SUCCESS) {
    error.clear();
    return true;
  }

  error = L"SetDisplayConfig(SDC_TOPOLOGY_EXTEND) failed (0x" + StrFormatW(L"%08X", (unsigned)result) +
          L")";
  return false;
}

bool ZwSaveDisplaySnapshot(const ZwDisplaySnapshot &snapshot, std::wstring &error) {
  const std::wstring filePath = GetSnapshotFilePath();
  if (filePath.empty()) {
    error = L"application data folder is unavailable";
    return false;
  }

  HANDLE file = ::CreateFileW(filePath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = L"cannot create " + filePath;
    return false;
  }

  ZwDisplaySnapshotHeader header = {};
  std::memcpy(header.magic, kSnapshotMagic, sizeof(kSnapshotMagic));
  header.version   = kSnapshotVersion;
  header.pathCount = (uint32_t)snapshot.paths.size();
  header.modeCount = (uint32_t)snapshot.modes.size();
  header.pathSize  = (uint32_t)sizeof(DISPLAYCONFIG_PATH_INFO);
  header.modeSize  = (uint32_t)sizeof(DISPLAYCONFIG_MODE_INFO);

  DWORD written = 0;
  bool  ok      = ::WriteFile(file, &header, (DWORD)sizeof(header), &written, nullptr) &&
             written == sizeof(header);

  if (ok && header.pathCount > 0) {
    const DWORD bytes = (DWORD)(sizeof(DISPLAYCONFIG_PATH_INFO) * header.pathCount);
    ok = ::WriteFile(file, snapshot.paths.data(), bytes, &written, nullptr) && written == bytes;
  }
  if (ok && header.modeCount > 0) {
    const DWORD bytes = (DWORD)(sizeof(DISPLAYCONFIG_MODE_INFO) * header.modeCount);
    ok = ::WriteFile(file, snapshot.modes.data(), bytes, &written, nullptr) && written == bytes;
  }

  ::CloseHandle(file);

  if (!ok) {
    ::DeleteFileW(filePath.c_str());
    error = L"cannot write " + filePath;
    return false;
  }

  error.clear();
  return true;
}

bool ZwLoadDisplaySnapshot(ZwDisplaySnapshot &snapshot, std::wstring &error) {
  const std::wstring filePath = GetSnapshotFilePath();
  if (filePath.empty()) {
    error = L"application data folder is unavailable";
    return false;
  }

  HANDLE file =
      ::CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = L"no saved display layout";
    return false;
  }

  ZwDisplaySnapshotHeader header = {};
  DWORD                   read   = 0;
  bool                    ok =
      ::ReadFile(file, &header, (DWORD)sizeof(header), &read, nullptr) && read == sizeof(header) &&
      std::memcmp(header.magic, kSnapshotMagic, sizeof(kSnapshotMagic)) == 0 &&
      header.version == kSnapshotVersion && header.pathSize == sizeof(DISPLAYCONFIG_PATH_INFO) &&
      header.modeSize == sizeof(DISPLAYCONFIG_MODE_INFO);

  if (!ok) {
    ::CloseHandle(file);
    error = L"saved display layout is incompatible or corrupt";
    return false;
  }

  snapshot.paths.assign(header.pathCount, DISPLAYCONFIG_PATH_INFO());
  snapshot.modes.assign(header.modeCount, DISPLAYCONFIG_MODE_INFO());

  if (header.pathCount > 0) {
    const DWORD bytes = (DWORD)(sizeof(DISPLAYCONFIG_PATH_INFO) * header.pathCount);
    ok = ::ReadFile(file, snapshot.paths.data(), bytes, &read, nullptr) && read == bytes;
  }
  if (ok && header.modeCount > 0) {
    const DWORD bytes = (DWORD)(sizeof(DISPLAYCONFIG_MODE_INFO) * header.modeCount);
    ok = ::ReadFile(file, snapshot.modes.data(), bytes, &read, nullptr) && read == bytes;
  }

  ::CloseHandle(file);

  if (!ok) {
    snapshot.paths.clear();
    snapshot.modes.clear();
    error = L"saved display layout is truncated";
    return false;
  }

  error.clear();
  return true;
}

void ZwDeleteSavedDisplaySnapshot() {
  const std::wstring filePath = GetSnapshotFilePath();
  if (!filePath.empty()) {
    ::DeleteFileW(filePath.c_str());
  }
}
