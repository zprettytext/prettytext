#pragma once
#include <dwrite.h>
#include <d2d1_2.h>
#include <dxgi1_3.h>
#include <d3d11_2.h>

class PRETTYTEXT_CLASS DWriteTextAnalysisSource: public IDWriteTextAnalysisSource
{
public:
    DWriteTextAnalysisSource(
        const wchar_t* text,
        UINT32 textLength,
        const wchar_t* localeName
        );

    IFACEMETHODIMP GetTextAtPosition(
        UINT32 textPosition,
        OUT WCHAR const** textString,
        OUT UINT32* textLength
        ) throw();

    IFACEMETHODIMP GetTextBeforePosition(
        UINT32 textPosition,
        OUT WCHAR const** textString,
        OUT UINT32* textLength
        ) throw();

    IFACEMETHODIMP_(DWRITE_READING_DIRECTION) GetParagraphReadingDirection() throw();

    IFACEMETHODIMP GetLocaleName(
        UINT32 textPosition,
        OUT UINT32* textLength,
        OUT WCHAR const** localeName
        ) throw();

    IFACEMETHODIMP GetNumberSubstitution(
        UINT32 textPosition,
        OUT UINT32* textLength,
        OUT IDWriteNumberSubstitution** numberSubstitution
        ) throw();

public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid,void** ppvObject);
  ULONG STDMETHODCALLTYPE   AddRef();
  ULONG STDMETHODCALLTYPE   Release();

protected:
    UINT32 textLength_;
    const wchar_t* text_; 
    const wchar_t* localeName_;

    volatile LONG          m_refs;
};
