#include "utils.h"

#include <windows.h>
#include <cwctype>

std::wstring toWide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.length(),
                                  nullptr, 0);
    std::wstring result(len, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.length(), &result[0],
                        len);
    return result;
}

std::string toUtf8(const std::wstring& str) {
    if (str.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, str.c_str(), (int)str.length(),
                                  nullptr, 0, nullptr, nullptr);
    std::string result(len, 0);
    WideCharToMultiByte(CP_UTF8, 0, str.c_str(), (int)str.length(), &result[0],
                        len, nullptr, nullptr);
    return result;
}

std::vector<uint32_t> buildUtf8OffsetTable(std::string_view utf8,
                                            std::wstring_view wide) {
    std::vector<uint32_t> table(wide.size() + 1, 0);
    size_t b = 0, w = 0;
    while (w < wide.size() && b < utf8.size()) {
        table[w] = (uint32_t)b;
        const unsigned char c = static_cast<unsigned char>(utf8[b]);
        size_t advance = 1;
        if (c >= 0xF0) advance = 4;
        else if (c >= 0xE0) advance = 3;
        else if (c >= 0xC0) advance = 2;
        w += (advance == 4 && w + 1 < table.size()) ? 2 : 1;
        b += advance;
    }
    while (w < table.size()) table[w++] = (uint32_t)b;
    return table;
}

float measureText(MarkdownContext& ctx, const std::wstring& text,
                  IDWriteTextFormat* format) {
    IDWriteTextLayout* layout = nullptr;
    ctx.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.length(),
                                        format, 10000.0f, 100.0f, &layout);
    if (!layout) return 0;

    DWRITE_TEXT_METRICS metrics;
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics.widthIncludingTrailingWhitespace;
}

bool isWordBoundary(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' ||
           c == L'.' || c == L',' || c == L';' || c == L':' ||
           c == L'!' || c == L'?' || c == L'"' || c == L'\'' ||
           c == L'(' || c == L')' || c == L'[' || c == L']' ||
           c == L'{' || c == L'}' || c == L'<' || c == L'>' ||
           c == L'/' || c == L'\\' || c == L'-' || c == L'=' ||
           c == L'+' || c == L'*' || c == L'&' || c == L'|';
}

std::string slugifyHeading(const std::wstring& text) {
    std::wstring filtered;
    filtered.reserve(text.size());
    auto isWidePunct = [](wchar_t c) {
        return (c >= 0x2000 && c <= 0x206F) ||
               (c >= 0x3000 && c <= 0x303F) ||
               (c >= 0xFE30 && c <= 0xFE4F) ||
               (c >= 0xFF00 && c <= 0xFF0F) ||
               (c >= 0xFF1A && c <= 0xFF20) ||
               (c >= 0xFF3B && c <= 0xFF40) ||
               (c >= 0xFF5B && c <= 0xFF65);
    };
    for (wchar_t c : text) {
        if (c >= 0x80) {
            if (!isWidePunct(c)) filtered += c;
        } else if (iswalnum(c)) {
            filtered += towlower(c);
        } else if (c == L' ') {
            filtered += L'-';
        } else if (c == L'-' || c == L'_') {
            filtered += c;
        }
    }
    if (filtered.empty()) return {};

    int len = WideCharToMultiByte(CP_UTF8, 0, filtered.c_str(),
                                  (int)filtered.size(), nullptr, 0, nullptr,
                                  nullptr);
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, filtered.c_str(), (int)filtered.size(),
                        &out[0], len, nullptr, nullptr);
    return out;
}
