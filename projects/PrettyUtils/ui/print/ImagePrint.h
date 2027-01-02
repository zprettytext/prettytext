#pragma once
#include "PrettyUtils/PrettyUtilsDefine.h"
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

// Native print pipeline for the web image viewer.
//
// The viewer hands over the pixels it already decoded (Chromium covers far more
// formats than WIC), either through a WebView2 shared buffer or through a file
// path this module can decode with WIC. Pixels are always opaque, top-down,
// 32bpp BGRA (BGRX); alpha is composited away by the caller.
//
// ShowPrintPreview copies the pixels into a DIB synchronously and returns, then
// drives a modeless preview window on the calling (UI) thread. It never spins a
// nested message loop, matching the host's dialog policy.
namespace image_print {

struct PrintSource {
  // Opaque BGRA, top-down, `stride` bytes per row. Null when only `path` is set.
  const void* pixels = nullptr;
  UINT width = 0;
  UINT height = 0;
  int stride = 0;
  // Physical resolution of the pixel data, used by "actual size".
  float dpiX = 96.0f;
  float dpiY = 96.0f;
  // WIC fallback when `pixels` is null.
  std::wstring path;
  // Suggested document name for the print queue.
  std::wstring title;
};

// Opens the preview for `source`. Returns false when the window could not be
// created; the caller may then report an error to the page.
PRETTYTEXT_CLASS bool ShowPrintPreview(HWND owner, PrintSource source);

} // namespace image_print
