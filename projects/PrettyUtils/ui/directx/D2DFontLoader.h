#pragma once
#include <wrl.h>
#include <dcomp.h>
#include <dwrite.h>
#include <d2d1_2.h>
#include <dxgi1_3.h>
#include <d3d11_2.h>
 

class PRETTYTEXT_CLASS D2DFontLoader
{
public:
  Microsoft::WRL::ComPtr<IDWriteFont> LoadFontFromResource(int fontResId);
  ~D2DFontLoader();
private:
  Microsoft::WRL::ComPtr<IDWriteFontCollectionLoader> _collectionLoader;
  Microsoft::WRL::ComPtr<IDWriteFontFileLoader> _fontloader;

};