#pragma once

#include <windows.h>

#include <set>
#include <string>
#include <vector>

// Windows display topology (paths + modes) as returned by QueryDisplayConfig.
// Keeping the exact snapshot lets a later restore reproduce the previous
// arrangement (positions, resolutions, refresh rates) instead of guessing.
struct ZwDisplaySnapshot {
  std::vector<DISPLAYCONFIG_PATH_INFO> paths;
  std::vector<DISPLAYCONFIG_MODE_INFO> modes;

  bool empty() const { return paths.empty(); }
};

// QDC_ONLY_ACTIVE_PATHS snapshot of the current desktop.
bool ZwCaptureDisplaySnapshot(ZwDisplaySnapshot &snapshot, std::wstring &error);

// GDI device name ("\\.\DISPLAY1") of a path source.
std::wstring ZwGdiNameFromPath(const DISPLAYCONFIG_PATH_INFO &path);

// Source device names of every path in a snapshot.
std::set<std::wstring> ZwActiveGdiNames(const ZwDisplaySnapshot &snapshot);

// Applies the snapshot verbatim.
bool ZwApplyDisplaySnapshot(const ZwDisplaySnapshot &snapshot, std::wstring &error);

// Applies `snapshot` keeping only the paths whose source name is in
// `keepGdiNames`; everything else is detached. Mode indices are remapped.
bool ZwApplyDisplaySnapshotKeeping(const ZwDisplaySnapshot &snapshot,
                                   const std::set<std::wstring> &keepGdiNames, std::wstring &error);

// Re-attaches every display and extends the desktop. Works without a snapshot.
bool ZwExtendAllDisplays(std::wstring &error);

// Persisted under %APPDATA%\prettytext so the original layout survives a
// process exit or crash.
bool ZwSaveDisplaySnapshot(const ZwDisplaySnapshot &snapshot, std::wstring &error);
bool ZwLoadDisplaySnapshot(ZwDisplaySnapshot &snapshot, std::wstring &error);
void ZwDeleteSavedDisplaySnapshot();
