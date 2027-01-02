#include "stdafx.h"
#include <shlwapi.h>
#include "EditorModelUtils.h"
#include "thirdparty/compact_enc.h"
#include <climits>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#include <intrin.h>
#endif


namespace editor_model
{
std::wstring GetFileInfoCodepageName(int incodePage)
{
  std::wstring ret;
  if (incodePage < 0)
    return ret;

  switch (incodePage) {
  case FILE_ENCODE_ANSI: ret = L"ANSI"; break;
  case FILE_ENCODE_SHIFT_JIS: ret = L"Shift_JIS"; break;
  case FILE_ENCODE_GB18030: ret = L"GB18030"; break;
  case FILE_ENCODE_UTF8: ret = L"UTF-8"; break;
  case FILE_ENCODE_UTF16BE: ret = L"UTF-16-BE"; break;
  case FILE_ENCODE_UTF16LE: ret = L"UTF-16-LE"; break;
  case FILE_ENCODE_UTF32BE: ret = L"UTF-32-BE"; break;
  case FILE_ENCODE_UTF32LE: ret = L"UTF-32-LE"; break;

  default: {
    CPINFOEX info = {0};
    if (GetCPInfoEx(incodePage, 0, &info)) {
      ret = info.CodePageName;
    }
  }
  }
  return ret;
}

static FileBom bom_type[] =
{
   {FILE_ENCODE_UTF8,3,   "\xEF\xBB\xBF"}
  ,{FILE_ENCODE_UTF16BE,2,"\xFE\xFF"}
  ,{FILE_ENCODE_UTF16LE,2,"\xFF\xFE"}
  ,{FILE_ENCODE_UTF32BE,4,"\x00\x00\xFE\xFF"}
  ,{FILE_ENCODE_UTF32LE,4,"\xFE\xFF\x00\x00"}
  ,{FILE_ENCODE_GB18030,4,"\x84\x31\x95\x33"}
};

int GetFileBomLen(const char* fileData, int len)
{
    if (nullptr == fileData || len <= 0)
    {
        return 0;
    }

    for (auto& i : bom_type) {
        if (len >= i.len && 0 == memcmp(fileData, i.bom, i.len)) {
            return i.len;
        }
    }

    return 0;
}

int WriteFileBom(HANDLE hFile, int codePage)
{
  DWORD dwSize = 0;
  for (auto & i : bom_type) {
    if (codePage == i.codePage) {
      WriteFile(hFile, i.bom, i.len, &dwSize, nullptr);
    }
  }

  return 0;
}

int GetCodePageByFileBom(HANDLE hFile,int &codePage)
{
  if (!hFile)
    return 0;

  FileBom *p     = nullptr;
  char buffer[4] = {0};
  DWORD dwRead   = 0;

  if (!::ReadFile(hFile, buffer, 4, &dwRead, nullptr))
    return 0;

  for (auto & i : bom_type) {
    if (dwRead >= i.len && (memcmp(i.bom, buffer, i.len) == 0)) {
      p = &i;
      break;
    }
  }

  if (p) {
    codePage = p->codePage;
    return p->len;
  }
  return 0;
}

bool IsCodepageHasBom(int codePage)
{
  bool ret = false;

  for (auto & i : bom_type) {
    if (i.codePage == codePage) {
      ret = true;
      break;
    }
  }

  return ret;
}


void CheckUtf8CodeScalar(unsigned char *input, int len)
{
    if (len <= 0)
    {
        return;
    }

    unsigned char *text = input;

    for (int i = 0; i < len; i++) {
        if (text[i] < 0x80) {
            continue;
        }

        else if ((text[i] & 0xE0) == 0xC0) {
            if (i + 1 >= len || (text[i + 1] & 0xC0) != 0x80) {
                text[i] = 0x3f;
            }
            else {
                i++; 
            }
        }

        else if ((text[i] & 0xF0) == 0xE0) {
            if (i + 2 >= len || (text[i + 1] & 0xC0) != 0x80 || (text[i + 2] & 0xC0) != 0x80) {
                text[i] = 0x3f;
            }
            else {
                i += 2; 
            }
        }

        else if ((text[i] & 0xF8) == 0xF0) {
            if (i + 3 >= len || (text[i + 1] & 0xC0) != 0x80 || (text[i + 2] & 0xC0) != 0x80
                || (text[i + 3] & 0xC0) != 0x80) {
                text[i] = 0x3f;
            }
            else {
                i += 3; 
            }
        }

        else if ((text[i] & 0xFC) == 0xF8) {
            if (i + 4 >= len || (text[i + 1] & 0xC0) != 0x80 || (text[i + 2] & 0xC0) != 0x80
                || (text[i + 3] & 0xC0) != 0x80 || (text[i + 4] & 0xC0) != 0x80) {
                text[i] = 0x3f;
            }
            else {
                i += 4; 
            }
        }

        else if ((text[i] & 0xFE) == 0xFC) { // 修正了掩码，6 字节头部应为 1111110x
            if (i + 5 >= len || (text[i + 1] & 0xC0) != 0x80 || (text[i + 2] & 0xC0) != 0x80
                || (text[i + 3] & 0xC0) != 0x80 || (text[i + 4] & 0xC0) != 0x80
                || (text[i + 5] & 0xC0) != 0x80) {
                text[i] = 0x3f;
            }
            else {
                i += 5; 
            }
        }

        else {
            text[i] = 0x3f;
        }
    }
}



#if defined(__AVX2__)
namespace
{
// Expected continuation bits for one block: the leads inside the block shifted
// up, plus the bits the previous block's leads run over into this one.
uint32_t Utf8ExpectedMask(uint32_t lead, uint32_t prevLead, int shift)
{
  return (lead << shift) | (prevLead >> (32 - shift));
}

bool Utf8SpecialOk(unsigned char lead, unsigned char next)
{
  switch (lead) {
  case 0xE0: return next >= 0xA0;
  case 0xED: return next <= 0x9F;
  case 0xF0: return next >= 0x90;
  case 0xF4: return next <= 0x8F;
  default:   return true;
  }
}

// Strict RFC 3629 check over a whole buffer. It rejects everything the byte loop
// would rewrite, and may reject more (overlongs, surrogates, five and six byte
// sequences); the caller falls back to the byte loop on any rejection, so a
// false negative only costs speed and never changes the repaired bytes.
//
// When `hasCr`/`hasLf` are given, the newline bytes are collected in the same pass
// (the block is already loaded), which saves the caller a full scan of its own.
// They are only written when the function returns true: a rejected buffer stops
// at the first bad block, so the caller scans for them again.
bool IsValidUtf8Avx2(const unsigned char* data, int len, bool* hasCr, bool* hasLf)
{
  const __m256i m80 = _mm256_set1_epi8((char)0x80);
  const __m256i mc0 = _mm256_set1_epi8((char)0xC0);
  const __m256i c2  = _mm256_set1_epi8((char)0xC2);
  const __m256i df  = _mm256_set1_epi8((char)0xDF);
  const __m256i e0  = _mm256_set1_epi8((char)0xE0);
  const __m256i ed  = _mm256_set1_epi8((char)0xED);
  const __m256i ef  = _mm256_set1_epi8((char)0xEF);
  const __m256i f0  = _mm256_set1_epi8((char)0xF0);
  const __m256i f4  = _mm256_set1_epi8((char)0xF4);
  const __m256i a0  = _mm256_set1_epi8((char)0xA0);
  const __m256i n9f = _mm256_set1_epi8((char)0x9F);
  const __m256i n8f = _mm256_set1_epi8((char)0x8F);
  const __m256i n90 = _mm256_set1_epi8((char)0x90);

  uint32_t prevLead2   = 0;
  uint32_t prevLead3   = 0;
  uint32_t prevLead4   = 0;
  int      prevSpecial = -1;   // last byte of the previous block, when it needs the next one

  const bool     wantNewlines = (nullptr != hasCr) || (nullptr != hasLf);
  const __m256i  crChar       = _mm256_set1_epi8('\r');
  const __m256i  lfChar       = _mm256_set1_epi8('\n');
  uint32_t       crSeen       = 0;
  uint32_t       lfSeen       = 0;

  int i = 0;
  for (; i + 32 <= len; i += 32) {
    const __m256i  v      = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + i));
    const uint32_t high   = static_cast<uint32_t>(_mm256_movemask_epi8(v));

    if (wantNewlines) {
      crSeen |= static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, crChar)));
      lfSeen |= static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, lfChar)));
    }

    // Pure ASCII blocks are the common case in source files: nothing to decode.
    if (0 == high) {
      if (prevSpecial >= 0) {
        if (!Utf8SpecialOk(static_cast<unsigned char>(prevSpecial), data[i])) {
          return false;
        }
        prevSpecial = -1;
      }
      prevLead2 = 0;
      prevLead3 = 0;
      prevLead4 = 0;
      continue;
    }

    const uint32_t ascii  = ~high;
    const uint32_t cont   = static_cast<uint32_t>(
        _mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_and_si256(v, mc0), m80)));
    const uint32_t lead2  = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_and_si256(
        _mm256_cmpeq_epi8(_mm256_max_epu8(v, c2), v),
        _mm256_cmpeq_epi8(_mm256_min_epu8(v, df), v))));
    const uint32_t lead3  = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_and_si256(
        _mm256_cmpeq_epi8(_mm256_max_epu8(v, e0), v),
        _mm256_cmpeq_epi8(_mm256_min_epu8(v, ef), v))));
    const uint32_t lead4  = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_and_si256(
        _mm256_cmpeq_epi8(_mm256_max_epu8(v, f0), v),
        _mm256_cmpeq_epi8(_mm256_min_epu8(v, f4), v))));

    // 0xC0, 0xC1, 0xF5..0xFF: not something the fast path accepts.
    if (0 != (~(ascii | cont | lead2 | lead3 | lead4))) {
      return false;
    }

    const uint32_t expected = Utf8ExpectedMask(lead2, prevLead2, 1)
                            | Utf8ExpectedMask(lead3, prevLead3, 1)
                            | Utf8ExpectedMask(lead3, prevLead3, 2)
                            | Utf8ExpectedMask(lead4, prevLead4, 1)
                            | Utf8ExpectedMask(lead4, prevLead4, 2)
                            | Utf8ExpectedMask(lead4, prevLead4, 3);
    if (expected != cont) {
      return false;
    }

    prevLead2 = lead2;
    prevLead3 = lead3;
    prevLead4 = lead4;

    // E0, ED, F0 and F4 constrain the byte after them. The byte at position 31
    // is checked at the start of the next block instead.
    const __m256i next = _mm256_alignr_epi8(_mm256_permute2x128_si256(v, v, 0x81), v, 1);
    const __m256i bad = _mm256_or_si256(
        _mm256_or_si256(
            _mm256_and_si256(_mm256_cmpeq_epi8(v, e0),
                             _mm256_cmpeq_epi8(_mm256_min_epu8(next, n9f), next)),
            _mm256_and_si256(_mm256_cmpeq_epi8(v, ed),
                             _mm256_cmpeq_epi8(_mm256_max_epu8(next, a0), next))),
        _mm256_or_si256(
            _mm256_and_si256(_mm256_cmpeq_epi8(v, f0),
                             _mm256_cmpeq_epi8(_mm256_min_epu8(next, n8f), next)),
            _mm256_and_si256(_mm256_cmpeq_epi8(v, f4),
                             _mm256_cmpeq_epi8(_mm256_max_epu8(next, n90), next))));
    if (0 != (static_cast<uint32_t>(_mm256_movemask_epi8(bad)) & 0x7FFFFFFFu)) {
      return false;
    }

    if (prevSpecial >= 0) {
      if (!Utf8SpecialOk(static_cast<unsigned char>(prevSpecial), data[i])) {
        return false;
      }
      prevSpecial = -1;
    }
    const unsigned char last = data[i + 31];
    if (last == 0xE0 || last == 0xED || last == 0xF0 || last == 0xF4) {
      prevSpecial = last;
    }
  }

  if (prevSpecial >= 0) {
    return false;   // the last block ended on a lead that needs a byte we do not have
  }

  // Everything past the vector loop is scanned once for the newline bytes below.
  const int tailStart = i;

  // A lead in the last three bytes of the final block still owes continuation
  // bytes the block could not hold. Those bits were shifted out of the block mask
  // and are only ever compared against a following block, so a sequence cut by
  // the end of the buffer used to look valid. Hand that one sequence back to the
  // byte loop: rewinding to its lead keeps the rest of the buffer vectorised.
  if (0 != ((prevLead2 >> 31) | (prevLead3 >> 30) | (prevLead4 >> 29))) {
    for (int back = 1; back <= 3 && i - back >= 0; ++back) {
      if ((data[i - back] & 0xC0) != 0x80) {
        i -= back;
        break;
      }
    }
  }

  if (i < len && (data[i] & 0xC0) == 0x80) {
    return false;   // a sequence straddles the vector loop and the tail
  }

  while (i < len) {
    const unsigned char c = data[i];
    if (c < 0x80) {
      ++i;
      continue;
    }

    int           need = 0;
    unsigned char lo   = 0x80;
    unsigned char hi   = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) {
      need = 1;
    } else if (c == 0xE0) {
      need = 2;
      lo   = 0xA0;
    } else if (c == 0xED) {
      need = 2;
      hi   = 0x9F;
    } else if (c >= 0xE1 && c <= 0xEF) {
      need = 2;
    } else if (c == 0xF0) {
      need = 3;
      lo   = 0x90;
    } else if (c == 0xF4) {
      need = 3;
      hi   = 0x8F;
    } else if (c >= 0xF1 && c <= 0xF3) {
      need = 3;
    } else {
      return false;
    }

    if (i + need >= len) {
      return false;
    }
    if (data[i + 1] < lo || data[i + 1] > hi) {
      return false;
    }
    for (int k = 2; k <= need; ++k) {
      if ((data[i + k] & 0xC0) != 0x80) {
        return false;
      }
    }
    i += need + 1;
  }

  if (wantNewlines) {
    // The tail holds only ASCII or complete sequences, so a plain scan is exact.
    for (int k = tailStart; k < len; ++k) {
      if ('\r' == data[k]) {
        crSeen = 1;
      } else if ('\n' == data[k]) {
        lfSeen = 1;
      }
    }
    if (hasCr) {
      *hasCr = (0 != crSeen);
    }
    if (hasLf) {
      *hasLf = (0 != lfSeen);
    }
  }
  return true;
}
}  // namespace
#endif

namespace
{
// Reports whether the buffer holds any CR and any LF in one pass. Used when the
// vectorized validator rejected the input, and by builds without AVX2.
void ScanNewlineBytes(const unsigned char* data, int len, bool& hasCr, bool& hasLf)
{
  hasCr = false;
  hasLf = false;
#if defined(__AVX2__)
  const __m256i crChar = _mm256_set1_epi8('\r');
  const __m256i lfChar = _mm256_set1_epi8('\n');
  int i = 0;
  for (; i + 32 <= len; i += 32) {
    const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + i));
    if (0 != _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, crChar))) {
      hasCr = true;
      return;
    }
    if (!hasLf && 0 != _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, lfChar))) {
      hasLf = true;
    }
  }
  for (; i < len; ++i) {
    if ('\r' == data[i]) {
      hasCr = true;
      return;
    }
    if ('\n' == data[i]) {
      hasLf = true;
    }
  }
#else
  hasCr = (nullptr != memchr(data, '\r', static_cast<size_t>(len)));
  hasLf = (nullptr != memchr(data, '\n', static_cast<size_t>(len)));
#endif
}
}  // namespace

bool CheckUtf8AndNewlines(const unsigned char* input, int len, bool& hasCr, bool& hasLf)
{
  hasCr = false;
  hasLf = false;
#if defined(__AVX2__)
  if (IsValidUtf8Avx2(input, len, &hasCr, &hasLf)) {
    return true;
  }
  // Rejected: the accumulators stopped at the first bad block, so the newline
  // bytes are collected again. Repairing invalid content is the rare case.
  ScanNewlineBytes(input, len, hasCr, hasLf);
  return false;
#else
  ScanNewlineBytes(input, len, hasCr, hasLf);
  return false;   // no vectorized validator: the scalar repair runs unconditionally
#endif
}

void CheckUtf8Code(unsigned char* input, int len)
{
#if defined(__AVX2__)
  // Valid input needs no repair, and a repair only rewrites bytes the strict
  // check above rejects, so returning early keeps the result identical.
  if (IsValidUtf8Avx2(input, len, nullptr, nullptr)) {
    return;
  }
#endif
  CheckUtf8CodeScalar(input, len);
}

void ConvertToUft8(int codePage, PrettyBuffer &buffer)
{
  if (FILE_ENCODE_UTF8 == codePage) {
    CheckUtf8Code((unsigned char*)buffer.CharData(), buffer.Size());
    return;
  }

  ZwEncoder encoder;
  switch (codePage) {
  case FILE_ENCODE_UTF16BE:
  case FILE_ENCODE_UTF16LE: encoder.UnicodeToUtf8((wchar_t *)buffer.CharData(), buffer.Size() / 2); break;

  default:
    if (codePage >= 0 && codePage < 65536) {
      encoder.AnsiToUtf8(buffer.CharData(), buffer.Size(), codePage);
    }
    break;
  }

  if (encoder.GetEncoderDataLength() > 0) {
    buffer.SetOwnerBuffer(encoder.ExchangeData(), encoder.GetEncoderDataLength());
  }
}

namespace
{
// compact_enc_det only recognizes UTF-16/32 through a BOM (it stores that in
// bom_hint), so BOM-less text falls through to a single byte code page and every
// character keeps its zero byte. Sample the head of the buffer and look at where
// the zeros sit instead.
int DetectWideEncoding(const char *buffer, int len)
{
  constexpr int kSampleBytes = 64 * 1024;

  const int sample = (len < kSampleBytes) ? (len & ~3) : kSampleBytes;
  if (sample < 16) {
    return FILE_ENCODE_NONE;
  }

  const unsigned char *data = reinterpret_cast<const unsigned char *>(buffer);
  const int            units = sample / 4;
  int zeros[4] = { 0, 0, 0, 0 };
  for (int i = 0; i < units; ++i) {
    for (int p = 0; p < 4; ++p) {
      if (0 == data[i * 4 + p]) {
        ++zeros[p];
      }
    }
  }

  const auto mostlyZero = [units](int count) { return count >= units * 9 / 10; };
  const auto mostlyData = [units](int count) { return count <= units / 10; };

  // UTF-16LE keeps the high byte, zero for the Latin range, in every second
  // byte; UTF-16BE does the same in the first byte of each pair.
  if (mostlyZero(zeros[1]) && mostlyZero(zeros[3]) && mostlyData(zeros[0]) && mostlyData(zeros[2])) {
    return FILE_ENCODE_UTF16LE;
  }
  if (mostlyZero(zeros[0]) && mostlyZero(zeros[2]) && mostlyData(zeros[1]) && mostlyData(zeros[3])) {
    return FILE_ENCODE_UTF16BE;
  }
  return FILE_ENCODE_NONE;
}

constexpr int kConvertChunkBytes = 256 * 1024;

// A cut after a byte that can only be a character on its own is always safe: in the
// code pages decoded here the trail byte of a two byte character starts at 0x40, and
// the GB18030 four byte form only uses 0x30-0x39 inside it. A line ending is part of
// that set, so a text document still cuts at the end of its lines.
bool IsCharBoundaryByte(unsigned char b)
{
  return b < 0x30 || (b >= 0x3A && b < 0x40);
}

// End of the next chunk of [offset, len), cut after such a byte so the boundary cannot
// split a multi byte character. A window without one (a wall of CJK, no punctuation)
// falls back to the next line ending, and only a document with neither is converted in
// one go: that costs memory only for a file that is a single such line.
int ChunkEnd(const char *data, int offset, int len)
{
  if (len - offset <= kConvertChunkBytes) {
    return len;
  }

  const int limit = offset + kConvertChunkBytes;
  for (int cut = limit; cut > offset; --cut) {
    if (IsCharBoundaryByte(static_cast<unsigned char>(data[cut - 1]))) {
      return cut;
    }
  }

  // No such byte in the window: still prefer the next line ending, and only then take
  // the rest of the content.
  const void *newline = memchr(data + limit, '\n', static_cast<size_t>(len - limit));
  if (nullptr == newline) {
    return len;
  }
  return static_cast<int>(static_cast<const char *>(newline) - data) + 1;
}
}  // namespace

int ConvertToUtf8(int codePage, const char *data, int len, const std::function<char *(int)> &sink)
{
  if (nullptr == data || len <= 0 || !sink) {
    return -1;
  }

  if (FILE_ENCODE_UTF8 == codePage) {
    char *dst = sink(len);
    if (nullptr == dst) {
      return -1;
    }
    memcpy(dst, data, len);
    // Repair the same bytes the buffered path repairs, so both spellings of a
    // UTF-8 file end up with identical content.
    CheckUtf8Code(reinterpret_cast<unsigned char *>(dst), len);
    return len;
  }

  if (FILE_ENCODE_UTF16LE == codePage || FILE_ENCODE_UTF16BE == codePage) {
    const auto *wide  = reinterpret_cast<const wchar_t *>(data);
    const int   chars = len / 2;
    const int   bytes = ::WideCharToMultiByte(CP_UTF8, 0, wide, chars, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) {
      return -1;
    }
    char *dst = sink(bytes);
    if (nullptr == dst) {
      return -1;
    }
    if (bytes != ::WideCharToMultiByte(CP_UTF8, 0, wide, chars, dst, bytes, nullptr, nullptr)) {
      return -1;
    }
    return bytes;
  }

  if (codePage < 0 || codePage >= 65536) {
    return -1;
  }

  // Single and double byte pages: decode one chunk to wide characters and encode
  // it straight into the destination, so neither the wide form of the whole
  // document nor the converted text is held on the heap. A source byte expands to
  // at most three UTF-8 bytes, which bounds a second attempt when the first guess
  // for a page of mostly single byte characters turns out to be too small.
  const auto clampCapacity = [](int64_t capacity) {
    return (capacity > INT_MAX) ? INT_MAX : static_cast<int>(capacity);
  };
  const int maxCapacity = clampCapacity(static_cast<int64_t>(len) * 3 + 16);
  for (int attempt = 0; attempt < 2; ++attempt) {
    const int capacity = (0 == attempt)
        ? clampCapacity(static_cast<int64_t>(len) + len / 2 + 16)
        : maxCapacity;
    char     *dst      = sink(capacity);
    if (nullptr == dst) {
      return -1;
    }

    std::vector<wchar_t> wide;
    int                  written  = 0;
    bool                 tooSmall = false;
    for (int offset = 0; offset < len;) {
      const int chunkEnd = ChunkEnd(data, offset, len);
      const int srcLen   = chunkEnd - offset;
      if (static_cast<int>(wide.size()) < srcLen) {
        wide.resize(static_cast<size_t>(srcLen));
      }

      const int chars = ::MultiByteToWideChar(static_cast<UINT>(codePage), 0, data + offset, srcLen,
                                              wide.data(), static_cast<int>(wide.size()));
      if (chars <= 0) {
        return -1;
      }

      const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), chars, dst + written,
                                              capacity - written, nullptr, nullptr);
      if (bytes <= 0) {
        if (ERROR_INSUFFICIENT_BUFFER != GetLastError()) {
          return -1;
        }
        tooSmall = true;
        break;
      }
      written += bytes;
      offset = chunkEnd;
    }

    if (!tooSmall) {
      return written;
    }
  }
  return -1;
}

int DetectFileEncode(const char *buffer, int len)
{
  if (len <= 0)
    return FILE_ENCODE_UTF8;

  const int wide = DetectWideEncoding(buffer, len);
  if (FILE_ENCODE_NONE != wide) {
    return wide;
  }

  int ret = FILE_ENCODE_UTF8;
  bool is_reliable;
  int bytes_consumed;
  Encoding encoding = CompactEncDet::DetectEncoding(buffer, len, nullptr, nullptr, nullptr, UNKNOWN_ENCODING,
    UNKNOWN_LANGUAGE, CompactEncDet::WEB_CORPUS, false, &bytes_consumed, &is_reliable);

  switch (encoding) {
  case JAPANESE_EUC_JP:
  case JAPANESE_SHIFT_JIS:
  case JAPANESE_JIS:
  case JAPANESE_CP932: ret = FILE_ENCODE_SHIFT_JIS; break;
  case CHINESE_BIG5:
  case CHINESE_GB:
  case CHINESE_EUC_CN:
  case CHINESE_BIG5_CP950:
  case CHINESE_EUC_DEC:
  case CHINESE_CNS:
  case GBK:
  case GB18030: ret = FILE_ENCODE_GB18030; break;
  case Encoding::UTF8:
  case ASCII_7BIT: ret = FILE_ENCODE_UTF8; break;
  case Encoding::UTF16BE: ret = FILE_ENCODE_UTF16BE; break;
  case Encoding::UTF16LE: ret = FILE_ENCODE_UTF16LE; break;
  case Encoding::UTF32BE: ret = FILE_ENCODE_UTF32BE; break;
  case Encoding::UTF32LE: ret = FILE_ENCODE_UTF32LE; break;
  default: break;
  }

  return ret;
}

typedef struct _tagFileTypeDetectInfo {
  char feature_data[32];
  TCHAR ext[8];
  int len;
} p_file_type_detect_info;

typedef struct _tagFileExtDetectInfo {
  TCHAR ext[8];
  int len;
} p_file_ext_detect_info;

bool IsBinFile(unsigned char* pData,int len,const TCHAR *lpszPath)  
{  
  int ret = false;

  if (len > 8192)  len = 8192;

  static p_file_type_detect_info file_info[]=
  {
    {"\xFF\xD8\xFF\xE1",L".jpg",4}, //jpg
    {"\x89\x50\x4E\x47",L".png",4}, //png
    {R"(GIF8)",L".gif",4}, //gif
    {"\x49\x49\x2A\x00",L".jpg",4}, 
    {R"(BM)",L"bmp",2},         //bmp
    {R"(%PDF-1.)",L".pdf",7}, //pdf
    {"\x1F\x8B\x08",L"gz",3}, //gz
    {"\x00\x03\x00\x07\x00",L".sbr",5}, //sbr
    {R"(!<arch)",L".lib",6}, //lib
  };

  for (auto & i : file_info)
  {
    if (memcmp(i.feature_data,pData,i.len) == 0)
    {
      if (StrStrIW(lpszPath,i.ext) != nullptr)
      {
        ret = true;  
        break;
      }
    }
  }

  if (!ret) 
  {
    for (int i = 0; i < len - 1; i++)
    { 
      if (pData[i] == 0 && pData[i+1] == 0) 
      {
        ret = true;  
        break;
      }
    }  
  }

 
  return ret;
} 


int IsBinFileByExt(const TCHAR *lpszPath,int pathLen)
{
  int ret = FALSE;
  
  static p_file_ext_detect_info file_info[] =
  {
    {L".jpg",4},
    {L".png",4},
    {L".gif",4}, 
    {L".jpg",4},
    {L".bmp",4},  
    {L".pdf",4}, 
    {L".gz",3}, 
    {L".sbr",4}, 
    {L".lib",4},
    {L".obj",4},
    {L".ncb",4},
    {L".pdb",4},
    {L".sbr",4},
    {L".db",3},
    {L".ipch",5},
    {L".mp3",4},
    {L".mp4",4},
  };

  for (auto & i : file_info)
  {
    if (StrStrIW(lpszPath + pathLen - i.len, i.ext) != nullptr)
    {
      ret = TRUE;
      break;
    }

  }

  return FALSE;
}

bool IsFileReadable(const std::wstring &path)
{
  HANDLE hOpenFile = CreateFile(path.c_str(), GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, NULL, nullptr);
  if (hOpenFile == INVALID_HANDLE_VALUE)
    return false;

  CloseHandle(hOpenFile);
  return true;
}


bool TruncateFile(HANDLE file, int64_t length)
{
  if (file == nullptr)
    return false;

  LARGE_INTEGER file_pointer;
  LARGE_INTEGER zero;
  zero.QuadPart = 0;
  if (::SetFilePointerEx(file, zero, &file_pointer, FILE_CURRENT) == 0)
    return false;

  LARGE_INTEGER length_li;
  length_li.QuadPart = length;
  if (!::SetFilePointerEx(file, length_li, nullptr, FILE_BEGIN))
    return false;

  return ((::SetEndOfFile(file) != 0) && (::SetFilePointerEx(file, file_pointer, nullptr, FILE_BEGIN) != 0));
}

std::wstring GetTempDir()
{
  std::wstring ret;

  wchar_t temp_path[MAX_PATH + 1];
  DWORD path_len = ::GetTempPath(MAX_PATH, temp_path);
  if (path_len >= MAX_PATH || path_len <= 0)
    return ret;
  ret = temp_path;
  return ret;
}

std::wstring CreateTmpFileInDir(const std::wstring &tmpPath)
{
  std::wstring ret;
  wchar_t temp_name[MAX_PATH + 1];

  if (!GetTempFileName(tmpPath.c_str(), L"", 0, temp_name)) {
    return ret;
  }

  DWORD path_len = GetLongPathName(temp_name, temp_name, MAX_PATH);
  if (path_len > MAX_PATH + 1 || path_len == 0) {
    return ret;
  }

  ret = temp_name;
  return ret;
}

static EnterMode sEnterMode[3] =
{
  {EnterMode_Win,2,(unsigned char*)"\r\n", L"CRLF"},
  {EnterMode_Unix,1,(unsigned char*)"\n",   L"LF"},
  {EnterMode_Mac,1,(unsigned char*)"\r",   L"CR"}
};

EnterMode* GetNewLineModeByType(int type)
{
  return &sEnterMode[type];
}

int NormalizeNewlineToLfScalar(const unsigned char* src, int len, unsigned char* dst, EnterMode** originalMode)
{
  EnterModeType modeType = EnterMode_Win;
  bool detected = false;
  unsigned char* out = dst;

  for (int i = 0; i < len; i++) {
    if (src[i] == '\r') {
      if (!detected) {
        detected = true;
        modeType = EnterMode_Mac;
        if (i + 1 < len && src[i + 1] == '\n')
          modeType = EnterMode_Win;
      }
      *out++ = '\n';
      if (i + 1 < len && src[i + 1] == '\n')
        i++;
    } else if (src[i] == '\n') {
      if (!detected) {
        detected = true;
        modeType = EnterMode_Unix;
      }
      *out++ = src[i];
    } else {
      *out++ = src[i];
    }
  }

  if (originalMode)
    *originalMode = GetNewLineModeByType(modeType);
  return (int)(out - dst);
}

#if defined(__AVX2__)
namespace
{
// pshufb control vector per 8-bit drop mask: packs the surviving bytes of an
// eight byte group to the front and zeroes the rest.
struct CompactShuffleTable
{
  unsigned char ctl[256][16];

  CompactShuffleTable()
  {
    for (int drop = 0; drop < 256; ++drop) {
      int k = 0;
      for (int b = 0; b < 8; ++b) {
        if (0 == (drop & (1 << b))) {
          ctl[drop][k++] = static_cast<unsigned char>(b);
        }
      }
      for (; k < 16; ++k) {
        ctl[drop][k] = 0x80;
      }
    }
  }
};

const CompactShuffleTable& GetCompactShuffleTable()
{
  static const CompactShuffleTable table;
  return table;
}

int NormalizeNewlineToLfAvx2(const unsigned char* src, int len, unsigned char* dst, EnterMode** originalMode)
{
  EnterModeType  modeType = EnterMode_Win;
  bool           detected = false;
  unsigned char* out      = dst;

  const __m256i cr = _mm256_set1_epi8('\r');
  const __m256i lf = _mm256_set1_epi8('\n');
  const CompactShuffleTable& table = GetCompactShuffleTable();

  int     i         = 0;
  bool    lastWasCr = false;
  __m256i prev      = _mm256_setzero_si256();

  while (i + 32 <= len) {
    const __m256i  v      = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
    const __m256i  crEq   = _mm256_cmpeq_epi8(v, cr);
    const unsigned crMask = static_cast<unsigned>(_mm256_movemask_epi8(crEq));

    // A block without CR passes through untouched: nothing to convert, and when
    // nothing was dropped yet the bytes are already where they belong, so an in
    // place call writes nothing while no CR has been seen. The one exception is a
    // leading LF that closes a CRLF straddling the boundary.
    const bool leadingLfOfCrlf = lastWasCr && 0x0A == _mm256_extract_epi8(v, 0);
    if (0 == crMask && !leadingLfOfCrlf) {
      if (!detected && 0 != _mm256_movemask_epi8(_mm256_cmpeq_epi8(v, lf))) {
        detected = true;
        modeType = EnterMode_Unix;
      }
      if (out != src + i) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), v);
      }
      out += 32;
      prev = v;
      lastWasCr = false;
      i += 32;
      continue;
    }

    // Byte preceding each element, carried across the block boundary.
    const __m256i  prevLane = _mm256_permute2x128_si256(prev, v, 0x21);
    const __m256i  shifted  = _mm256_alignr_epi8(v, prevLane, 15);
    const unsigned prevCr   = static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(shifted, cr)));
    const unsigned lfMask   = static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, lf)));
    const unsigned drop     = lfMask & prevCr;   // the LF of every CRLF pair

    if (!detected) {
      unsigned long first = 0;
      _BitScanForward(&first, crMask | lfMask);
      if (lfMask & (1u << first)) {
        modeType = EnterMode_Unix;
      } else {
        const bool lfNext = (first < 31)
            ? (0 != (lfMask & (1u << (first + 1))))
            : (i + 32 < len && src[i + 32] == '\n');
        modeType = lfNext ? EnterMode_Win : EnterMode_Mac;
      }
      detected = true;
    }

    // CR becomes LF, then every LF that followed a CR is squeezed out.
    const __m256i replaced = _mm256_blendv_epi8(v, lf, crEq);
    alignas(32) unsigned char bytes[32];
    _mm256_store_si256(reinterpret_cast<__m256i*>(bytes), replaced);

    for (int group = 0; group < 32; group += 8) {
      const unsigned d     = (drop >> group) & 0xFF;
      const __m128i  chunk = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(bytes + group));
      const __m128i  ctl   = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(table.ctl[d]));
      _mm_storel_epi64(reinterpret_cast<__m128i*>(out), _mm_shuffle_epi8(chunk, ctl));
      out += 8 - _mm_popcnt_u32(d);
    }

    prev = v;
    lastWasCr = (0 != (crMask & 0x80000000u));
    i += 32;
  }

  // A CR in the last vector block may still be waiting for its LF, which the
  // tail loop would otherwise copy as a second newline. The flag comes from the
  // input block and not from src[i - 1]: in place the vector loop already moved
  // those bytes.
  bool pendingCr = lastWasCr;
  for (; i < len; ++i) {
    const unsigned char ch = src[i];
    if ('\n' == ch && pendingCr) {
      pendingCr = false;
      continue;
    }
    pendingCr = false;   // only the first tail byte can still owe a CRLF
    if (ch == '\r') {
      if (!detected) {
        detected = true;
        modeType = (i + 1 < len && src[i + 1] == '\n') ? EnterMode_Win : EnterMode_Mac;
      }
      *out++ = '\n';
      if (i + 1 < len && src[i + 1] == '\n') {
        ++i;
      }
    } else if (ch == '\n') {
      if (!detected) {
        detected = true;
        modeType = EnterMode_Unix;
      }
      *out++ = ch;
    } else {
      *out++ = ch;
    }
  }

  if (originalMode)
    *originalMode = GetNewLineModeByType(modeType);
  return static_cast<int>(out - dst);
}
}  // namespace
#endif

int NormalizeNewlineToLf(const unsigned char* src, int len, unsigned char* dst, EnterMode** originalMode)
{
#if defined(__AVX2__)
  return NormalizeNewlineToLfAvx2(src, len, dst, originalMode);
#else
  return NormalizeNewlineToLfScalar(src, len, dst, originalMode);
#endif
}

void ComboRegion(const ZwPoint &newSmall, const ZwPoint &newBig, ZwPoint &orgSmall, ZwPoint &orgBig, BOOL insert)
{
  ZwPoint outSmall;
  ZwPoint outBig;

  if (insert) {
    // new < org
    if (ComparePoint(newSmall, orgSmall) < 0) {
      outSmall = newSmall;
      outBig.y = orgBig.y + newBig.y - newSmall.y;
      if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
        outBig.x = orgBig.x + newBig.x - newSmall.x;
      } else {
        outBig.x = orgBig.x;
      }
    } else if (ComparePoint(orgBig, newSmall) < 0) {
      // new > org
      outSmall = orgSmall;
      outBig   = newBig;
    } else {
      // new in org
      outSmall = orgSmall;
      outBig.y = orgBig.y + newBig.y - newSmall.y;
      if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
        outBig.x = orgBig.x + newBig.x - newSmall.x;
      } else {
        outBig.x = orgBig.x;
      }
    }
  } else {
    // new < org
    if (ComparePoint(newSmall, orgSmall) < 0) {
      outSmall = newSmall;
      outBig.y = orgBig.y - (newBig.y - newSmall.y);
      if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
        outBig.x = orgBig.x - (newBig.x - newSmall.x);
      } else {
        outBig.x = orgBig.x;
      }
    } else if (ComparePoint(orgBig, newSmall) < 0) {
      // new > org
      outSmall = orgSmall;
      outBig   = newSmall;
    } else {
      // new in org
      outSmall = orgSmall;
      outBig.y = orgBig.y - (newBig.y - newSmall.y);
      if (newSmall.y == orgBig.y && newBig.y == newSmall.y) {
        outBig.x = orgBig.x - (newBig.x - newSmall.x);
      } else {
        outBig.x = orgBig.x;
      }
    }
  }

  orgSmall = outSmall;
  orgBig   = outBig;
}

void NormalizePoint(ZwPoint& p1, ZwPoint& p2)
{
  if (ComparePoint(p1,p2) > 0)
  {
    ZwPoint p = p1;
    p1 = p2;
    p2 = p;
  }
}

} // namespace editor_model
