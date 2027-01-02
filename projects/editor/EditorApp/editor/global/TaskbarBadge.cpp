#include "stdafx.h"
#include "EditorApp/editor/global/TaskbarBadge.h"
#include "EditorApp/editor/app/cmd/AIPluginProtocol.h"
#include "EditorApp/editor/app/cmd/CmdApp.h"
#include "EditorApp/editor/global/AppImpl.h"
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"



using Microsoft::WRL::ComPtr;

namespace editor_app
{
  namespace
  {
    constexpr UINT_PTR kSubclassId = 0x54424231;   // "TBB1"

    UINT TaskbarButtonCreatedMessage()
    {
      static const UINT id = ::RegisterWindowMessageW(L"TaskbarButtonCreated");
      return id;
    }

    // Busy covers the model working and a tool executing; every other state
    // (input, blocked, done, error, none) shows nothing on the taskbar.
    bool IsBusyState(int32_t state)
    {
      return state == pi_plugin::PiState_Working || state == pi_plugin::PiState_ToolCall;
    }

    // Resolves GetDpiForWindow at runtime: the project targets an older WINVER,
    // so user32's per-window DPI API is not declared in the SDK headers.
    UINT WindowDpi(HWND hwnd)
    {
      using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
      static const GetDpiForWindowFn getDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(
        ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
      if (nullptr != hwnd && nullptr != getDpiForWindow)
      {
        return getDpiForWindow(hwnd);
      }

      HDC hdc = (nullptr != hwnd) ? ::GetDC(hwnd) : nullptr;
      const int dpi = (nullptr != hdc) ? ::GetDeviceCaps(hdc, LOGPIXELSX) : 96;
      if (nullptr != hdc)
      {
        ::ReleaseDC(hwnd, hdc);
      }
      return dpi > 0 ? static_cast<UINT>(dpi) : 96;
    }

    // Renders the busy dot into a premultiplied BGRA bitmap and converts it to
    // an HICON. WIC is used instead of a DC render target so the alpha channel
    // survives, and the dot is kept small so the app icon stays readable.
    HICON RenderBusyDot(int size)
    {
      if (size <= 0)
      {
        return nullptr;
      }

      DirectDeviceFactory& devices = DirectDeviceFactory::SingleInstance();
      ComPtr<ID2D1Factory2> d2dFactory = devices.GetD2dFactory();
      ComPtr<IWICImagingFactory> wicFactory = devices.GetWICImagingFactory();
      if (nullptr == d2dFactory || nullptr == wicFactory)
      {
        LOG(ERROR) << "TaskbarBadge: Direct2D/WIC factory is not available";
        return nullptr;
      }

      HRESULT hr = S_OK;
      ComPtr<IWICBitmap> bitmap;
      hr = wicFactory->CreateBitmap(static_cast<UINT>(size), static_cast<UINT>(size),
                                    GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                    bitmap.GetAddressOf());
      if (FAILED(hr) || nullptr == bitmap)
      {
        LOG(ERROR) << "TaskbarBadge: WIC CreateBitmap failed, hr=0x" << std::hex << hr << std::dec;
        return nullptr;
      }

      {
        ComPtr<ID2D1RenderTarget> target;
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
          D2D1_RENDER_TARGET_TYPE_SOFTWARE,
          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

        hr = d2dFactory->CreateWicBitmapRenderTarget(bitmap.Get(), &props, target.GetAddressOf());
        if (FAILED(hr) || nullptr == target)
        {
          LOG(ERROR) << "TaskbarBadge: CreateWicBitmapRenderTarget failed, hr=0x"
                     << std::hex << hr << std::dec;
          return nullptr;
        }

        target->BeginDraw();
        target->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        ComPtr<ID2D1SolidColorBrush> brush;
        // Amber matches the console tab icon color.
        target->CreateSolidColorBrush(D2D1::ColorF(0xFF / 255.0f, 0xB0 / 255.0f, 0x2E / 255.0f, 1.0f),
                                      brush.GetAddressOf());
        if (nullptr != brush)
        {
          const float center = size * 0.5f;
          const float radius = size * 0.32f;
          target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(center, center), radius, radius), brush.Get());
        }

        hr = target->EndDraw();
        if (FAILED(hr))
        {
          LOG(ERROR) << "TaskbarBadge: dot EndDraw failed, hr=0x" << std::hex << hr << std::dec;
          return nullptr;
        }
      }

      WICRect lockRect = { 0, 0, size, size };
      ComPtr<IWICBitmapLock> lock;
      hr = bitmap->Lock(&lockRect, WICBitmapLockRead, lock.GetAddressOf());
      if (FAILED(hr) || nullptr == lock)
      {
        LOG(ERROR) << "TaskbarBadge: WIC bitmap Lock failed, hr=0x" << std::hex << hr << std::dec;
        return nullptr;
      }

      UINT  stride     = 0;
      UINT  bufferSize = 0;
      BYTE* pixels     = nullptr;
      hr = lock->GetStride(&stride);
      if (SUCCEEDED(hr))
      {
        hr = lock->GetDataPointer(&bufferSize, &pixels);
      }
      if (FAILED(hr) || nullptr == pixels)
      {
        LOG(ERROR) << "TaskbarBadge: WIC GetDataPointer failed, hr=0x" << std::hex << hr << std::dec;
        return nullptr;
      }

      BITMAPINFO bmi{};
      bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
      bmi.bmiHeader.biWidth       = size;
      bmi.bmiHeader.biHeight      = -size;    // top-down, same row order as WIC
      bmi.bmiHeader.biPlanes      = 1;
      bmi.bmiHeader.biBitCount    = 32;
      bmi.bmiHeader.biCompression = BI_RGB;

      void*   dibBits  = nullptr;
      HBITMAP hbmColor = ::CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
      if (nullptr == hbmColor || nullptr == dibBits)
      {
        LOG(ERROR) << "TaskbarBadge: CreateDIBSection failed, size: " << size
                   << ", error: " << ::GetLastError();
        if (nullptr != hbmColor)
        {
          ::DeleteObject(hbmColor);
        }
        return nullptr;
      }

      const size_t copyBytes = static_cast<size_t>(stride) * size;
      std::memcpy(dibBits, pixels, (copyBytes < bufferSize) ? copyBytes : bufferSize);

      const int maskStride = ((size + 15) / 16) * 2;
      std::vector<uint8_t> mask(static_cast<size_t>(maskStride) * size, 0);
      HBITMAP hbmMask = ::CreateBitmap(size, size, 1, 1, mask.data());

      HICON icon = nullptr;
      if (nullptr != hbmMask)
      {
        ICONINFO info{};
        info.fIcon    = TRUE;
        info.hbmColor = hbmColor;
        info.hbmMask  = hbmMask;
        icon = ::CreateIconIndirect(&info);
        if (nullptr == icon)
        {
          LOG(ERROR) << "TaskbarBadge: CreateIconIndirect failed, error: " << ::GetLastError();
        }
        ::DeleteObject(hbmMask);
      }
      ::DeleteObject(hbmColor);
      return icon;
    }
  }

  struct TaskbarBadge::Impl
  {
    HWND hwnd = nullptr;
    // Busy state currently shown; -1 means "unknown, apply once".
    int  applied = -1;
    int  iconDpi = 0;
    ComPtr<ITaskbarList3> taskbar;
    HICON dot = nullptr;

    bool EnsureTaskbar()
    {
      if (nullptr != taskbar)
      {
        return true;
      }
      ComPtr<ITaskbarList3> list;
      HRESULT hr = ::CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(list.GetAddressOf()));
      if (FAILED(hr) || nullptr == list)
      {
        LOG(ERROR) << "TaskbarBadge: CoCreateInstance(CLSID_TaskbarList) failed, hr=0x"
                   << std::hex << hr << std::dec;
        return false;
      }
      hr = list->HrInit();
      if (FAILED(hr))
      {
        LOG(ERROR) << "TaskbarBadge: ITaskbarList3::HrInit failed, hr=0x" << std::hex << hr << std::dec;
        return false;
      }
      taskbar = list;
      return true;
    }

    void DestroyDot()
    {
      if (nullptr != dot)
      {
        ::DestroyIcon(dot);
        dot = nullptr;
      }
      iconDpi = 0;
    }

    HICON BusyDot()
    {
      const int useDpi = static_cast<int>(WindowDpi(hwnd));
      if (iconDpi != useDpi)
      {
        DestroyDot();
        iconDpi = useDpi;
      }
      if (nullptr == dot)
      {
        dot = RenderBusyDot(::MulDiv(16, useDpi, 96));
      }
      return dot;
    }

    bool AnyBusy()
    {
      bool busy = false;
      AppImpl::Singleton().GetAppMgr().IterateALlEditorApp([&busy](BaseApp* app)
      {
        auto* cmdApp = dynamic_cast<CmdApp*>(app);
        if (nullptr != cmdApp && IsBusyState(cmdApp->GetPiState()))
        {
          busy = true;
          return false;
        }
        return true;
      });
      return busy;
    }

    void Apply(bool busy, bool force)
    {
      if (nullptr == hwnd || !::IsWindow(hwnd))
      {
        return;
      }
      if (!force && static_cast<int>(busy) == applied)
      {
        return;
      }
      if (!EnsureTaskbar())
      {
        return;
      }
      applied = static_cast<int>(busy);
      LOG(INFO) << "[taskbar] dot: " << (busy ? "on" : "off");

      // Only a busy console shows an indicator; everything else clears it so
      // the app icon stays untouched.
      HICON icon = busy ? BusyDot() : nullptr;
      const HRESULT hr = taskbar->SetOverlayIcon(hwnd, icon, busy ? L"Working" : L"");
      if (FAILED(hr))
      {
        LOG(WARNING) << "TaskbarBadge: SetOverlayIcon failed, hr=0x" << std::hex << hr << std::dec;
      }
    }

    void AttachToTaskbar()
    {
      // Explorer was (re)started: the previous object talks to a dead shell.
      taskbar.Reset();
      applied = -1;
      Apply(AnyBusy(), true);
    }

    void OnDpiChanged()
    {
      // Drop the old overlay before its HICON is destroyed.
      if (nullptr != taskbar && nullptr != hwnd)
      {
        taskbar->SetOverlayIcon(hwnd, nullptr, L"");
      }
      DestroyDot();
      applied = -1;
      Apply(AnyBusy(), true);
    }
  };

  TaskbarBadge& TaskbarBadge::Singleton()
  {
    // Leaked on purpose: the object owns D2D/WIC resources that are torn down
    // during process shutdown, so it must not run its destructor afterwards.
    static TaskbarBadge* instance = new TaskbarBadge();
    return *instance;
  }

  TaskbarBadge::TaskbarBadge() : _impl(new Impl())
  {
  }

  TaskbarBadge::~TaskbarBadge() = default;

  void TaskbarBadge::OnInit(HWND hwnd)
  {
    if (nullptr == hwnd)
    {
      return;
    }
    _impl->hwnd = hwnd;
    if (!::SetWindowSubclass(hwnd, &TaskbarBadge::SubclassProc, kSubclassId,
                             reinterpret_cast<DWORD_PTR>(_impl.get())))
    {
      LOG(ERROR) << "TaskbarBadge: SetWindowSubclass failed, error: " << ::GetLastError();
    }

    _impl->AttachToTaskbar();
  }

  LRESULT CALLBACK TaskbarBadge::SubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                             UINT_PTR, DWORD_PTR refData)
  {
    auto* impl = reinterpret_cast<Impl*>(refData);
    if (nullptr != impl)
    {
      if (msg == TaskbarButtonCreatedMessage())
      {
        impl->AttachToTaskbar();
      }
      else if (msg == WM_DPICHANGED)
      {
        impl->OnDpiChanged();
      }
    }
    return ::DefSubclassProc(hwnd, msg, wParam, lParam);
  }

  void TaskbarBadge::Refresh()
  {
    _impl->Apply(_impl->AnyBusy(), false);
  }
}
