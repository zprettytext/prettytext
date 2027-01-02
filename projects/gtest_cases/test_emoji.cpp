#include "pch.h"
#include <dwrite.h>
#include <dwrite_3.h>
#include <wrl.h>
#include <iostream>
#include <vector>
#include <string>
#pragma comment(lib, "dwrite.lib")

using Microsoft::WRL::ComPtr;

// -------------------------------
// 1. 自定义 Sink，实现 IDWriteTextAnalysisSink
// -------------------------------
class TextAnalysisSink : public IDWriteTextAnalysisSink
{
public:
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }
  ULONG STDMETHODCALLTYPE Release() override
  {
    ULONG newCount = --refCount_;
    if (newCount == 0)
      delete this;
    return newCount;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override
  {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSink)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
  }

  // 新版 SDK 需要实现 SetScriptAnalysis
  HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32 textPosition, UINT32 textLength,
    const DWRITE_SCRIPT_ANALYSIS *scriptAnalysis) override
  {
    std::wcout << L"ScriptAnalysis at pos " << textPosition << L", length " << textLength << L" -> script ID: "
               << scriptAnalysis->script << L", shapes: " << scriptAnalysis->shapes << std::endl;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, const DWRITE_LINE_BREAKPOINT *) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32, UINT32, UINT8, UINT8) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution *) override
  {
    return E_NOTIMPL;
  }

private:
  ULONG refCount_ = 1;
};

// -------------------------------
// 2. 自定义 Source，实现 IDWriteTextAnalysisSource
// -------------------------------
class TextAnalysisSource : public IDWriteTextAnalysisSource
{
public:
  TextAnalysisSource(const std::wstring &text) : text_(text) {}

  ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }
  ULONG STDMETHODCALLTYPE Release() override
  {
    ULONG newCount = --refCount_;
    if (newCount == 0)
      delete this;
    return newCount;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override
  {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource)) {
      *ppvObject = this;
      AddRef();
      return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
  }

  HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 textPosition, WCHAR const **textString,
    UINT32 *textLength) override
  {
    if (textPosition >= text_.size()) {
      *textString = nullptr;
      *textLength = 0;
      return S_OK;
    }
    *textString = text_.c_str() + textPosition;
    *textLength = static_cast<UINT32>(text_.size() - textPosition);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 textPosition, WCHAR const **textString,
    UINT32 *textLength) override
  {
    if (textPosition == 0 || textPosition > text_.size()) {
      *textString = nullptr;
      *textLength = 0;
      return S_OK;
    }
    *textString = text_.c_str();
    *textLength = textPosition;
    return S_OK;
  }

  DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override
  {
    return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
  }

  HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32 *textLength, WCHAR const **localeName) override
  {
    static const WCHAR locale[] = L"en-us";
    *localeName                 = locale;
    *textLength                 = ARRAYSIZE(locale) - 1;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32 *textLength,
    IDWriteNumberSubstitution **numberSubstitution) override
  {
    *textLength         = 0;
    *numberSubstitution = nullptr;
    return S_OK;
  }

private:
  std::wstring text_;
  ULONG refCount_ = 1;
};

// -------------------------------
// 3. 测试函数
// -------------------------------
int test_emoji()
{
  std::locale::global(std::locale(""));

  HRESULT hr = S_OK;

  // 1) 创建 DirectWrite 工厂
  ComPtr<IDWriteFactory> factory;
  hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
    reinterpret_cast<IUnknown **>(factory.GetAddressOf()));
  if (FAILED(hr)) {
    std::wcerr << L"DWriteCreateFactory failed: " << hr << std::endl;
    return -1;
  }

  // 2) 获取系统字体集合
  ComPtr<IDWriteFontCollection> fontCollection;
  hr = factory->GetSystemFontCollection(&fontCollection);
  if (FAILED(hr)) {
    std::wcerr << L"GetSystemFontCollection failed: " << hr << std::endl;
    return -1;
  }

  // 3) 选择字体族 Segoe UI Emoji
  UINT32 familyIndex = 0;
  BOOL exists        = FALSE;
  hr                 = fontCollection->FindFamilyName(L"Segoe UI Emoji", &familyIndex, &exists);
  if (FAILED(hr) || !exists) {
    std::wcerr << L"Segoe UI Emoji not found." << std::endl;
    return -1;
  }

  ComPtr<IDWriteFontFamily> fontFamily;
  hr = fontCollection->GetFontFamily(familyIndex, &fontFamily);
  if (FAILED(hr)) {
    std::wcerr << L"GetFontFamily failed: " << hr << std::endl;
    return -1;
  }

  ComPtr<IDWriteFont> font;
  hr = fontFamily->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
    DWRITE_FONT_STYLE_NORMAL, &font);
  if (FAILED(hr)) {
    std::wcerr << L"GetFirstMatchingFont failed: " << hr << std::endl;
    return -1;
  }

  ComPtr<IDWriteFontFace> fontFace;
  hr = font->CreateFontFace(&fontFace);
  if (FAILED(hr)) {
    std::wcerr << L"CreateFontFace failed: " << hr << std::endl;
    return -1;
  }

  // 4) 创建 TextAnalyzer
  ComPtr<IDWriteTextAnalyzer> analyzer;
  hr = factory->CreateTextAnalyzer(&analyzer);
  if (FAILED(hr)) {
    std::wcerr << L"CreateTextAnalyzer failed: " << hr << std::endl;
    return -1;
  }

  // 5) 测试文本
  std::wstring text = L"Hello 👩\x200D\x2764\xFE0F\x200D👨 World";
  UINT32 textLength = static_cast<UINT32>(text.size());

  std::wcout << L"Input text: " << text << std::endl;

  // 6) 创建 Source + Sink
  ComPtr<IDWriteTextAnalysisSource> source;
  source.Attach(new TextAnalysisSource(text));

  ComPtr<IDWriteTextAnalysisSink> sink;
  sink.Attach(new TextAnalysisSink());

  // 7) AnalyzeScript
  DWRITE_SCRIPT_ANALYSIS scriptAnalysis = {};
  hr                                    = analyzer->AnalyzeScript(source.Get(), 0, textLength, sink.Get());
  if (FAILED(hr)) {
    std::wcerr << L"AnalyzeScript failed: " << hr << std::endl;
    return -1;
  }

  // 8) 准备 GetGlyphs 缓冲区
  std::vector<UINT16> clusterMap(textLength);
  std::vector<DWRITE_SHAPING_TEXT_PROPERTIES> textProps(textLength);

  UINT32 maxGlyphCount = textLength * 4 + 16;
  std::vector<UINT16> glyphIndices(maxGlyphCount);
  std::vector<DWRITE_SHAPING_GLYPH_PROPERTIES> glyphProps(maxGlyphCount);
  UINT32 actualGlyphCount = 0;

  hr = analyzer->GetGlyphs(text.c_str(), textLength, fontFace.Get(), FALSE, FALSE, &scriptAnalysis, nullptr,
    nullptr, nullptr, nullptr, 0, maxGlyphCount, clusterMap.data(), textProps.data(), glyphIndices.data(),
    glyphProps.data(), &actualGlyphCount);

  if (FAILED(hr)) {
    std::wcerr << L"GetGlyphs failed: " << hr << std::endl;
    return -1;
  }
  std::wcout << L"GetGlyphs OK, actualGlyphCount=" << actualGlyphCount << std::endl;

  // 9) GetGlyphPlacements
  std::vector<FLOAT> glyphAdvances(actualGlyphCount);
  std::vector<DWRITE_GLYPH_OFFSET> glyphOffsets(actualGlyphCount);

  hr = analyzer->GetGlyphPlacements(text.c_str(), clusterMap.data(), textProps.data(), textLength,
    glyphIndices.data(), glyphProps.data(), actualGlyphCount, fontFace.Get(), 32.0f, FALSE, FALSE,
    &scriptAnalysis, nullptr, nullptr, nullptr, 0, glyphAdvances.data(), glyphOffsets.data());

  if (FAILED(hr)) {
    std::wcerr << L"GetGlyphPlacements failed: " << hr << std::endl;
    return -1;
  }

  std::wcout << L"GetGlyphPlacements OK." << std::endl;
  for (UINT32 i = 0; i < actualGlyphCount; ++i) {
    std::wcout << L"glyph[" << i << L"] id=" << glyphIndices[i] << L", advance=" << glyphAdvances[i]
               << L", offset=(" << glyphOffsets[i].advanceOffset << L"," << glyphOffsets[i].ascenderOffset
               << L")" << std::endl;
  }

  return 0;
}



TEST(TestTextEmoji01, TestTextEmoji)
{
  test_emoji();
}
