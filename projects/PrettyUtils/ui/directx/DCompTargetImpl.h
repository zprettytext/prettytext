// Copyright (C) Microsoft Corporation. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#pragma once

#include "stdafx.h"
#include <dcomp.h>
#include <wrl/client.h>

class DCompTargetImpl : public IDCompositionTarget
{
public:
  STDMETHOD(SetRoot)(/* [in] */ _In_opt_ IDCompositionVisual* visual) override;
  STDMETHOD(QueryInterface)(REFIID riid, void** ppvObject) override;
  STDMETHOD_(ULONG, AddRef)() override;
  STDMETHOD_(ULONG, Release)() override;
  
  void SetRootVisual(IDCompositionVisual* rootVisual) { _rootVisual = rootVisual; }
private:
  DWORD  m_refCount = 1;
  IDCompositionVisual* _rootVisual = nullptr;
};
