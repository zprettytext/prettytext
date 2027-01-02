#ifndef PRETTYTEXT_MARKDOWN_UTILS_H
#define PRETTYTEXT_MARKDOWN_UTILS_H

#include "MarkdownContext.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// UTF-8 -> wide (the document text is UTF-8; DirectWrite wants UTF-16).
std::wstring toWide(const std::string& str);

// UTF-16 -> UTF-8 (clipboard / round-trip boundary).
std::string toUtf8(const std::wstring& str);

// table[i] = UTF-8 byte offset of UTF-16 code unit i, table[wide.size()] =
// total UTF-8 length. Built from a (utf8, wide) pair that decodes together.
std::vector<uint32_t> buildUtf8OffsetTable(std::string_view utf8,
                                            std::wstring_view wide);

// Measure text width using a throwaway DirectWrite layout.
float measureText(MarkdownContext& ctx, const std::wstring& text,
                  IDWriteTextFormat* format);

// GitHub-style heading slug, used for anchor links.
std::string slugifyHeading(const std::wstring& text);

// Word-boundary predicate shared by double-click word selection.
bool isWordBoundary(wchar_t c);

#endif // PRETTYTEXT_MARKDOWN_UTILS_H
