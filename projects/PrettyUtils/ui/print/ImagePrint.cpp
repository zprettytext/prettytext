#include "stdafx.h"
#include "ImagePrint.h"

#include <commdlg.h>
#include <winspool.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>
#include <wrl/client.h>
#include "PrettyUtils/ui/markdown/image_loader.h"

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "winspool.lib")
#pragma comment(lib, "gdi32.lib")

namespace image_print {
namespace {

const wchar_t kWindowClass[] = L"PrettyTextImagePrintPreview";
const wchar_t kWindowTitle[] = L"Print Preview";

constexpr int kIdPrint = 1001;
constexpr int kIdFit = 1002;
constexpr int kIdClose = 1003;
constexpr int kButtonBarHeight = 48;

// An opaque, top-down 32bpp BGRA bitmap ready for StretchDIBits.
struct Dib {
  int width = 0;
  int height = 0;
  std::vector<BYTE> bits; // width * height * 4
  float dpiX = 96.0f;
  float dpiY = 96.0f;
};

struct PrintJob {
  Dib dib;
  std::wstring title;
  bool fit = true;
  // Preview page size in tenths of a millimetre and orientation.
  int paperW = 2100; // A4 portrait
  int paperH = 2970;
  bool landscape = false;
  HWND hwnd = nullptr;
  HFONT font = nullptr;
};

BITMAPINFO MakeBitmapInfo(const Dib& dib) {
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = dib.width;
  info.bmiHeader.biHeight = -dib.height; // top-down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  return info;
}

// Premultiplied BGRA from WIC composited onto white -> opaque BGRA.
void CompositeOntoWhite(std::vector<BYTE>& bits) {
  for (size_t i = 0; i + 3 < bits.size(); i += 4) {
    const int a = bits[i + 3];
    const int inv = 255 - a;
    bits[i] = (BYTE)std::min(255, bits[i] + inv);
    bits[i + 1] = (BYTE)std::min(255, bits[i + 1] + inv);
    bits[i + 2] = (BYTE)std::min(255, bits[i + 2] + inv);
    bits[i + 3] = 255;
  }
}

bool DecodeFileToDib(const std::wstring& path, Dib& out) {
  Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&factory)))) {
    return false;
  }

  DecodedImage decoded;
  if (FAILED(decodeImageFile(factory.Get(), path.c_str(), IMAGE_DECODE_MAX_DIMENSION, decoded)) ||
      decoded.width == 0 || decoded.height == 0 || decoded.pixels.empty()) {
    return false;
  }

  out.width = (int)decoded.width;
  out.height = (int)decoded.height;
  out.dpiX = decoded.dpiX > 1.0f ? decoded.dpiX : 96.0f;
  out.dpiY = decoded.dpiY > 1.0f ? decoded.dpiY : 96.0f;
  out.bits = std::move(decoded.pixels);
  CompositeOntoWhite(out.bits);
  return true;
}

// Standard paper sizes in tenths of a millimetre, used only for the preview.
void PaperSizeFromDevMode(const DEVMODEW& dm, int& w, int& h, bool& landscape) {
  landscape = dm.dmOrientation == DMORIENT_LANDSCAPE;
  if (dm.dmPaperWidth > 0 && dm.dmPaperLength > 0) {
    w = dm.dmPaperWidth;
    h = dm.dmPaperLength;
  } else {
    switch (dm.dmPaperSize) {
      case DMPAPER_LETTER:
        w = 2159;
        h = 2794;
        break;
      case DMPAPER_LEGAL:
        w = 2159;
        h = 3556;
        break;
      case DMPAPER_A3:
        w = 2970;
        h = 4200;
        break;
      case DMPAPER_A5:
        w = 1480;
        h = 2100;
        break;
      case DMPAPER_A4:
      default:
        w = 2100;
        h = 2970;
        break;
    }
  }
  if (landscape) std::swap(w, h);
}

std::vector<BYTE> ReadDefaultDevMode() {
  std::vector<BYTE> buffer(64 * 1024, 0);
  wchar_t printer[512] = {};
  DWORD printerLen = 512;
  if (!GetDefaultPrinterW(printer, &printerLen)) {
    return {};
  }
  HANDLE handle = nullptr;
  if (!OpenPrinterW(printer, &handle, nullptr)) {
    return {};
  }
  DEVMODEW* dm = reinterpret_cast<DEVMODEW*>(buffer.data());
  dm->dmSize = sizeof(DEVMODEW);
  const LONG result =
      DocumentPropertiesW(nullptr, handle, printer, dm, nullptr, DM_OUT_BUFFER);
  ClosePrinter(handle);
  if (result < 0) {
    return {};
  }
  return buffer;
}

// ---------- preview window ----------

void LayoutButtons(PrintJob& job, const RECT& client) {
  const int y = client.bottom - kButtonBarHeight + 8;
  int x = 12;
  auto place = [&](HWND button, int width) {
    if (button) {
      SetWindowPos(button, nullptr, x, y, width, 30, SWP_NOZORDER);
      x += width + 8;
    }
  };
  place(GetDlgItem(job.hwnd, kIdPrint), 90);
  place(GetDlgItem(job.hwnd, kIdFit), 130);
  place(GetDlgItem(job.hwnd, kIdClose), 90);
}

void DrawPreview(PrintJob& job, HDC hdc, const RECT& client) {
  RECT canvas = client;
  canvas.bottom -= kButtonBarHeight;
  if (canvas.bottom <= canvas.top) return;

  const int margin = 24;
  const double availW = std::max(1L, canvas.right - canvas.left - margin * 2);
  const double availH = std::max(1L, canvas.bottom - canvas.top - margin * 2);

  const double pageWmm = job.paperW / 10.0;
  const double pageHmm = job.paperH / 10.0;
  const double pageWpx = pageWmm / 25.4 * 96.0;
  const double pageHpx = pageHmm / 25.4 * 96.0;
  const double viewScale = std::min(availW / pageWpx, availH / pageHpx);

  const int drawW = (int)std::lround(pageWpx * viewScale);
  const int drawH = (int)std::lround(pageHpx * viewScale);
  const int pageX = canvas.left + (canvas.right - canvas.left - drawW) / 2;
  const int pageY = canvas.top + (canvas.bottom - canvas.top - drawH) / 2;

  // Page shadow + sheet.
  RECT shadow = {pageX + 4, pageY + 4, pageX + drawW + 4, pageY + drawH + 4};
  HBRUSH shadowBrush = CreateSolidBrush(RGB(0, 0, 0));
  FillRect(hdc, &shadow, shadowBrush);
  DeleteObject(shadowBrush);

  RECT sheet = {pageX, pageY, pageX + drawW, pageY + drawH};
  FillRect(hdc, &sheet, (HBRUSH)GetStockObject(WHITE_BRUSH));
  FrameRect(hdc, &sheet, (HBRUSH)GetStockObject(GRAY_BRUSH));

  if (job.dib.width <= 0 || job.dib.height <= 0) return;

  const double fitScale = std::min((double)drawW / job.dib.width, (double)drawH / job.dib.height);
  const double actualScale = (double)job.dib.dpiX / 96.0 * viewScale;
  const double scale = job.fit ? fitScale : actualScale;
  const int imgW = (int)std::lround(job.dib.width * scale);
  const int imgH = (int)std::lround(job.dib.height * scale);

  // Clip to the sheet so an "actual size" image larger than the page is cropped
  // the way it will be printed.
  const int saved = SaveDC(hdc);
  IntersectClipRect(hdc, sheet.left, sheet.top, sheet.right, sheet.bottom);

  const int imgX = pageX + (drawW - imgW) / 2;
  const int imgY = pageY + (drawH - imgH) / 2;

  BITMAPINFO info = MakeBitmapInfo(job.dib);
  SetStretchBltMode(hdc, HALFTONE);
  SetBrushOrgEx(hdc, 0, 0, nullptr);
  StretchDIBits(hdc, imgX, imgY, imgW, imgH, 0, 0, job.dib.width, job.dib.height,
                job.dib.bits.data(), &info, DIB_RGB_COLORS, SRCCOPY);
  RestoreDC(hdc, saved);
}

void DoPrint(PrintJob& job) {
  PRINTDLGEXW pdx = {};
  pdx.lStructSize = sizeof(pdx);
  pdx.hwndOwner = job.hwnd;
  pdx.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION | PD_NOPAGENUMS;
  pdx.nMinPage = 1;
  pdx.nMaxPage = 1;
  pdx.nStartPage = START_PAGE_GENERAL;

  auto cleanup = [&pdx]() {
    if (pdx.hDevMode) GlobalFree(pdx.hDevMode);
    if (pdx.hDevNames) GlobalFree(pdx.hDevNames);
  };

  if (FAILED(PrintDlgExW(&pdx)) || pdx.dwResultAction != PD_RESULT_PRINT || pdx.hDC == nullptr) {
    cleanup();
    return;
  }

  HDC hdc = pdx.hDC;

  // With PD_USEDEVMODECOPIESANDCOLLATE the app owns the copy count; drive the
  // driver's dmCopies back to 1 so copies are not printed twice.
  DEVMODEW* dm = pdx.hDevMode ? (DEVMODEW*)GlobalLock(pdx.hDevMode) : nullptr;
  int copies = 1;
  if (dm && (pdx.Flags & PD_USEDEVMODECOPIESANDCOLLATE)) {
    copies = dm->dmCopies > 0 ? dm->dmCopies : 1;
    dm->dmCopies = 1;
    ResetDCW(hdc, dm);
  }

  const int areaW = GetDeviceCaps(hdc, HORZRES);
  const int areaH = GetDeviceCaps(hdc, VERTRES);
  const int printerDpiX = GetDeviceCaps(hdc, LOGPIXELSX);
  const int printerDpiY = GetDeviceCaps(hdc, LOGPIXELSY);

  const double scale = job.fit
      ? std::min((double)areaW / job.dib.width, (double)areaH / job.dib.height)
      : std::min((double)printerDpiX / job.dib.dpiX, (double)printerDpiY / job.dib.dpiY);

  const int scaledW = (int)std::lround(job.dib.width * scale);
  const int scaledH = (int)std::lround(job.dib.height * scale);
  const int cols = std::max(1, (scaledW + areaW - 1) / areaW);
  const int rows = std::max(1, (scaledH + areaH - 1) / areaH);
  // Center a single page; tiles otherwise start at the printable origin.
  const int baseX = (cols == 1 && scaledW < areaW) ? (areaW - scaledW) / 2 : 0;
  const int baseY = (rows == 1 && scaledH < areaH) ? (areaH - scaledH) / 2 : 0;

  DOCINFOW doc = {};
  doc.cbSize = sizeof(doc);
  doc.lpszDocName = job.title.empty() ? L"PrettyText Image" : job.title.c_str();
  if (StartDocW(hdc, &doc) <= 0) {
    if (dm) GlobalUnlock(pdx.hDevMode);
    DeleteDC(hdc);
    cleanup();
    return;
  }

  BITMAPINFO info = MakeBitmapInfo(job.dib);
  SetStretchBltMode(hdc, HALFTONE);
  SetBrushOrgEx(hdc, 0, 0, nullptr);

  for (int copy = 0; copy < copies; ++copy) {
    for (int row = 0; row < rows; ++row) {
      for (int col = 0; col < cols; ++col) {
        if (StartPage(hdc) <= 0) continue;
        StretchDIBits(hdc, baseX - col * areaW, baseY - row * areaH, scaledW, scaledH, 0, 0,
                      job.dib.width, job.dib.height, job.dib.bits.data(), &info, DIB_RGB_COLORS,
                      SRCCOPY);
        EndPage(hdc);
      }
    }
  }
  EndDoc(hdc);
  if (dm) GlobalUnlock(pdx.hDevMode);
  DeleteDC(hdc);
  cleanup();
}

LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  PrintJob* job = reinterpret_cast<PrintJob*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  switch (msg) {
    case WM_NCCREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
      job = reinterpret_cast<PrintJob*>(cs->lpCreateParams);
      if (job) job->hwnd = hwnd;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(job));
      return TRUE;
    }
    case WM_CREATE: {
      if (!job) return -1;
      job->font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
      CreateWindowExW(0, L"BUTTON", L"Print...", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                      0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)kIdPrint, nullptr, nullptr);
      CreateWindowExW(0, L"BUTTON", L"Actual size", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                      0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)kIdFit, nullptr, nullptr);
      CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                      0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)kIdClose, nullptr, nullptr);
      return 0;
    }
    case WM_SIZE: {
      if (job) {
        RECT client;
        GetClientRect(hwnd, &client);
        LayoutButtons(*job, client);
      }
      InvalidateRect(hwnd, nullptr, TRUE);
      return 0;
    }
    case WM_PAINT: {
      if (!job) return DefWindowProcW(hwnd, msg, wParam, lParam);
      PAINTSTRUCT ps;
      HDC hdc = BeginPaint(hwnd, &ps);
      RECT client;
      GetClientRect(hwnd, &client);
      if (client.right <= 0 || client.bottom <= 0) {
        EndPaint(hwnd, &ps);
        return 0;
      }

      HDC mem = CreateCompatibleDC(hdc);
      HBITMAP bmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
      HBITMAP old = (HBITMAP)SelectObject(mem, bmp);

      HBRUSH bg = CreateSolidBrush(RGB(238, 238, 240));
      FillRect(mem, &client, bg);
      DeleteObject(bg);
      DrawPreview(*job, mem, client);

      BitBlt(hdc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, old);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_COMMAND: {
      if (!job) break;
      switch (LOWORD(wParam)) {
        case kIdPrint:
          DoPrint(*job);
          break;
        case kIdFit: {
          job->fit = !job->fit;
          HWND button = GetDlgItem(hwnd, kIdFit);
          SetWindowTextW(button, job->fit ? L"Actual size" : L"Fit to page");
          InvalidateRect(hwnd, nullptr, TRUE);
          break;
        }
        case kIdClose:
          DestroyWindow(hwnd);
          break;
        default:
          break;
      }
      return 0;
    }
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      delete job;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

bool ShowPrintPreview(HWND owner, PrintSource source) {
  // Width/height are only meaningful for the pixel path; the file path is
  // decoded here and reports its own dimensions.
  const bool hasPixels = source.pixels != nullptr;
  if (!hasPixels && source.path.empty()) {
    return false;
  }
  if (hasPixels && (source.width == 0 || source.height == 0)) {
    return false;
  }

  auto job = std::make_unique<PrintJob>();
  job->title = source.title;

  if (source.pixels != nullptr) {
    job->dib.width = (int)source.width;
    job->dib.height = (int)source.height;
    job->dib.dpiX = source.dpiX > 1.0f ? source.dpiX : 96.0f;
    job->dib.dpiY = source.dpiY > 1.0f ? source.dpiY : 96.0f;
    const size_t rowBytes = (size_t)source.width * 4;
    const size_t stride = source.stride > 0 ? (size_t)source.stride : rowBytes;
    job->dib.bits.resize(rowBytes * source.height);
    for (UINT y = 0; y < source.height; ++y) {
      memcpy(job->dib.bits.data() + (size_t)y * rowBytes,
             static_cast<const BYTE*>(source.pixels) + (size_t)y * stride, rowBytes);
    }
  } else if (!source.path.empty()) {
    if (!DecodeFileToDib(source.path, job->dib)) {
      return false;
    }
  } else {
    return false;
  }

  const std::vector<BYTE> dm = ReadDefaultDevMode();
  if (dm.size() >= sizeof(DEVMODEW)) {
    PaperSizeFromDevMode(*reinterpret_cast<const DEVMODEW*>(dm.data()), job->paperW, job->paperH,
                         job->landscape);
  }

  static bool classRegistered = false;
  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!classRegistered) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = PreviewProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
      return false;
    }
    classRegistered = true;
  }

  HWND hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT, 820, 900, owner, nullptr, instance,
                              job.get());
  if (hwnd == nullptr) {
    return false;
  }

  job.release(); // owned by the window, freed in WM_DESTROY
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);
  return true;
}

} // namespace image_print
