#include "stdafx.h"
#include "DCompTargetImpl.h"

STDMETHODIMP DCompTargetImpl::QueryInterface(REFIID riid, void** ppvObject)
{
  if (riid == IID_IUnknown || riid == __uuidof(IDCompositionTarget))
  {
    *ppvObject = static_cast<IDCompositionTarget*>(this);
    AddRef();
    return S_OK;
  }
  *ppvObject = nullptr;
  return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) DCompTargetImpl::AddRef()
{
  return InterlockedIncrement(&m_refCount);
}

STDMETHODIMP_(ULONG) DCompTargetImpl::Release()
{
  LONG refCount = InterlockedDecrement(&m_refCount);
  if (refCount == 0)
  {
    delete this;
  }
  return refCount;
}

// Implement the IDCompositionTarget interface methods
STDMETHODIMP DCompTargetImpl::SetRoot(IDCompositionVisual* visual)
{
  HRESULT s = S_FALSE;
  if (_rootVisual && visual)
  {
     s = _rootVisual->AddVisual(visual, TRUE, nullptr);
  }
  return s;
}