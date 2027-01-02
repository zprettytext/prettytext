#include "stdafx.h"
#include "ZwMonitorPower.h"

#include "ZwDisplayConfig.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <vector>

#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

#pragma comment(lib, "dxva2.lib")

namespace {

const int kDdcRetryCount   = 3;
const int kDdcRetryDelayMs = 60;

// A panel that was switched off may drop the first VCP writes while it wakes
// up, so the wake write is retried for longer than a regular one.
const int kWakeAttempts   = 6;
const int kWakeIntervalMs = 200;

const unsigned char kVcpBrightness       = 0x10;
const unsigned char kVcpDisplayPowerMode = 0xD6;  // MCCS "Display Power Mode"

const unsigned long kPowerModeOn       = 0x01;
const unsigned long kPowerModeStandby  = 0x02;
const unsigned long kPowerModeSuspend  = 0x03;
const unsigned long kPowerModeOffHard  = 0x04;
const unsigned long kPowerModeOffSoft  = 0x05;

// The graphics error codes are HRESULT shaped, so normalise them to DWORD.
constexpr DWORD kGfxI2cNotSupported = (DWORD)ERROR_GRAPHICS_I2C_NOT_SUPPORTED;
constexpr DWORD kGfxI2cDeviceMissing = (DWORD)ERROR_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
constexpr DWORD kGfxI2cTxError = (DWORD)ERROR_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA;
constexpr DWORD kGfxI2cRxError = (DWORD)ERROR_GRAPHICS_I2C_ERROR_RECEIVING_DATA;
constexpr DWORD kGfxVcpNotSupported = (DWORD)ERROR_GRAPHICS_DDCCI_VCP_NOT_SUPPORTED;
constexpr DWORD kGfxInvalidPhysicalMonitorHandle =
    (DWORD)ERROR_GRAPHICS_INVALID_PHYSICAL_MONITOR_HANDLE;
constexpr DWORD kGfxMonitorNoLongerExists = (DWORD)ERROR_GRAPHICS_MONITOR_NO_LONGER_EXISTS;

struct ZwMonitorEntry {
  HMONITOR                      hmonitor;
  std::wstring                  gdiDevice;
  std::wstring                  adapterName;
  std::wstring                  monitorName;
  RECT                          rect;
  bool                          primary;
  std::vector<PHYSICAL_MONITOR> physical;  // owned, released by ZwMonitorSession
};

struct ZwDdcCapabilities {
  bool                               valid;
  DWORD                              win32Error;
  std::string                        raw;
  std::map<std::string, std::string> fields;
  std::set<unsigned char>            vcpCodes;
  std::map<unsigned char, std::set<unsigned long>> vcpValues;
  std::set<unsigned char>            powerLossCodes;

  bool Supports(unsigned char code) const { return vcpCodes.count(code) != 0; }

  bool CausesPowerLoss(unsigned char code) const { return powerLossCodes.count(code) != 0; }

  const std::set<unsigned long> *ValuesFor(unsigned char code) const {
    auto it = vcpValues.find(code);
    return it == vcpValues.end() ? nullptr : &it->second;
  }
};

// Internal outcome. Mirrors the public ZwMonitorPowerResult but also reports
// which mechanism was used, so batch operations know when to stop.
struct ZwPowerOutcome {
  bool         success;
  bool         usedDisplayConfig;
  std::wstring message;
};

ZwPowerOutcome ZwMakeOutcome(bool success, const std::wstring &message,
                             bool usedDisplayConfig = false) {
  ZwPowerOutcome outcome = {};
  outcome.success          = success;
  outcome.usedDisplayConfig = usedDisplayConfig;
  outcome.message          = message;
  return outcome;
}

std::wstring ZwDisplayNameOf(const ZwMonitorEntry &entry) {
  if (!entry.monitorName.empty()) {
    return entry.monitorName;
  }
  if (!entry.gdiDevice.empty()) {
    return entry.gdiDevice;
  }
  return L"<unknown monitor>";
}

std::wstring ZwPowerModeName(unsigned long value) {
  switch (value) {
    case kPowerModeOn:
      return L"On";
    case kPowerModeStandby:
      return L"Standby";
    case kPowerModeSuspend:
      return L"Suspend";
    case kPowerModeOffHard:
      return L"Off (hard)";
    case kPowerModeOffSoft:
      return L"Off (soft)";
    default:
      return L"unknown";
  }
}

std::wstring ZwDdcErrorText(DWORD error) {
  switch (error) {
    case kGfxI2cNotSupported:
      return L"DDC/CI is not supported on this output (no I2C bus)";
    case kGfxI2cDeviceMissing:
      return L"DDC/CI device does not exist on this output";
    case kGfxI2cTxError:
      return L"DDC/CI transmit error (monitor did not ACK, or DDC/CI is disabled in the OSD)";
    case kGfxI2cRxError:
      return L"DDC/CI receive error (monitor did not reply)";
    case kGfxVcpNotSupported:
      return L"the monitor reports this VCP code as unsupported";
    case kGfxInvalidPhysicalMonitorHandle:
      return L"invalid physical monitor handle (the monitor may have been powered off)";
    case kGfxMonitorNoLongerExists:
      return L"the monitor is no longer attached";
    case ERROR_INVALID_HANDLE:
      return L"no physical monitor handle";
    default:
      return L"system error 0x" + StrFormatW(L"%08X", (unsigned)error);
  }
}

bool ZwIsTransientDdcError(DWORD error) {
  switch (error) {
    case ERROR_SUCCESS:
    case kGfxI2cTxError:
    case kGfxI2cRxError:
    case kGfxI2cNotSupported:
    case kGfxI2cDeviceMissing:
    case ERROR_TIMEOUT:
    case ERROR_BUSY:
    case ERROR_NOT_READY:
      return true;
    default:
      return false;
  }
}

bool ZwDdcReadVcp(HANDLE monitor, unsigned char code, DWORD &current, DWORD &maximum, DWORD *error) {
  if (monitor == nullptr) {
    if (error != nullptr) {
      *error = ERROR_INVALID_HANDLE;
    }
    return false;
  }

  for (int attempt = 0; attempt < kDdcRetryCount; ++attempt) {
    MC_VCP_CODE_TYPE type     = MC_MOMENTARY;
    DWORD            value    = 0;
    DWORD            maxValue = 0;

    ::SetLastError(ERROR_SUCCESS);
    if (::GetVCPFeatureAndVCPFeatureReply(monitor, code, &type, &value, &maxValue)) {
      current = value;
      maximum = maxValue;
      if (error != nullptr) {
        *error = ERROR_SUCCESS;
      }
      return true;
    }

    const DWORD lastError = ::GetLastError() == ERROR_SUCCESS ? ERROR_GEN_FAILURE : ::GetLastError();
    if (error != nullptr) {
      *error = lastError;
    }
    if (!ZwIsTransientDdcError(lastError)) {
      break;
    }
    ::Sleep(kDdcRetryDelayMs);
  }

  return false;
}

bool ZwDdcWriteVcp(HANDLE monitor, unsigned char code, DWORD value, DWORD *error) {
  if (monitor == nullptr) {
    if (error != nullptr) {
      *error = ERROR_INVALID_HANDLE;
    }
    return false;
  }

  for (int attempt = 0; attempt < kDdcRetryCount; ++attempt) {
    ::SetLastError(ERROR_SUCCESS);
    if (::SetVCPFeature(monitor, code, value)) {
      if (error != nullptr) {
        *error = ERROR_SUCCESS;
      }
      return true;
    }

    const DWORD lastError = ::GetLastError() == ERROR_SUCCESS ? ERROR_GEN_FAILURE : ::GetLastError();
    if (error != nullptr) {
      *error = lastError;
    }
    if (!ZwIsTransientDdcError(lastError)) {
      break;
    }
    ::Sleep(kDdcRetryDelayMs);
  }

  return false;
}

// --- DDC/CI capabilities parsing -------------------------------------------

bool ZwIsIdentChar(char c) {
  return std::isalnum((unsigned char)c) != 0 || c == '_';
}

// Finds `key(` at a token boundary and returns the text up to the matching ')'.
bool ZwFindCapabilityGroup(const std::string &raw, const std::string &key, size_t &contentBegin,
                           size_t &contentEnd) {
  size_t searchFrom = 0;
  while (true) {
    const size_t pos = raw.find(key + "(", searchFrom);
    if (pos == std::string::npos) {
      return false;
    }

    // Reject matches inside a longer identifier, e.g. "vcp_pwr(" for key "vcp".
    if (pos > 0 && ZwIsIdentChar(raw[pos - 1])) {
      searchFrom = pos + 1;
      continue;
    }

    contentBegin = pos + key.size() + 1;
    int    depth = 1;
    size_t i     = contentBegin;
    for (; i < raw.size(); ++i) {
      if (raw[i] == '(') {
        ++depth;
      } else if (raw[i] == ')') {
        if (--depth == 0) {
          break;
        }
      }
    }
    if (depth != 0) {
      return false;
    }

    contentEnd = i;
    return true;
  }
}

// "10 12 14 16 18 1A D6" -> {0x10, 0x12, ...}
// "14(01 05 0B) D6(01 04 05)" also fills `values` from the sub-parameters, so
// the sub-parameters are never mistaken for VCP codes.
void ZwParseVcpList(const std::string &content, std::set<unsigned char> &codes,
                    std::map<unsigned char, std::set<unsigned long>> *values) {
  size_t i = 0;
  while (i < content.size()) {
    while (i < content.size() && std::isxdigit((unsigned char)content[i]) == 0) {
      ++i;
    }

    const size_t begin = i;
    while (i < content.size() && std::isxdigit((unsigned char)content[i]) != 0) {
      ++i;
    }
    if (i == begin) {
      continue;
    }

    const std::string   token = content.substr(begin, i - begin);
    char               *end   = nullptr;
    const unsigned long value = std::strtoul(token.c_str(), &end, 16);
    if (end == token.c_str() || value > 0xFF) {
      continue;
    }

    const unsigned char code = (unsigned char)value;
    codes.insert(code);

    while (i < content.size() && std::isspace((unsigned char)content[i]) != 0) {
      ++i;
    }
    if (i >= content.size() || content[i] != '(') {
      continue;
    }

    const size_t groupBegin = ++i;
    int          depth      = 1;
    for (; i < content.size(); ++i) {
      if (content[i] == '(') {
        ++depth;
      } else if (content[i] == ')') {
        if (--depth == 0) {
          break;
        }
      }
    }

    if (values == nullptr) {
      continue;
    }

    std::set<unsigned long> &slot = (*values)[code];
    std::istringstream       stream(content.substr(groupBegin, i - groupBegin));
    std::string              valueToken;
    while (stream >> valueToken) {
      char               *valueEnd = nullptr;
      const unsigned long parsed   = std::strtoul(valueToken.c_str(), &valueEnd, 16);
      if (valueEnd != valueToken.c_str()) {
        slot.insert(parsed);
      }
    }
  }
}

std::string ZwTrimField(std::string value) {
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
    value.erase(value.begin());
  }
  while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
    value.pop_back();
  }
  return value;
}

ZwDdcCapabilities ZwQueryCapabilities(HANDLE monitor) {
  ZwDdcCapabilities caps = {};
  if (monitor == nullptr) {
    caps.win32Error = kGfxI2cNotSupported;
    return caps;
  }

  DWORD length = 0;
  BOOL  ok     = FALSE;
  for (int attempt = 0; attempt < kDdcRetryCount; ++attempt) {
    ::SetLastError(ERROR_SUCCESS);
    ok = ::GetCapabilitiesStringLength(monitor, &length);
    if (ok && length > 0) {
      break;
    }
    caps.win32Error = ::GetLastError();
    ::Sleep(kDdcRetryDelayMs);
  }
  if (!ok || length == 0) {
    if (caps.win32Error == ERROR_SUCCESS) {
      caps.win32Error = ERROR_GEN_FAILURE;
    }
    return caps;
  }

  std::string buffer(length, '\0');
  for (int attempt = 0; attempt < kDdcRetryCount; ++attempt) {
    ::SetLastError(ERROR_SUCCESS);
    if (::CapabilitiesRequestAndCapabilitiesReply(monitor, &buffer[0], length)) {
      break;
    }
    caps.win32Error = ::GetLastError();
    ::Sleep(kDdcRetryDelayMs);
  }

  buffer.resize(::strnlen_s(buffer.c_str(), buffer.size()));
  if (buffer.empty()) {
    return caps;
  }

  caps.raw        = buffer;
  caps.valid      = true;
  caps.win32Error = ERROR_SUCCESS;

  static const char *kScalarFields[] = {"prot",  "type",     "model", "mfg",
                                        "serial", "mccs_ver", "cmds",  "asset_eep"};
  for (const char *field : kScalarFields) {
    size_t begin = 0;
    size_t end   = 0;
    if (ZwFindCapabilityGroup(buffer, field, begin, end)) {
      const std::string value = buffer.substr(begin, end - begin);
      if (value.find('(') == std::string::npos) {
        caps.fields[field] = ZwTrimField(value);
      }
    }
  }

  size_t groupBegin = 0;
  size_t groupEnd   = 0;
  if (ZwFindCapabilityGroup(buffer, "vcp", groupBegin, groupEnd)) {
    ZwParseVcpList(buffer.substr(groupBegin, groupEnd - groupBegin), caps.vcpCodes, &caps.vcpValues);
  }
  if (ZwFindCapabilityGroup(buffer, "vcp_pwr", groupBegin, groupEnd)) {
    ZwParseVcpList(buffer.substr(groupBegin, groupEnd - groupBegin), caps.powerLossCodes, nullptr);
  }

  return caps;
}

// --- monitor session --------------------------------------------------------

class ZwMonitorSession
{
public:
  ZwMonitorSession() {}
  ~ZwMonitorSession() { Release(); }

  ZWNO_COPYABLE(ZwMonitorSession)

  bool Open() {
    Release();
    ::EnumDisplayMonitors(nullptr, nullptr, &ZwMonitorSession::EnumProc, (LPARAM)&entries_);
    return !entries_.empty();
  }

  size_t Count() const { return entries_.size(); }

  const ZwMonitorEntry *At(size_t index) const {
    return index < entries_.size() ? &entries_[index] : nullptr;
  }

  bool EnsureCapabilities(size_t index) {
    auto cached = capsCache_.find(index);
    if (cached != capsCache_.end()) {
      return cached->second.valid;
    }

    ZwDdcCapabilities     caps  = {};
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr) {
      caps.win32Error = ERROR_INVALID_HANDLE;
    } else {
      // Some outputs report a physical monitor whose handle is NULL: there is
      // no DDC/CI endpoint behind them.
      HANDLE handle = nullptr;
      for (const PHYSICAL_MONITOR &physical : entry->physical) {
        if (physical.hPhysicalMonitor != nullptr) {
          handle = physical.hPhysicalMonitor;
          break;
        }
      }
      caps = ZwQueryCapabilities(handle);
    }

    capsCache_[index] = caps;
    return caps.valid;
  }

  const ZwDdcCapabilities &Capabilities(size_t index) {
    EnsureCapabilities(index);
    return capsCache_[index];
  }

  bool CanControlPower(size_t index) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr || entry->physical.empty() || !EnsureCapabilities(index)) {
      return false;
    }

    const ZwDdcCapabilities &caps = capsCache_[index];
    return caps.Supports(kVcpDisplayPowerMode) && !caps.CausesPowerLoss(kVcpDisplayPowerMode);
  }

  bool ReadVcp(size_t index, unsigned char code, DWORD &current, DWORD &maximum, DWORD *error) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr || entry->physical.empty()) {
      if (error != nullptr) {
        *error = ERROR_INVALID_HANDLE;
      }
      return false;
    }

    DWORD lastError = kGfxI2cNotSupported;
    for (const PHYSICAL_MONITOR &physical : entry->physical) {
      if (physical.hPhysicalMonitor == nullptr) {
        continue;
      }
      if (ZwDdcReadVcp(physical.hPhysicalMonitor, code, current, maximum, &lastError)) {
        if (error != nullptr) {
          *error = ERROR_SUCCESS;
        }
        return true;
      }
    }

    if (error != nullptr) {
      *error = lastError;
    }
    return false;
  }

  bool WriteVcp(size_t index, unsigned char code, DWORD value, DWORD *error) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr || entry->physical.empty()) {
      if (error != nullptr) {
        *error = ERROR_INVALID_HANDLE;
      }
      return false;
    }

    bool  anyOk     = false;
    DWORD lastError = kGfxI2cNotSupported;
    for (const PHYSICAL_MONITOR &physical : entry->physical) {
      if (physical.hPhysicalMonitor == nullptr) {
        continue;
      }
      if (ZwDdcWriteVcp(physical.hPhysicalMonitor, code, value, &lastError)) {
        anyOk = true;
      }
    }

    if (error != nullptr) {
      *error = anyOk ? ERROR_SUCCESS : lastError;
    }
    return anyOk;
  }

  // Picks a VCP 0xD6 value the monitor advertises, e.g. from `D6(01 04 05)`.
  unsigned long ChoosePowerMode(size_t index, bool turnOff, ZwMonitorPowerOffMode offMode) {
    const std::set<unsigned long> *values = nullptr;
    if (EnsureCapabilities(index)) {
      values = capsCache_[index].ValuesFor(kVcpDisplayPowerMode);
    }

    const bool preferHard = (offMode == ZwMonitorPowerOffMode_Hard);

    if (values != nullptr && !values->empty()) {
      if (!turnOff) {
        return values->count(kPowerModeOn) != 0 ? kPowerModeOn : *values->begin();
      }

      // Soft off keeps the scaler and the DDC/CI endpoint alive in the common
      // case, so the display can be woken again from software; hard off really
      // powers the panel down and usually takes the DDC/CI link with it.
      static const unsigned long kSoftFirst[] = {kPowerModeOffSoft, kPowerModeStandby,
                                                 kPowerModeSuspend, kPowerModeOffHard};
      static const unsigned long kHardFirst[] = {kPowerModeOffHard, kPowerModeOffSoft,
                                                 kPowerModeSuspend, kPowerModeStandby};
      const unsigned long *preferred = preferHard ? kHardFirst : kSoftFirst;
      for (int i = 0; i < 4; ++i) {
        if (values->count(preferred[i]) != 0) {
          return preferred[i];
        }
      }
      return *values->begin();
    }

    // The monitor does not enumerate the values; fall back to the preferred
    // MCCS power-off value.
    return turnOff ? (preferHard ? kPowerModeOffHard : kPowerModeOffSoft) : kPowerModeOn;
  }

  ZwPowerOutcome ApplyPowerMode(size_t index, unsigned long mode) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr) {
      return ZwMakeOutcome(false, L"invalid monitor index");
    }

    DWORD error = ERROR_SUCCESS;
    if (!WriteVcp(index, kVcpDisplayPowerMode, mode, &error)) {
      return ZwMakeOutcome(
          false, ZwDisplayNameOf(*entry) + L": VCP 0xD6 write failed: " + ZwDdcErrorText(error));
    }

    // A monitor that cut its own DDC/CI link does not answer the readback, so a
    // missing reply is not treated as a failure.
    DWORD current = 0;
    DWORD maximum = 0;
    if (ReadVcp(index, kVcpDisplayPowerMode, current, maximum, nullptr) && current != mode) {
      return ZwMakeOutcome(false, ZwDisplayNameOf(*entry) + L": VCP 0xD6 readback is 0x" +
                                    StrFormatW(L"%02X", (unsigned)current));
    }

    return ZwMakeOutcome(true, ZwDisplayNameOf(*entry) + L": VCP 0xD6 = 0x" +
                                   StrFormatW(L"%02X", (unsigned)mode) + L" (" +
                                   ZwPowerModeName(mode) + L")");
  }

  ZwPowerOutcome ApplyBrightness(size_t index, unsigned int percent) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr) {
      return ZwMakeOutcome(false, L"invalid monitor index");
    }

    if (percent > 100) {
      percent = 100;
    }

    DWORD error   = ERROR_SUCCESS;
    DWORD current = 0;
    DWORD maximum = 0;
    if (!ReadVcp(index, kVcpBrightness, current, maximum, &error)) {
      return ZwMakeOutcome(false, ZwDisplayNameOf(*entry) +
                                    L": brightness read failed: " + ZwDdcErrorText(error));
    }

    const DWORD scale  = maximum == 0 ? 100 : maximum;
    const DWORD target = (scale * percent) / 100;

    if (!WriteVcp(index, kVcpBrightness, target, &error)) {
      return ZwMakeOutcome(false, ZwDisplayNameOf(*entry) +
                                    L": brightness write failed: " + ZwDdcErrorText(error));
    }

    DWORD verify = 0;
    DWORD unused = 0;
    if (ReadVcp(index, kVcpBrightness, verify, unused, nullptr) && verify != target) {
      return ZwMakeOutcome(false, ZwDisplayNameOf(*entry) + L": brightness readback is " +
                                    StrFormatW(L"%u", (unsigned)verify));
    }

    return ZwMakeOutcome(true, ZwDisplayNameOf(*entry) + L": brightness " +
                                   StrFormatW(L"%u", percent) + L"% (" +
                                   StrFormatW(L"%u", (unsigned)target) + L"/" +
                                   StrFormatW(L"%u", (unsigned)maximum) + L")");
  }

  ZwPowerOutcome Detach(const std::set<std::wstring> &keepGdiNames,
                        const std::wstring           &description) {
    ZwDisplaySnapshot snapshot = {};
    std::wstring      error;

    if (!ZwCaptureDisplaySnapshot(snapshot, error)) {
      return ZwMakeOutcome(false, error);
    }

    if (snapshot.paths.size() <= keepGdiNames.size()) {
      return ZwMakeOutcome(false, L"refusing to detach: nothing would remain active");
    }

    // Remember the layout before touching it so it can be restored later.
    ZwSaveDisplaySnapshot(snapshot, error);

    if (!ZwApplyDisplaySnapshotKeeping(snapshot, keepGdiNames, error)) {
      return ZwMakeOutcome(false, error);
    }

    return ZwMakeOutcome(true,
                         description + L" (" + StrFormatW(L"%u", (unsigned)keepGdiNames.size()) +
                             L" of " + StrFormatW(L"%u", (unsigned)snapshot.paths.size()) +
                             L" display paths kept)",
                         true);
  }

  ZwPowerOutcome DetachMonitor(size_t index, const std::wstring &description) {
    ZwDisplaySnapshot snapshot = {};
    std::wstring      error;
    if (!ZwCaptureDisplaySnapshot(snapshot, error)) {
      return ZwMakeOutcome(false, error);
    }

    std::set<std::wstring> keep  = ZwActiveGdiNames(snapshot);
    const ZwMonitorEntry  *entry = At(index);
    if (entry != nullptr) {
      keep.erase(entry->gdiDevice);
    }
    if (keep.empty()) {
      return ZwMakeOutcome(false, L"cannot detach the only active display");
    }

    return Detach(keep, description);
  }

  ZwPowerOutcome TurnOff(size_t index, ZwMonitorPowerMethod method,
                         ZwMonitorPowerOffMode offMode) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr) {
      return ZwMakeOutcome(false, L"invalid monitor index");
    }

    const std::wstring name = ZwDisplayNameOf(*entry);

    if (method == ZwMonitorPowerMethod_DdcCi) {
      if (!CanControlPower(index)) {
        return ZwMakeOutcome(false, name + L" does not advertise usable VCP 0xD6");
      }
      return ApplyPowerMode(index, ChoosePowerMode(index, true, offMode));
    }

    if (method == ZwMonitorPowerMethod_Brightness) {
      if (!Capabilities(index).Supports(kVcpBrightness)) {
        return ZwMakeOutcome(false, name + L" does not support VCP 0x10 (brightness)");
      }
      return ApplyBrightness(index, 0);
    }

    if (method == ZwMonitorPowerMethod_DisplayConfig) {
      return DetachMonitor(index, name + L" detached");
    }

    // Auto: the non disruptive DDC/CI route first, DisplayConfig as fallback.
    if (CanControlPower(index)) {
      ZwPowerOutcome ddc = ApplyPowerMode(index, ChoosePowerMode(index, true, offMode));
      if (ddc.success) {
        return ddc;
      }
    }

    return DetachMonitor(index, name + L" detached");
  }

  // Writes VCP 0xD6 "On" and waits for the panel to acknowledge it. A monitor
  // that was switched off may ignore the first writes while it wakes up, and it
  // may stop answering the capabilities query altogether, so this bypasses
  // CanControlPower() and retries longer than a regular VCP write.
  ZwPowerOutcome WakeDisplay(size_t index) {
    const ZwMonitorEntry *entry = At(index);
    if (entry == nullptr) {
      return ZwMakeOutcome(false, L"invalid monitor index");
    }

    const std::wstring name         = ZwDisplayNameOf(*entry);
    bool               answeredOff  = false;
    DWORD              error        = ERROR_SUCCESS;

    for (int attempt = 0; attempt < kWakeAttempts; ++attempt) {
      if (attempt != 0) {
        ::Sleep(kWakeIntervalMs);
      }

      if (!WriteVcp(index, kVcpDisplayPowerMode, kPowerModeOn, &error)) {
        continue;
      }

      DWORD current = 0;
      DWORD maximum = 0;
      if (!ReadVcp(index, kVcpDisplayPowerMode, current, maximum, nullptr) ||
          current == kPowerModeOn) {
        // A missing reply means the panel is still waking, the write was taken.
        return ZwMakeOutcome(true, name + L": VCP 0xD6 = 0x01 (On)");
      }
      answeredOff = true;
    }

    const std::wstring detail = answeredOff
        ? name + L": VCP 0xD6 still reads a powered-off value"
        : name + L": VCP 0xD6 wake failed: " + ZwDdcErrorText(error);
    return ZwMakeOutcome(false, detail);
  }

  ZwPowerOutcome TurnOn(size_t index, ZwMonitorPowerMethod method) {
    if (method == ZwMonitorPowerMethod_DisplayConfig) {
      return EnableAll();
    }

    if (index < entries_.size()) {
      // The DDC/CI wake must not be gated on the capabilities query: a display
      // that was switched off often stops answering it until it is awake.
      if (method == ZwMonitorPowerMethod_DdcCi) {
        const ZwPowerOutcome ddc = WakeDisplay(index);
        if (ddc.success) {
          return ddc;
        }

        // The panel ignored the VCP write, so it probably cut its DDC/CI link.
        // Re-applying the topology re-programs the output and still wakes most
        // displays in that state.
        const ZwPowerOutcome topology = EnableAll();
        if (topology.success) {
          return ZwMakeOutcome(true, ddc.message + L"; " + topology.message, true);
        }
        return ddc;
      }

      if (CanControlPower(index)) {
        ZwPowerOutcome ddc =
            ApplyPowerMode(index, ChoosePowerMode(index, false, ZwMonitorPowerOffMode_Soft));
        if (ddc.success) {
          return ddc;
        }
      }
    }

    // The display may have been detached, or it has no DDC/CI power control.
    return EnableAll();
  }

  ZwPowerOutcome EnableAll() {
    ZwDisplaySnapshot snapshot = {};
    std::wstring      error;
    if (ZwLoadDisplaySnapshot(snapshot, error) && ZwApplyDisplaySnapshot(snapshot, error)) {
      ZwDeleteSavedDisplaySnapshot();
      return ZwMakeOutcome(true, L"restored the saved display layout", true);
    }

    if (ZwExtendAllDisplays(error)) {
      return ZwMakeOutcome(true, L"extended the desktop to every attached display", true);
    }

    return ZwMakeOutcome(false, error);
  }

  std::vector<size_t> SecondaryIndexes() const {
    std::vector<size_t> result;
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (!entries_[i].primary) {
        result.push_back(i);
      }
    }
    return result;
  }

private:
  static BOOL CALLBACK EnumProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM data) {
    auto *out = reinterpret_cast<std::vector<ZwMonitorEntry> *>(data);

    MONITORINFOEXW info = {};
    info.cbSize         = sizeof(info);
    if (!::GetMonitorInfoW(hMonitor, &info)) {
      return TRUE;
    }

    ZwMonitorEntry entry = {};
    entry.hmonitor       = hMonitor;
    entry.gdiDevice      = info.szDevice;
    entry.rect           = info.rcMonitor;
    entry.primary        = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;

    DISPLAY_DEVICEW adapter = {};
    adapter.cb              = sizeof(adapter);
    if (::EnumDisplayDevicesW(info.szDevice, 0, &adapter, 0)) {
      entry.adapterName = adapter.DeviceString;

      DISPLAY_DEVICEW target = {};
      target.cb              = sizeof(target);
      if (::EnumDisplayDevicesW(info.szDevice, 0, &target, EDD_GET_DEVICE_INTERFACE_NAME) &&
          target.DeviceString[0] != L'\0') {
        entry.monitorName = target.DeviceString;
      }
    }

    DWORD count = 0;
    if (::GetNumberOfPhysicalMonitorsFromHMONITOR(hMonitor, &count) && count > 0) {
      entry.physical.resize(count);
      if (!::GetPhysicalMonitorsFromHMONITOR(hMonitor, count, entry.physical.data())) {
        entry.physical.clear();
      }
    }

    out->push_back(entry);
    return TRUE;
  }

  void Release() {
    for (ZwMonitorEntry &entry : entries_) {
      if (!entry.physical.empty()) {
        ::DestroyPhysicalMonitors((DWORD)entry.physical.size(), entry.physical.data());
        entry.physical.clear();
      }
    }
    entries_.clear();
    capsCache_.clear();
  }

  std::vector<ZwMonitorEntry>         entries_;
  std::map<size_t, ZwDdcCapabilities> capsCache_;
};

ZwMonitorPowerResult ZwToResult(const ZwPowerOutcome &outcome) {
  ZwMonitorPowerResult result = {};
  result.success              = outcome.success;
  result.message              = outcome.message;
  return result;
}

}  // namespace

bool ZwMonitorPower::GetMonitors(std::vector<ZwMonitorInfo> &monitors) {
  monitors.clear();

  ZwMonitorSession session;
  if (!session.Open()) {
    return false;
  }

  for (size_t i = 0; i < session.Count(); ++i) {
    const ZwMonitorEntry *entry = session.At(i);
    if (entry == nullptr) {
      continue;
    }

    ZwMonitorInfo info      = {};
    info.index              = (int)i;
    info.primary            = entry->primary;
    info.rect               = entry->rect;
    info.gdiDevice          = entry->gdiDevice;
    info.adapterName        = entry->adapterName;
    info.monitorName        = entry->monitorName;
    info.ddcAvailable       = session.EnsureCapabilities(i);
    info.powerModeSupported = session.CanControlPower(i);
    info.powerModeValid     = false;
    info.powerMode          = 0;

    DWORD current = 0;
    DWORD maximum = 0;
    if (info.powerModeSupported &&
        session.ReadVcp(i, kVcpDisplayPowerMode, current, maximum, nullptr)) {
      info.powerModeValid = true;
      info.powerMode      = current;
    }

    monitors.push_back(info);
  }

  return true;
}

std::string ZwMonitorPower::GetCapabilitiesString(int index) {
  if (index < 0) {
    return std::string();
  }

  ZwMonitorSession session;
  if (!session.Open()) {
    return std::string();
  }
  return session.Capabilities((size_t)index).raw;
}

bool ZwMonitorPower::ReadVcp(int index, unsigned char vcpCode, DWORD &current, DWORD &maximum) {
  if (index < 0) {
    return false;
  }

  ZwMonitorSession session;
  if (!session.Open()) {
    return false;
  }
  return session.ReadVcp((size_t)index, vcpCode, current, maximum, nullptr);
}

bool ZwMonitorPower::WriteVcp(int index, unsigned char vcpCode, DWORD value) {
  if (index < 0) {
    return false;
  }

  ZwMonitorSession session;
  if (!session.Open()) {
    return false;
  }
  return session.WriteVcp((size_t)index, vcpCode, value, nullptr);
}

bool ZwMonitorPower::SetBrightness(int index, unsigned int percent) {
  if (index < 0) {
    return false;
  }

  ZwMonitorSession session;
  if (!session.Open()) {
    return false;
  }
  return session.ApplyBrightness((size_t)index, percent).success;
}

bool ZwMonitorPower::CanControlPower(int index) {
  if (index < 0) {
    return false;
  }

  ZwMonitorSession session;
  if (!session.Open()) {
    return false;
  }
  return session.CanControlPower((size_t)index);
}

ZwMonitorPowerResult ZwMonitorPower::TurnOffMonitor(int index, ZwMonitorPowerMethod method,
                                                    ZwMonitorPowerOffMode offMode) {
  ZwMonitorSession session;
  if (!session.Open()) {
    return ZwToResult(ZwMakeOutcome(false, L"no display found"));
  }
  return ZwToResult(session.TurnOff((size_t)index, method, offMode));
}

ZwMonitorPowerResult ZwMonitorPower::TurnOnMonitor(int index, ZwMonitorPowerMethod method) {
  ZwMonitorSession session;
  if (!session.Open()) {
    // The display may have been detached, in which case there is nothing left
    // to enumerate; restoring the saved layout is the only sensible action.
    if (method == ZwMonitorPowerMethod_DdcCi) {
      return ZwToResult(ZwMakeOutcome(false, L"no display found"));
    }
    return ZwToResult(session.EnableAll());
  }
  return ZwToResult(session.TurnOn((size_t)index, method));
}

ZwMonitorPowerResult ZwMonitorPower::TurnOffSecondaryDisplays(ZwMonitorPowerMethod method,
                                                              ZwMonitorPowerOffMode offMode) {
  ZwMonitorSession session;
  if (!session.Open()) {
    return ZwToResult(ZwMakeOutcome(false, L"no display found"));
  }

  const std::vector<size_t> targets = session.SecondaryIndexes();
  if (targets.empty()) {
    return ZwToResult(ZwMakeOutcome(false, L"no secondary display is active"));
  }

  ZwPowerOutcome last = ZwMakeOutcome(false, L"nothing to do");
  for (size_t index : targets) {
    last = session.TurnOff(index, method, offMode);
    if (!last.success) {
      continue;
    }
    // Detaching reconfigures the whole desktop, so every remaining target has
    // already been handled by that single SetDisplayConfig call.
    if (last.usedDisplayConfig) {
      break;
    }
  }

  return ZwToResult(last);
}

ZwMonitorPowerResult ZwMonitorPower::TurnOnSecondaryDisplays(ZwMonitorPowerMethod method) {
  ZwMonitorSession session;
  session.Open();

  const std::vector<size_t> targets = session.SecondaryIndexes();
  if (targets.empty() || method == ZwMonitorPowerMethod_DisplayConfig) {
    return ZwToResult(session.EnableAll());
  }

  ZwPowerOutcome last = ZwMakeOutcome(false, L"nothing to do");
  for (size_t index : targets) {
    last = session.TurnOn(index, method);
    if (!last.success) {
      break;
    }
  }

  return ZwToResult(last);
}

ZwMonitorPowerResult ZwMonitorPower::ToggleSecondaryDisplays(ZwMonitorPowerMethod method,
                                                             ZwMonitorPowerOffMode offMode) {
  ZwMonitorSession session;
  session.Open();

  const std::vector<size_t> targets = session.SecondaryIndexes();
  if (targets.empty()) {
    return ZwToResult(session.EnableAll());
  }

  bool anyOn = false;
  for (size_t index : targets) {
    DWORD current = 0;
    DWORD maximum = 0;
    if (!session.ReadVcp(index, kVcpDisplayPowerMode, current, maximum, nullptr) ||
        current == kPowerModeOn) {
      anyOn = true;
      break;
    }
  }

  return anyOn ? TurnOffSecondaryDisplays(method, offMode) : TurnOnSecondaryDisplays(method);
}
