#pragma once
#include <Windows.h>
#include <wrl.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <d2d1_1.h>
#include <d2d1_2.h>
#include <d2d1_3.h>
#include <dxgi1_3.h>
#include <d3d11_2.h>
#include <wincodec.h>
#include <atomic>

// d2d1.lib
// dwrite.lib
// dxgi.lib
// d3d11.lib
// dcomp.lib

class PRETTYTEXT_CLASS DirectDeviceFactory
{
public:
  static DirectDeviceFactory &SingleInstance()
  { 
    static DirectDeviceFactory singleInstance;
    singleInstance.InitDeviceFactory();
    return singleInstance;
  }

  HRESULT CreateD3D11Device();
  bool InitDeviceFactory();
  void Resize(int width, int height);
  void DeInit();
  Microsoft::WRL::ComPtr<ID3D11Device>  GetD3dDevice() const { return _d3d11Device; }
  Microsoft::WRL::ComPtr<IDXGIDevice>   GetDxgiDevice() const { return _dxgiDevice; }
  Microsoft::WRL::ComPtr<IDXGIFactory2> GetDxgiFactory() const { return _dxgiFactory; }
  Microsoft::WRL::ComPtr<ID2D1Device>  GetD2dDevice() const { return _d2d1Device; }
  Microsoft::WRL::ComPtr<ID2D1Factory2> GetD2dFactory() const { return _d2dFactory; }
  auto GetDCompDevice() const { return _dCompDevice; }
  Microsoft::WRL::ComPtr<IDWriteFactory> GetDWriteFactory() const { return _dWrite; }
  Microsoft::WRL::ComPtr<IWICImagingFactory> GetWICImagingFactory() const { return _wicFactory; }

  Microsoft::WRL::ComPtr<IDWriteFactory2> GetDWriteFactory2() const { return _dWrite2; }
  Microsoft::WRL::ComPtr<IDWriteFontFallback> GetDWriteFontFallback() const { return _fontFallBack; }
  bool IsValid() { return nullptr != _d2d1Device && nullptr != _dCompDevice && !IsDeviceLost(); }
  HRESULT Commit();
  // Device-lost detection and reporting. Called from the UI thread only.
  bool IsDeviceLost() const;
  HRESULT GetDeviceRemovedReason() const;
  void ReportDeviceLost(HRESULT hr);
  void ReportIfLost(HRESULT hr);
  static bool IsDeviceLostHr(HRESULT hr);
  bool DelayCommit() const { return _delayCommit; }
  void DelayCommit(bool val) { _delayCommit = val; }
private:
  // Factory objects are device independent and survive device resets; only the
  // device-bound objects below are released and re-created.
  bool EnsureFactories();
  bool CreateDeviceResources();
  void ReleaseDeviceResources();

  // D3D
  Microsoft::WRL::ComPtr<ID3D11Device> _d3d11Device;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> _d3d11DeviceContext;
  Microsoft::WRL::ComPtr<IDXGIDevice> _dxgiDevice;
  Microsoft::WRL::ComPtr<IDXGIFactory2> _dxgiFactory;
  

  //D2D
  Microsoft::WRL::ComPtr<ID2D1Device>        _d2d1Device;
  Microsoft::WRL::ComPtr<ID2D1Factory2>      _d2dFactory;
  Microsoft::WRL::ComPtr<IWICImagingFactory> _wicFactory;
 
  

  //DWrite
  Microsoft::WRL::ComPtr<IDWriteFactory>        _dWrite;
  Microsoft::WRL::ComPtr<IDWriteFactory2>       _dWrite2;
  Microsoft::WRL::ComPtr<IDWriteFontFallback>   _fontFallBack;

  // Direct Composition
  Microsoft::WRL::ComPtr< IDCompositionDesktopDevice> _dCompDevice;
  bool _delayCommit = false;
  std::atomic<bool> _deviceLost{false};
 
};
