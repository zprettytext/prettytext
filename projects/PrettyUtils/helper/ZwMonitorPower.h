#pragma once

#include "PrettyUtils/PrettyUtilsDefine.h"

#include <windows.h>

#include <string>
#include <vector>

// Turning a secondary display off via DDC/CI (MCCS VCP) or DisplayConfig.
//
// A monitor is only touched through VCP codes it advertises in its DDC/CI
// capabilities string. When the monitor cannot be powered down over DDC/CI the
// output is detached with SetDisplayConfig instead; the display layout is saved
// first so ZwMonitorPower::TurnOnSecondaryDisplays() can restore it.
//
// Power-off prefers MCCS "Off (soft)" (VCP 0xD6 = 0x05) over "Off (hard)"
// (0x04): soft off normally keeps the DDC/CI endpoint alive, so the display can
// be woken again from software, while hard off usually powers the panel down
// for good and only the physical power button can bring it back. Pass
// ZwMonitorPowerOffMode_Hard to override this; monitors that advertise nothing
// but 0x04 still get 0x04.

enum ZwMonitorPowerMethod {
  ZwMonitorPowerMethod_Auto = 0,       // DDC/CI VCP 0xD6 first, DisplayConfig as fallback
  ZwMonitorPowerMethod_DdcCi,          // VCP 0xD6 only, keeps the desktop layout untouched
  ZwMonitorPowerMethod_DisplayConfig,  // detach the output, saves the most power
  ZwMonitorPowerMethod_Brightness,     // dim to 0%, the panel stays powered
};

// Which VCP 0xD6 value an "off" operation should aim for when the monitor
// advertises both. Soft off (0x05) normally keeps the scaler and the DDC/CI
// endpoint alive, so the display can be woken again from software; hard off
// (0x04) really powers the panel down and usually takes the DDC/CI link with
// it. Mirrors screen_ctrl's --off-mode. Only meaningful when the DDC/CI route
// is used; DisplayConfig / brightness ignore it.
enum ZwMonitorPowerOffMode {
  ZwMonitorPowerOffMode_Soft = 0,  // prefer 0x05 (default)
  ZwMonitorPowerOffMode_Hard,      // prefer 0x04
};

struct ZwMonitorPowerResult {
  bool         success;
  std::wstring message;
};

struct ZwMonitorInfo {
  int           index;
  bool          primary;
  RECT          rect;
  std::wstring  gdiDevice;    // "\\.\DISPLAY1"
  std::wstring  adapterName;
  std::wstring  monitorName;
  bool          ddcAvailable;        // capabilities could be read
  bool          powerModeSupported;  // VCP 0xD6 is advertised and usable
  bool          powerModeValid;      // powerMode holds a read value
  unsigned long powerMode;           // MCCS 0xD6 value
};

class PRETTYTEXT_CLASS ZwMonitorPower
{
public:
  // Enumerates the active displays. `index` of every other call refers to the
  // position in this list and is only stable while the topology is unchanged.
  static bool GetMonitors(std::vector<ZwMonitorInfo> &monitors);

  // Raw DDC/CI capabilities string, empty when the monitor does not answer.
  static std::string GetCapabilitiesString(int index);

  static bool ReadVcp(int index, unsigned char vcpCode, DWORD &current, DWORD &maximum);
  static bool WriteVcp(int index, unsigned char vcpCode, DWORD value);
  static bool SetBrightness(int index, unsigned int percent);
  static bool CanControlPower(int index);

  static ZwMonitorPowerResult TurnOffMonitor(
      int index, ZwMonitorPowerMethod method = ZwMonitorPowerMethod_Auto,
      ZwMonitorPowerOffMode offMode = ZwMonitorPowerOffMode_Soft);
  static ZwMonitorPowerResult TurnOnMonitor(
      int index, ZwMonitorPowerMethod method = ZwMonitorPowerMethod_Auto);

  // Every non-primary display. The primary display is never touched implicitly.
  static ZwMonitorPowerResult TurnOffSecondaryDisplays(
      ZwMonitorPowerMethod method = ZwMonitorPowerMethod_DisplayConfig,
      ZwMonitorPowerOffMode offMode = ZwMonitorPowerOffMode_Soft);
  static ZwMonitorPowerResult TurnOnSecondaryDisplays(
      ZwMonitorPowerMethod method = ZwMonitorPowerMethod_Auto);
  static ZwMonitorPowerResult ToggleSecondaryDisplays(
      ZwMonitorPowerMethod method = ZwMonitorPowerMethod_Auto,
      ZwMonitorPowerOffMode offMode = ZwMonitorPowerOffMode_Soft);
};
