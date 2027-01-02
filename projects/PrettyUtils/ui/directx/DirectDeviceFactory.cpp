#include "stdafx.h"
#include "DirectDeviceFactory.h"

using namespace Microsoft::WRL;

HRESULT DirectDeviceFactory::CreateD3D11Device()
{
    HRESULT hr = S_OK;

    _d3d11DeviceContext.Reset();
    _d3d11Device.Reset();

    D3D_DRIVER_TYPE driverTypes[] = {
        D3D_DRIVER_TYPE_HARDWARE,
        D3D_DRIVER_TYPE_WARP,
    };

    D3D_FEATURE_LEVEL featureLevelSupported;

    for (int i = 0; i < sizeof(driverTypes) / sizeof(driverTypes[0]); ++i) {
        ComPtr<ID3D11Device> d3d11Device;
        ComPtr<ID3D11DeviceContext> d3d11DeviceContext;

        hr = D3D11CreateDevice(nullptr, driverTypes[i], NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
            D3D11_SDK_VERSION, &d3d11Device, &featureLevelSupported, &d3d11DeviceContext);

        if (SUCCEEDED(hr)) {
            _d3d11Device        = d3d11Device.Detach();
            _d3d11DeviceContext = d3d11DeviceContext.Detach();

            break;
        }
    }

    return hr;
}

bool DirectDeviceFactory::EnsureFactories()
{
    HRESULT hr = S_OK;

    if (!_d2dFactory)
    {
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(_d2dFactory), &_d2dFactory);
        if (FAILED(hr))
        {
            LOG(ERROR) << "DirectDeviceFactory: D2D1CreateFactory failed, hr=0x" << std::hex << hr;
            return false;
        }
    }

    if (!_dWrite)
    {
        hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(_dWrite), &_dWrite);
        if (FAILED(hr))
        {
            LOG(ERROR) << "DirectDeviceFactory: DWriteCreateFactory failed, hr=0x" << std::hex << hr;
            return false;
        }
    }

    if (!_dWrite2)
    {
        hr = _dWrite->QueryInterface(__uuidof(_dWrite2), &_dWrite2);
        if (FAILED(hr))
        {
            LOG(ERROR) << "DirectDeviceFactory: IDWriteFactory2 unavailable, hr=0x" << std::hex << hr;
            return false;
        }
    }

    if (!_fontFallBack)
    {
        _dWrite2->GetSystemFontFallback(&_fontFallBack);
    }

    if (!_wicFactory)
    {
        hr = CoCreateInstance(CLSID_WICImagingFactory1, NULL, CLSCTX_INPROC_SERVER,
            IID_IWICImagingFactory, &_wicFactory);
        if (FAILED(hr))
        {
            LOG(ERROR) << "DirectDeviceFactory: WIC factory creation failed, hr=0x" << std::hex << hr;
            return false;
        }
    }

    return true;
}

bool DirectDeviceFactory::CreateDeviceResources()
{
    HRESULT hr = CreateD3D11Device();
    if (FAILED(hr) || nullptr == _d3d11Device)
    {
        LOG(ERROR) << "DirectDeviceFactory: D3D11CreateDevice failed, hr=0x" << std::hex << hr;
        return false;
    }

    hr = _d3d11Device->QueryInterface(__uuidof(_dxgiDevice), &_dxgiDevice);
    if (FAILED(hr))
    {
        LOG(ERROR) << "DirectDeviceFactory: IDXGIDevice unavailable, hr=0x" << std::hex << hr;
        return false;
    }

    hr = _d2dFactory->CreateDevice(_dxgiDevice.Get(), &_d2d1Device);
    if (FAILED(hr))
    {
        LOG(ERROR) << "DirectDeviceFactory: ID2D1Factory::CreateDevice failed, hr=0x"
                   << std::hex << hr;
        return false;
    }

    hr = DCompositionCreateDevice3(_d2d1Device.Get(), __uuidof(_dCompDevice), &_dCompDevice);
    if (FAILED(hr) || nullptr == _dCompDevice)
    {
        LOG(ERROR) << "DirectDeviceFactory: DCompositionCreateDevice3 failed, hr=0x"
                   << std::hex << hr;
        return false;
    }

    return true;
}

void DirectDeviceFactory::ReleaseDeviceResources()
{
    _dCompDevice.Reset();
    _d2d1Device.Reset();
    _dxgiDevice.Reset();
    _d3d11DeviceContext.Reset();
    _d3d11Device.Reset();
}

bool DirectDeviceFactory::InitDeviceFactory()
{
    // Device resources are present: nothing to do.
    if (_d2dFactory && _d2d1Device && _dCompDevice)
    {
        return true;
    }

    // A device loss has been reported. Re-creation is explicit (DeInit followed
    // by InitDeviceFactory from the host window) because every canvas still
    // holds visuals created by the old composition device. Auto-recreating a
    // device here would leave those canvases pointing at a dead visual tree.
    if (_deviceLost.load(std::memory_order_relaxed))
    {
        return false;
    }

    if (!EnsureFactories())
    {
        _deviceLost.store(true, std::memory_order_relaxed);
        return false;
    }

    if (!CreateDeviceResources())
    {
        ReleaseDeviceResources();
        _deviceLost.store(true, std::memory_order_relaxed);
        return false;
    }

    return true;
}

void DirectDeviceFactory::DeInit()
{
    // Release only device-bound objects. The D2D/DWrite/WIC factories are
    // device independent and stay alive: elements cache borrowed factory
    // pointers (Markdown, font loaders) that must remain valid after a reset.
    ReleaseDeviceResources();
    _delayCommit = false;
    _deviceLost.store(false, std::memory_order_relaxed);
}

HRESULT DirectDeviceFactory::Commit() 
{
    if (_dCompDevice && !DelayCommit())
    {
        HRESULT hr = _dCompDevice->Commit();
        if (FAILED(hr))
        {
            ReportIfLost(hr);
        }
        return hr;
    }
    return S_FALSE;
}

bool DirectDeviceFactory::IsDeviceLostHr(HRESULT hr)
{
    return hr == D2DERR_RECREATE_TARGET
        || hr == DXGI_ERROR_DEVICE_REMOVED
        || hr == DXGI_ERROR_DEVICE_RESET
        || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

HRESULT DirectDeviceFactory::GetDeviceRemovedReason() const
{
    return _d3d11Device ? _d3d11Device->GetDeviceRemovedReason() : E_FAIL;
}

bool DirectDeviceFactory::IsDeviceLost() const
{
    if (_deviceLost.load(std::memory_order_relaxed))
    {
        return true;
    }
    if (!_d3d11Device)
    {
        return false;
    }
    return FAILED(_d3d11Device->GetDeviceRemovedReason());
}

void DirectDeviceFactory::ReportDeviceLost(HRESULT hr)
{
    bool expected = false;
    if (!_deviceLost.compare_exchange_strong(expected, true))
    {
        return;
    }
    LOG(ERROR) << "DirectDeviceFactory: D2D/DComp device lost, hr=0x" << std::hex << hr
               << ", removedReason=0x" << GetDeviceRemovedReason() << std::dec;
}

void DirectDeviceFactory::ReportIfLost(HRESULT hr)
{
    if (IsDeviceLostHr(hr) || FAILED(GetDeviceRemovedReason()))
    {
        ReportDeviceLost(FAILED(hr) ? hr : GetDeviceRemovedReason());
    }
}

