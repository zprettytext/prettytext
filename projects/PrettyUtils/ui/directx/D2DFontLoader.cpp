#include "stdafx.h"
#include "D2DFontLoader.h"
#include "DirectDeviceFactory.h"


class CustomFontFileStream : public IDWriteFontFileStream {
public:
  CustomFontFileStream(void* fontData, UINT32 dataSize)
    : refCount(1), fontData(fontData), dataSize(dataSize) {}

  HRESULT STDMETHODCALLTYPE ReadFileFragment(
    const void** fragmentStart,
    UINT64 fileOffset,
    UINT64 fragmentSize,
    void** fragmentContext) override {
    *fragmentStart = static_cast<BYTE*>(fontData) + fileOffset;
    *fragmentContext = NULL;
    return S_OK;
  }

  void STDMETHODCALLTYPE ReleaseFileFragment(void* fragmentContext) override {}

  HRESULT STDMETHODCALLTYPE GetFileSize(UINT64* fileSize) override {
    *fileSize = dataSize;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetLastWriteTime(UINT64* lastWriteTime) override {
    *lastWriteTime = 0;
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
    if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontFileStream)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = NULL;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refCount);
  }

  ULONG STDMETHODCALLTYPE Release() override {
    ULONG newCount = InterlockedDecrement(&refCount);
    if (newCount == 0) {
      delete this;
    }
    return newCount;
  }

private:
  ULONG refCount;
  void* fontData;
  UINT32 dataSize;
};

class CustomFontFileLoader : public IDWriteFontFileLoader {
public:
  CustomFontFileLoader(void* fontData, UINT32 dataSize)
    : refCount(0), fontData(fontData), dataSize(dataSize) {}

  HRESULT STDMETHODCALLTYPE CreateStreamFromKey(
    const void* fontFileReferenceKey,
    UINT32 fontFileReferenceKeySize,
    IDWriteFontFileStream** fontFileStream) override {
    *fontFileStream = new CustomFontFileStream(fontData, dataSize);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
    if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontFileLoader)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = NULL;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refCount);
  }

  ULONG STDMETHODCALLTYPE Release() override {
    ULONG newCount = InterlockedDecrement(&refCount);
    if (newCount == 0) {
      delete this;
    }
    return newCount;
  }

private:
  ULONG refCount;
  void* fontData;
  UINT32 dataSize;
};

class CustomFontFileEnumerator : public IDWriteFontFileEnumerator {
public:
  CustomFontFileEnumerator(IDWriteFactory* factory, IDWriteFontFile* fontFile)
    : refCount(1), factory(factory), fontFile(fontFile), hasCurrentFile(false) {
    //fontFile->AddRef();
  }

  HRESULT STDMETHODCALLTYPE MoveNext(BOOL* hasCurrentFile) override {
    if (!hasCurrentFile) {
      return E_INVALIDARG;
    }

    *hasCurrentFile = FALSE;
    if (hasCurrentFile && fontFile) {
      *hasCurrentFile = TRUE;
    }

    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetCurrentFontFile(IDWriteFontFile** currentFontFile) override {
    if (!currentFontFile) {
      return E_INVALIDARG;
    }
    *currentFontFile = fontFile;
    fontFile->AddRef();
    fontFile = nullptr;

    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
    if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontFileEnumerator)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = NULL;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refCount);
  }

  ULONG STDMETHODCALLTYPE Release() override {
    ULONG newCount = InterlockedDecrement(&refCount);
    if (newCount == 0) {
      delete this;
    }
    return newCount;
  }

private:
  ULONG refCount;
  IDWriteFactory* factory;
  IDWriteFontFile* fontFile;
  BOOL hasCurrentFile;
};



class CustomFontCollectionLoader : public IDWriteFontCollectionLoader {
public:
  CustomFontCollectionLoader(IDWriteFontFile* fontFile)
    : refCount(0), fontFile(fontFile) {}

  HRESULT STDMETHODCALLTYPE CreateEnumeratorFromKey(
    IDWriteFactory* factory,
    const void* collectionKey,
    UINT32 collectionKeySize,
    IDWriteFontFileEnumerator** fontFileEnumerator) override {
    *fontFileEnumerator = new CustomFontFileEnumerator(factory, fontFile);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
    if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontCollectionLoader)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = NULL;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return InterlockedIncrement(&refCount);
  }

  ULONG STDMETHODCALLTYPE Release() override {
    ULONG newCount = InterlockedDecrement(&refCount);
    if (newCount == 0) {
      delete this;
    }
    return newCount;
  }

private:
  ULONG refCount;
  IDWriteFontFile* fontFile;
};


Microsoft::WRL::ComPtr<IDWriteFont> D2DFontLoader::LoadFontFromResource(int fontResId)
{
  int   resSize = 0;
  void* resData = nullptr;

  if (PrettyRes_GetRes(fontResId, _T("TTF"), resData, resSize))
  {
    auto dwr2 = DirectDeviceFactory::SingleInstance().GetDWriteFactory2();

    _fontloader = new CustomFontFileLoader(resData, resSize);
    dwr2->RegisterFontFileLoader(_fontloader.Get());

    Microsoft::WRL::ComPtr<IDWriteFontFile> fontFile;
    DirectDeviceFactory::SingleInstance().GetDWriteFactory2()->CreateCustomFontFileReference(
      resData, resSize, _fontloader.Get(), &fontFile);

    _collectionLoader = new CustomFontCollectionLoader(fontFile.Get());
    DirectDeviceFactory::SingleInstance().GetDWriteFactory2()->RegisterFontCollectionLoader(_collectionLoader.Get());

    Microsoft::WRL::ComPtr<IDWriteFontCollection> fontCollection;
    DirectDeviceFactory::SingleInstance().GetDWriteFactory()->CreateCustomFontCollection(_collectionLoader.Get(), NULL, 0, &fontCollection);

    Microsoft::WRL::ComPtr<IDWriteFontFamily> fontFamily;
    fontCollection->GetFontFamily(0, &fontFamily);
    Microsoft::WRL::ComPtr<IDWriteFont> font;
    fontFamily->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font);

    return font;
  }

  return nullptr;
}

D2DFontLoader::~D2DFontLoader()
{
  DirectDeviceFactory::SingleInstance().GetDWriteFactory2()->UnregisterFontCollectionLoader(_collectionLoader.Get());
  DirectDeviceFactory::SingleInstance().GetDWriteFactory2()->UnregisterFontFileLoader(_fontloader.Get()); 
}
