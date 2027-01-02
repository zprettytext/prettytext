#include "stdafx.h"
#include "DWriteTextAnalysisSource.h"

DWriteTextAnalysisSource::DWriteTextAnalysisSource(
  const wchar_t* text,
  UINT32 textLength,
  const wchar_t* localeName
): text_(text),
  textLength_(textLength),
  localeName_(localeName)
{
}

IFACEMETHODIMP DWriteTextAnalysisSource::GetTextAtPosition(
  UINT32 textPosition,
  OUT WCHAR const** textString,
  OUT UINT32* textLength
) throw()
{
  if (textPosition >= textLength_)
  {
    *textString = NULL;
    *textLength = 0;
  }
  else
  {
    *textString = &text_[textPosition];
    *textLength = textLength_ - textPosition;
  }
  return S_OK;
}

IFACEMETHODIMP DWriteTextAnalysisSource::GetTextBeforePosition(
  UINT32 textPosition,
  OUT WCHAR const** textString,
  OUT UINT32* textLength
) throw()
{
  if (textPosition == 0 || textPosition > textLength_)
  {
    *textString = NULL;
    *textLength = 0;
  }
  else
  {
    *textString = &text_[0];
    *textLength = textPosition - 0; // text length is valid from current position backward
  }
  return S_OK;
}

DWRITE_READING_DIRECTION STDMETHODCALLTYPE DWriteTextAnalysisSource::GetParagraphReadingDirection() throw()
{
  return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
}

IFACEMETHODIMP DWriteTextAnalysisSource::GetLocaleName(
  UINT32 textPosition,
  OUT UINT32* textLength,
  OUT WCHAR const** localeName
) throw()
{
  *localeName = localeName_;
  *textLength = textLength_ - textPosition;

  return S_OK;
}


IFACEMETHODIMP DWriteTextAnalysisSource::GetNumberSubstitution(
  UINT32 textPosition,
  OUT UINT32* textLength,
  OUT IDWriteNumberSubstitution** numberSubstitution
) throw()
{

  return E_NOINTERFACE;
}

HRESULT STDMETHODCALLTYPE DWriteTextAnalysisSource::QueryInterface(
  REFIID riid,
  void** ppvObject)
{
  *ppvObject = NULL;

  if (riid == __uuidof(IDWriteTextAnalysisSource) ||
    riid == __uuidof(IUnknown))
  {
    AddRef();
    *ppvObject = this;
    return S_OK;
  }

  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE DWriteTextAnalysisSource::AddRef()
{
  return InterlockedIncrement(&m_refs);
}

ULONG STDMETHODCALLTYPE DWriteTextAnalysisSource::Release()
{
  LONG refs = InterlockedDecrement(&m_refs);
  if (refs == 0)
    delete this;

  return refs;
}