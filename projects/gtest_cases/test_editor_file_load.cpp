#include "pch.h"

#include "PrettyUtils/PrettyUtils.h"
#include <elements/elementui.hpp>

using namespace cycfi::elements;
#include "editor/model/EditorModel.h"

#include <cstring>
#include <string>
#include <vector>

// The direct load path (EditorFile::ReadToMapping + InstallMapped) must produce
// exactly the bytes, the encoding and the newline mode that the buffered path
// (ReadToBuffer + LoadBuffer) produces. Each case loads the same file through
// both paths and compares the result.

namespace {

using namespace editor_model;

// The editor model sets up its ASCII lookup tables once at application start
// (editor_model::Init); a test binary never runs that bootstrap, and the save
// path depends on it.
class EditorModelEnvironment : public ::testing::Environment
{
public:
  void SetUp() override { editor_model::Init(); }
};

const ::testing::Environment* g_editorModelEnvironment =
    ::testing::AddGlobalTestEnvironment(new EditorModelEnvironment());

std::wstring WriteFixture(const std::string& bytes, const wchar_t* name)
{
  wchar_t dir[MAX_PATH] = {};
  if (0 == ::GetTempPathW(MAX_PATH, dir)) {
    return std::wstring();
  }

  std::wstring path = dir;
  path += L"prettytext_load_";
  path += name;
  path += L".tmp";

  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (INVALID_HANDLE_VALUE == file) {
    return std::wstring();
  }

  DWORD written = 0;
  if (!bytes.empty()) {
    ::WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
  }
  ::CloseHandle(file);
  return path;
}

std::string ContentOf(EditorFile& file)
{
  PrettyConstBuffer buffer;
  if (!file.GetFileBuffer(buffer)) {
    return std::string();
  }
  return std::string(buffer.CharData(), static_cast<size_t>(buffer.Size()));
}

// Joined text of a loaded model, with the normalized line endings.
std::string ContentOf(TextModel& model)
{
  std::string joined;
  TextLine    line(&model, 0, false);
  while (line.IsValid()) {
    joined.append(reinterpret_cast<const char *>(line.Buffer()),
                  static_cast<size_t>(line.GetLength()));
    if (!line.NextLine()) {
      break;
    }
  }
  return joined;
}

// Loads through both paths and checks that they agree.
void ExpectParity(const std::string& bytes, const wchar_t* name, int codePage)
{
  const std::wstring path = WriteFixture(bytes, name);
  ASSERT_FALSE(path.empty());

  MappedLoad load;
  ASSERT_EQ(EditorFile::LoadMode::Loaded, EditorFile::ReadToMapping(path, codePage, load)) << name;

  EditorFile direct;
  direct.InstallMapped(load, path);

  PrettyBuffer buffer;
  int         bufferedCodePage = codePage;
  int         fileSize         = 0;
  FILETIME    stamp            = {};
  bool bufferedHasBom = false;
  ASSERT_TRUE(EditorFile::ReadToBuffer(path, bufferedCodePage, buffer, fileSize, stamp, bufferedHasBom))
      << name;

  EditorFile buffered;
  buffered.SetLoadedFileInfo(path, fileSize, stamp);
  ASSERT_TRUE(buffered.LoadBuffer(buffer, bufferedCodePage)) << name;

  EXPECT_EQ(fileSize, direct.GetFileInfo().fileSize) << name;
  EXPECT_EQ(buffered.GetCodepage(), direct.GetCodepage()) << name;
  EXPECT_EQ(buffered.GetFileSize(), direct.GetFileSize()) << name;

  const EnterMode* bufferedMode = buffered.GetNewLineMode();
  const EnterMode* directMode   = direct.GetNewLineMode();
  ASSERT_EQ(bufferedMode == nullptr, directMode == nullptr) << name;
  if (bufferedMode != nullptr && directMode != nullptr) {
    EXPECT_EQ(bufferedMode->type, directMode->type) << name;
  }

  EXPECT_EQ(ContentOf(buffered), ContentOf(direct)) << name;

  ::DeleteFileW(path.c_str());
}

}  // namespace

TEST(EditorFileDirectLoad, NewlineStyles)
{
  ExpectParity("line1\nline2\n", L"lf", FILE_ENCODE_NONE);
  ExpectParity("a\r\nb\r\nc", L"crlf", FILE_ENCODE_NONE);
  ExpectParity("a\rb\rc", L"cr", FILE_ENCODE_NONE);
  ExpectParity("a\r\nb\nc\r", L"mixed", FILE_ENCODE_NONE);
  ExpectParity("abc", L"no_eol", FILE_ENCODE_NONE);
}

TEST(EditorFileDirectLoad, BomAndEmpty)
{
  ExpectParity("\xEF\xBB\xBFhello\n", L"bom_utf8", FILE_ENCODE_NONE);
  ExpectParity("", L"empty", FILE_ENCODE_NONE);
  ExpectParity("\xEF\xBB\xBF", L"bom_only", FILE_ENCODE_NONE);
}

TEST(EditorFileDirectLoad, Utf8Content)
{
  // Explicit UTF-8: these samples are too short for reliable detection.
  ExpectParity("\xE4\xB8\xAD\xE6\x96\x87\x0A", L"cjk", FILE_ENCODE_UTF8);
  ExpectParity("\xF0\x9F\x98\x80\x0A", L"emoji", FILE_ENCODE_UTF8);
  ExpectParity("a\xFF\xFE" "b\n", L"invalid", FILE_ENCODE_UTF8);
  ExpectParity("\xED\xA0\x80\n", L"surrogate", FILE_ENCODE_UTF8);
}

TEST(EditorFileDirectLoad, LargeCrLfFile)
{
  std::string text;
  text.reserve(1024 * 1024 + 64);
  for (int i = 0; i < 40000; ++i) {
    text += "\xE7\xAC\xAC";
    text += std::to_string(i);
    text += "\xE8\xA1\x8C\xE5\x86\x85\xE5\xAE\xB9 abcdef\r\n";
  }
  ExpectParity(text, L"large", FILE_ENCODE_NONE);
}

TEST(EditorFileDirectLoad, GbkFallsBack)
{
  // GBK bytes: the direct path keeps them in the mapping so the caller can
  // convert them without reading the file a second time.
  std::string gbk;
  for (int i = 0; i < 20; ++i) {
    gbk += "\xD5\xE2\xCA\xC7\xD2\xBB\xB6\xCE\xD6\xD0\xCE\xC4 abcdef\n";
  }
  const std::wstring path = WriteFixture(gbk, L"gbk");
  ASSERT_FALSE(path.empty());

  MappedLoad load;
  EXPECT_EQ(EditorFile::LoadMode::FallbackMapped,
            EditorFile::ReadToMapping(path, FILE_ENCODE_NONE, load));
  // The bytes stay in the mapping now: the caller converts from it instead of
  // reading the same file a second time.
  EXPECT_TRUE(load.map.IsValid());
  EXPECT_EQ(FILE_ENCODE_GB18030, load.codePage);
  EXPECT_EQ(static_cast<int>(gbk.size()), load.map.GetFileSize());

  ::DeleteFileW(path.c_str());
}

TEST(EditorFileDirectLoad, LoadsGbkFromMapping)
{
  // Same file as GbkFallsBack, but through TextModel: the text must come out
  // converted even though nothing reads the file a second time.
  std::string gbk;
  for (int i = 0; i < 20; ++i) {
    gbk += "\xD5\xE2\xCA\xC7\xD2\xBB\xB6\xCE\xD6\xD0\xCE\xC4 abcdef\r\n";
  }
  const std::wstring path = WriteFixture(gbk, L"gbk_model");
  ASSERT_FALSE(path.empty());

  std::string joined;
  int         lines    = 0;
  int         codePage = 0;
  {
    TextModel model("prettytext-gbk", false, 0);
    ASSERT_TRUE(model.LoadFile(path));
    lines    = model.GetLines();
    codePage = model.GetCodepage();

    TextLine line(&model, 0, false);
    while (line.IsValid()) {
      joined.append(reinterpret_cast<const char *>(line.Buffer()),
                    static_cast<size_t>(line.GetLength()));
      if (!line.NextLine()) {
        break;
      }
    }
  }
  ::DeleteFileW(path.c_str());

  EXPECT_EQ(FILE_ENCODE_GB18030, codePage);
  EXPECT_EQ(20, lines);

  // 这是一段中文, converted from GB18030 to UTF-8 while loading.
  std::string expected;
  for (int i = 0; i < 20; ++i) {
    expected += "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE6\xAE\xB5\xE4\xB8\xAD\xE6\x96\x87"
                " abcdef\n";
  }
  EXPECT_EQ(expected, joined);
}

TEST(EditorFileDirectLoad, GbkChunkedConversionMatchesBuffered)
{
  // Larger than the conversion chunk (256 KB): the chunked conversion used for a
  // mapped document has to produce exactly the bytes the whole buffer conversion of
  // the buffered path produces, including the lines that straddle a chunk cut.
  std::string gbk;
  for (int i = 0; i < 14000; ++i) {
    gbk += "\xD5\xE2\xCA\xC7\xD2\xBB\xB6\xCE\xD6\xD0\xCE\xC4 abcdef\r\n";
  }
  ASSERT_GT(gbk.size(), static_cast<size_t>(256 * 1024));

  const std::wstring path = WriteFixture(gbk, L"gbk_chunks");
  ASSERT_FALSE(path.empty());

  // Mapped path: ReadToMapping keeps the raw bytes, InstallConverted converts them
  // straight into the document mapping.
  MappedLoad load;
  ASSERT_EQ(EditorFile::LoadMode::FallbackMapped,
            EditorFile::ReadToMapping(path, FILE_ENCODE_NONE, load));
  ASSERT_TRUE(load.map.IsValid());

  EditorFile direct;
  ASSERT_TRUE(direct.InstallConverted(load, path));

  // Buffered path: the whole buffer conversion.
  PrettyBuffer buffer;
  int          bufferedCodePage = FILE_ENCODE_NONE;
  int          fileSize         = 0;
  FILETIME     stamp            = {};
  bool         hasBom           = false;
  ASSERT_TRUE(EditorFile::ReadToBuffer(path, bufferedCodePage, buffer, fileSize, stamp, hasBom));

  EditorFile buffered;
  buffered.SetLoadedFileInfo(path, fileSize, stamp);
  ASSERT_TRUE(buffered.LoadBuffer(buffer, bufferedCodePage));

  ::DeleteFileW(path.c_str());

  const std::string directContent   = ContentOf(direct);
  const std::string bufferedContent = ContentOf(buffered);
  EXPECT_EQ(bufferedContent.size(), directContent.size());
  // Compared as a flag: a mismatch would otherwise print 400 KB of text.
  EXPECT_TRUE(bufferedContent == directContent) << "converted size " << directContent.size();
  EXPECT_EQ(FILE_ENCODE_GB18030, direct.GetCodepage());

  // 这是一段中文, one line per record, CRLF normalized to LF.
  std::string expected;
  for (int i = 0; i < 14000; ++i) {
    expected += "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE6\xAE\xB5\xE4\xB8\xAD\xE6\x96\x87"
                " abcdef\n";
  }
  EXPECT_EQ(expected.size(), directContent.size());
  EXPECT_TRUE(expected == directContent) << "normalized size " << directContent.size();
}

TEST(EditorFileDirectLoad, NewlineFlagsMatchScan)
{
  // The validator reports CR/LF while it validates; both flags must agree with a
  // plain scan, including for content that has to be repaired.
  const char* cases[] = {
    "", "abc", "a\nb", "a\r\nb", "a\rb", "\r", "\n",
    "0123456789012345678901234567890123456789\r",
  };
  for (const char* raw : cases) {
    const int  len   = static_cast<int>(std::strlen(raw));
    bool       hasCr = false;
    bool       hasLf = false;
    const bool valid = CheckUtf8AndNewlines(reinterpret_cast<const unsigned char*>(raw), len,
                                            hasCr, hasLf);
    EXPECT_TRUE(valid) << raw;
    EXPECT_EQ(nullptr != std::memchr(raw, '\r', static_cast<size_t>(len)), hasCr) << raw;
    EXPECT_EQ(nullptr != std::memchr(raw, '\n', static_cast<size_t>(len)), hasLf) << raw;
  }

  // A rejected buffer still reports the newline bytes.
  const std::string broken = "a\r\nb\xFF" "c\n";
  bool              hasCr  = false;
  bool              hasLf  = false;
  EXPECT_FALSE(CheckUtf8AndNewlines(reinterpret_cast<const unsigned char*>(broken.data()),
                                    static_cast<int>(broken.size()), hasCr, hasLf));
  EXPECT_TRUE(hasCr);
  EXPECT_TRUE(hasLf);
}

TEST(EditorFileDirectLoad, EmptyFileHasNoMapping)
{
  const std::wstring path = WriteFixture("", L"empty_no_map");
  ASSERT_FALSE(path.empty());

  MappedLoad load;
  ASSERT_EQ(EditorFile::LoadMode::Loaded, EditorFile::ReadToMapping(path, FILE_ENCODE_NONE, load));

  EditorFile direct;
  direct.InstallMapped(load, path);
  EXPECT_EQ(0, direct.GetFileSize());

  PrettyConstBuffer buffer;
  EXPECT_FALSE(direct.GetFileBuffer(buffer));

  ::DeleteFileW(path.c_str());
}

TEST(EditorFileDirectLoad, LineSplitWithUrls)
{
  const std::string bytes =
      "see http://example.com/a and https://b.org/c\r\n"
      "HTTP://UPPER/X\r\n"
      "plain line\r\n"
      "no newline at end";

  const std::wstring path = WriteFixture(bytes, L"lines");
  ASSERT_FALSE(path.empty());

  std::string joined;
  int         lines = 0;
  {
    TextModel model("prettytext-load-test", false, 0);
    ASSERT_TRUE(model.LoadFile(path));
    lines = model.GetLines();

    // Lines are returned in order and include their newline, so the join must
    // reproduce the normalized file byte for byte.
    TextLine line(&model, 0, false);
    while (line.IsValid()) {
      joined.append(reinterpret_cast<const char *>(line.Buffer()),
                    static_cast<size_t>(line.GetLength()));
      if (!line.NextLine()) {
        break;
      }
    }
  }
  ::DeleteFileW(path.c_str());

  EXPECT_EQ(4, lines);
  EXPECT_EQ("see http://example.com/a and https://b.org/c\n"
            "HTTP://UPPER/X\n"
            "plain line\n"
            "no newline at end",
            joined);
}

namespace {

// NormalizeNewlineToLf must equal the scalar reference byte for byte, both in
// place and out of place.
void CheckNormalize(const std::string& bytes)
{
  const size_t n = bytes.size();
  std::vector<unsigned char> outScalar(n + 1, 0xCC);
  std::vector<unsigned char> outVector(n + 1, 0xCC);
  std::vector<unsigned char> inPlace(n + 1, 0xCC);
  if (n > 0) {
    std::memcpy(inPlace.data(), bytes.data(), n);
  }

  EnterMode *scalarMode = nullptr;
  EnterMode *vectorMode = nullptr;
  const int scalarLen = NormalizeNewlineToLfScalar(
      reinterpret_cast<const unsigned char *>(bytes.data()), static_cast<int>(n), outScalar.data(), &scalarMode);
  const int vectorLen = NormalizeNewlineToLf(
      reinterpret_cast<const unsigned char *>(bytes.data()), static_cast<int>(n), outVector.data(), &vectorMode);

  ASSERT_EQ(scalarLen, vectorLen) << "len " << n;
  EXPECT_EQ(scalarMode, vectorMode) << "mode " << n;
  EXPECT_EQ(0, std::memcmp(outScalar.data(), outVector.data(), static_cast<size_t>(scalarLen))) << "bytes " << n;

  EnterMode *inPlaceMode = nullptr;
  const int inPlaceLen = NormalizeNewlineToLf(inPlace.data(), static_cast<int>(n), inPlace.data(), &inPlaceMode);
  ASSERT_EQ(vectorLen, inPlaceLen) << "inplace len " << n;
  EXPECT_EQ(vectorMode, inPlaceMode) << "inplace mode " << n;
  EXPECT_EQ(0, std::memcmp(outVector.data(), inPlace.data(), static_cast<size_t>(vectorLen))) << "inplace bytes " << n;
}

}  // namespace

TEST(EditorFileDirectLoad, NormalizeMatchesScalar)
{
  // Every CR/LF adjacency, exhaustively, up to six bytes.
  const char alphabet[] = { 'a', '\r', '\n' };
  for (int len = 0; len <= 6; ++len) {
    int total = 1;
    for (int i = 0; i < len; ++i) {
      total *= 3;
    }
    for (int code = 0; code < total; ++code) {
      std::string s;
      int         rest = code;
      for (int i = 0; i < len; ++i) {
        s.push_back(alphabet[rest % 3]);
        rest /= 3;
      }
      CheckNormalize(s);
    }
  }

  // Block boundaries: a CR immediately before a 32/64 byte boundary.
  const char *units[] = { "a\r\n", "a\r", "a\n", "\r\n", "\r" };
  for (int size : { 31, 32, 33, 63, 64, 65, 127, 128, 129 }) {
    for (const char *unit : units) {
      std::string s;
      while (static_cast<int>(s.size()) < size) {
        s += unit;
      }
      s.resize(static_cast<size_t>(size));
      CheckNormalize(s);
    }
  }
  {
    std::string s(31, 'a');
    s += "\r\n";
    CheckNormalize(s);
    s.assign(32, 'a');
    s += "\r\n";
    CheckNormalize(s);
  }

  // Random mixes.
  unsigned int seed = 12345;
  for (int t = 0; t < 200; ++t) {
    seed = seed * 1103515245u + 12345u;
    const int len = static_cast<int>(seed % 300);
    std::string s;
    for (int i = 0; i < len; ++i) {
      seed = seed * 1103515245u + 12345u;
      s.push_back("ab\r\n"[seed % 4]);
    }
    CheckNormalize(s);
  }

  // A long buffer, large enough to exercise the vector loop.
  {
    std::string s;
    for (int i = 0; i < 10000; ++i) {
      s += "line";
      s += std::to_string(i);
      s += "\r\n";
    }
    CheckNormalize(s);
  }
}

namespace {

// The repair must produce the same bytes no matter which implementation runs.
void CheckUtf8Parity(const std::string& bytes)
{
  std::vector<unsigned char> scalar(bytes.begin(), bytes.end());
  std::vector<unsigned char> vectorized(bytes.begin(), bytes.end());
  CheckUtf8CodeScalar(scalar.data(), static_cast<int>(scalar.size()));
  CheckUtf8Code(vectorized.data(), static_cast<int>(vectorized.size()));
  ASSERT_EQ(scalar, vectorized) << "size " << bytes.size();
}

void CheckUtf8ValidUntouched(const std::string& bytes)
{
  std::vector<unsigned char> buffer(bytes.begin(), bytes.end());
  CheckUtf8Code(buffer.data(), static_cast<int>(buffer.size()));
  EXPECT_EQ(std::vector<unsigned char>(bytes.begin(), bytes.end()), buffer) << "size " << bytes.size();
}

}  // namespace

TEST(EditorFileDirectLoad, Utf8RepairMatchesScalar)
{
  // Every one byte buffer, then a sparse sweep over two byte buffers.
  for (int b0 = 0; b0 < 256; ++b0) {
    CheckUtf8Parity(std::string(1, static_cast<char>(b0)));
    for (int b1 = 0; b1 < 256; b1 += 5) {
      std::string two;
      two.push_back(static_cast<char>(b0));
      two.push_back(static_cast<char>(b1));
      CheckUtf8Parity(two);
    }
  }

  // Boundary cases: overlong, surrogate, five and six byte leads, truncated.
  const char *cases[] = {
    "hello",
    "\xE4\xB8\xAD\xE6\x96\x87",
    "a\xFF\xFE" "b",
    "\x80\x80",
    "\xE4\xB8",
    "\xF0\x9F\x98",
    "\xC0\x80",
    "\xC1\xBF",
    "\xED\xA0\x80",
    "\xF8\x88\x80\x80\x80",
    "\xFC\x84\x80\x80\x80\x80",
    "\xE0\xA0\x80",
    "\xE0\x9F\x80",
    "\xED\x9F\xBF",
    "\xF0\x90\x80\x80",
    "\xF0\x8F\x80\x80",
    "\xF4\x8F\xBF\xBF",
    "\xF4\x90\x80\x80",
  };
  for (const char *c : cases) {
    CheckUtf8Parity(c);
  }

  // Long valid content, pure ASCII and CJK, must pass untouched.
  std::string ascii(1000, 'a');
  CheckUtf8ValidUntouched(ascii);
  std::string cjk;
  for (int i = 0; i < 200; ++i) {
    cjk += "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95";
  }
  CheckUtf8ValidUntouched(cjk);
  CheckUtf8Parity(cjk);

  // One invalid byte at every offset of a long buffer forces the fallback and
  // must still repair exactly like the scalar path.
  std::string base;
  for (int i = 0; i < 8; ++i) {
    base += "abc\xE4\xB8\xAD" "de";
  }
  for (size_t pos = 0; pos < base.size(); ++pos) {
    std::string broken = base;
    broken[pos] = static_cast<char>(0xFF);
    CheckUtf8Parity(broken);
  }

  // Random mixes around the block size.
  unsigned int seed = 987654321u;
  for (int t = 0; t < 400; ++t) {
    seed = seed * 1103515245u + 12345u;
    const int len = static_cast<int>(25 + (seed % 80));
    std::string s;
    for (int i = 0; i < len; ++i) {
      seed = seed * 1103515245u + 12345u;
      const unsigned int pick = seed % 8;
      if (pick < 3) {
        s.push_back('a');
      } else if (pick < 6) {
        s += "\xE4\xB8\xAD";
      } else {
        s.push_back(static_cast<char>(0x80 + (seed >> 8) % 0x80));
      }
    }
    CheckUtf8Parity(s);
  }
}

TEST(EditorFileDirectLoad, BatchedLineIndex)
{
  // Line counts around the 64 line block size, so the batched fill has to switch
  // nodes mid batch and flush a partial block at the end.
  int guid = 0;
  for (int count : { 1, 63, 64, 65, 127, 128, 129, 200, 1000 }) {
    std::string bytes;
    for (int i = 0; i < count; ++i) {
      bytes += "line";
      bytes += std::to_string(i);
      bytes += " text\r\n";
    }
    const std::wstring path = WriteFixture(bytes, L"batch");
    ASSERT_FALSE(path.empty());

    std::string joined;
    int         lines = 0;
    {
      TextModel model("prettytext-batch-" + std::to_string(guid++), false, 0);
      ASSERT_TRUE(model.LoadFile(path)) << count;
      lines = model.GetLines();
      ASSERT_EQ(count, lines) << count;

      for (int i = 0; i < count; ++i) {
        TextLine line(&model, i, false);
        ASSERT_TRUE(line.IsValid()) << count << " line " << i;
        const std::string expected = "line" + std::to_string(i) + " text\n";
        ASSERT_EQ(expected, std::string(reinterpret_cast<const char *>(line.Buffer()),
                                        static_cast<size_t>(line.GetLength())))
            << count << " line " << i;
      }

      TextLine line(&model, 0, false);
      while (line.IsValid()) {
        joined.append(reinterpret_cast<const char *>(line.Buffer()),
                      static_cast<size_t>(line.GetLength()));
        if (!line.NextLine()) {
          break;
        }
      }
    }
    ::DeleteFileW(path.c_str());

    std::string normalized;
    for (int i = 0; i < count; ++i) {
      normalized += "line";
      normalized += std::to_string(i);
      normalized += " text\n";
    }
    EXPECT_EQ(normalized, joined) << count;
  }
}

TEST(EditorFileDirectLoad, UrlScanAcrossBlocks)
{
  // The URL starts sit at different offsets inside a 32 byte block and some run
  // over the block boundary, so the vector scan has to skip them correctly.
  std::string bytes;
  std::string expected;
  for (int i = 0; i < 12; ++i) {
    bytes += std::string(static_cast<size_t>(i * 3), 'a');
    bytes += " http://example.com/path/" + std::to_string(i);
    bytes += " tail\r\n";
    expected += std::string(static_cast<size_t>(i * 3), 'a');
    expected += " http://example.com/path/" + std::to_string(i);
    expected += " tail\n";
  }

  const std::wstring path = WriteFixture(bytes, L"urlblocks");
  ASSERT_FALSE(path.empty());

  std::string joined;
  int         lines = 0;
  {
    TextModel model("prettytext-urlblocks", false, 0);
    ASSERT_TRUE(model.LoadFile(path));
    lines = model.GetLines();

    TextLine line(&model, 0, false);
    while (line.IsValid()) {
      joined.append(reinterpret_cast<const char *>(line.Buffer()),
                    static_cast<size_t>(line.GetLength()));
      if (!line.NextLine()) {
        break;
      }
    }
  }
  ::DeleteFileW(path.c_str());

  EXPECT_EQ(12, lines);
  EXPECT_EQ(expected, joined);
}

TEST(EditorFileDirectLoad, FuzzNormalize)
{
  for (int len = 32; len <= 160; ++len) {
    for (int crAt = 0; crAt + 1 < len; ++crAt) {
      std::string s(static_cast<size_t>(len), 'a');
      s[static_cast<size_t>(crAt)]     = '\r';
      s[static_cast<size_t>(crAt + 1)] = '\n';
      std::vector<unsigned char> a(s.begin(), s.end());
      std::vector<unsigned char> c(s.begin(), s.end());
      const int la = NormalizeNewlineToLfScalar(a.data(), len, a.data(), nullptr);
      const int lc = NormalizeNewlineToLf(c.data(), len, c.data(), nullptr);
      if (la != lc || std::memcmp(a.data(), c.data(), (size_t)la) != 0) {
        std::printf("MISMATCH len %d crAt %d: scalar %d vector %d\n", len, crAt, la, lc);
        const int n = la < lc ? la : lc;
        for (int k = 0; k < n; ++k) {
          if (a[(size_t)k] != c[(size_t)k]) { std::printf(" first diff at %d: %02x vs %02x\n", k, a[(size_t)k], c[(size_t)k]); break; }
        }
        FAIL() << "len " << len << " crAt " << crAt;
      }
    }
  }
}

namespace {

// Builds a UTF-16 buffer from ASCII text so the source file stays ASCII.
std::string ToUtf16(const std::string& text, bool littleEndian)
{
  std::string out;
  for (unsigned char c : text) {
    if (littleEndian) {
      out.push_back(static_cast<char>(c));
      out.push_back(0);
    } else {
      out.push_back(0);
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

}  // namespace

TEST(EditorFileDirectLoad, DetectsBomlessUtf16)
{
  const std::string text = "2026-08-08 10:26:18, DELTRACK PATH: C:/ProgramData/WER\r\nsecond line\r\n";
  const std::string le   = ToUtf16(text, true);
  const std::string be   = ToUtf16(text, false);

  EXPECT_EQ(FILE_ENCODE_UTF16LE, DetectFileEncode(le.data(), static_cast<int>(le.size())));
  EXPECT_EQ(FILE_ENCODE_UTF16BE, DetectFileEncode(be.data(), static_cast<int>(be.size())));

  // Single byte text must not be mistaken for UTF-16.
  EXPECT_EQ(FILE_ENCODE_UTF8, DetectFileEncode(text.data(), static_cast<int>(text.size())));

  std::string gbk;
  for (int i = 0; i < 40; ++i) {
    gbk += "\xD5\xE2\xCA\xC7\xD6\xD0\xCE\xC4 abcdef\r\n";
  }
  EXPECT_EQ(FILE_ENCODE_GB18030, DetectFileEncode(gbk.data(), static_cast<int>(gbk.size())));

}

TEST(EditorFileDirectLoad, LoadsBomlessUtf16File)
{
  // ASCII records, then U+4E2D U+6587 and a CRLF, all as UTF-16LE bytes. A one
  // byte code page would keep every zero and split each CRLF into two newlines.
  std::string utf16 = ToUtf16("first record\r\nsecond record\r\n", true);
  utf16 += "\x2D\x4E\x87\x65";
  // Appended one byte at a time: "+=" on a pointer stops at the first zero.
  utf16.push_back('\r');
  utf16.push_back('\0');
  utf16.push_back('\n');
  utf16.push_back('\0');

  const std::wstring path = WriteFixture(utf16, L"utf16le_bomless");
  ASSERT_FALSE(path.empty());

  std::string joined;
  int         lines    = 0;
  int         codePage = 0;
  {
    TextModel model("prettytext-utf16", false, 0);
    ASSERT_TRUE(model.LoadFile(path));
    lines    = model.GetLines();
    codePage = model.GetCodepage();

    TextLine line(&model, 0, false);
    while (line.IsValid()) {
      joined.append(reinterpret_cast<const char *>(line.Buffer()),
                    static_cast<size_t>(line.GetLength()));
      if (!line.NextLine()) {
        break;
      }
    }
  }
  ::DeleteFileW(path.c_str());

  EXPECT_EQ(FILE_ENCODE_UTF16LE, codePage);
  EXPECT_EQ(3, lines);
  EXPECT_EQ("first record\nsecond record\n\xE4\xB8\xAD\xE6\x96\x87\n", joined);
}

namespace {

std::string ReadAllBytes(const std::wstring& path)
{
  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (INVALID_HANDLE_VALUE == file) {
    return std::string();
  }

  LARGE_INTEGER size = {};
  ::GetFileSizeEx(file, &size);
  std::string bytes(static_cast<size_t>(size.QuadPart), 0);
  DWORD       read = 0;
  if (!bytes.empty()) {
    ::ReadFile(file, &bytes[0], static_cast<DWORD>(bytes.size()), &read, nullptr);
  }
  ::CloseHandle(file);
  bytes.resize(read);
  return bytes;
}

}  // namespace

TEST(EditorFileDirectLoad, SaveAsEncoding)
{
  const std::wstring source = WriteFixture("\xE4\xB8\xAD" "abcdef\r\n", L"saveas_src");
  ASSERT_FALSE(source.empty());

  const std::wstring target = source + L".out";

  TextModel model("prettytext-saveas", false, 0);
  ASSERT_TRUE(model.LoadFile(source));

  // GB18030: conversion happens on write, no BOM.
  ASSERT_TRUE(model.SaveToFile(target, TRUE, FILE_ENCODE_GB18030, false));
  {
    const std::string bytes = ReadAllBytes(target);
    // 中 in GB18030 is D6 D0.
    EXPECT_EQ(std::string("\xD6\xD0" "abcdef\r\n"), bytes);
  }
  EXPECT_EQ(FILE_ENCODE_GB18030, model.GetFileInfo().codePage);
  EXPECT_FALSE(model.GetFileInfo().bHasBom);

  // UTF-16LE always carries a BOM, even when the caller asks for none.
  ASSERT_TRUE(model.SaveToFile(target, TRUE, FILE_ENCODE_UTF16LE, false));
  {
    const std::string bytes = ReadAllBytes(target);
    ASSERT_GE(bytes.size(), 4u);
    EXPECT_EQ(0xFF, static_cast<unsigned char>(bytes[0]));
    EXPECT_EQ(0xFE, static_cast<unsigned char>(bytes[1]));
    // U+4E2D little endian right after the BOM.
    EXPECT_EQ(0x2D, static_cast<unsigned char>(bytes[2]));
    EXPECT_EQ(0x4E, static_cast<unsigned char>(bytes[3]));
  }
  EXPECT_EQ(FILE_ENCODE_UTF16LE, model.GetFileInfo().codePage);
  EXPECT_TRUE(model.GetFileInfo().bHasBom);

  // UTF-8 with a BOM.
  ASSERT_TRUE(model.SaveToFile(target, TRUE, FILE_ENCODE_UTF8, true));
  {
    const std::string bytes = ReadAllBytes(target);
    ASSERT_GE(bytes.size(), 3u);
    EXPECT_EQ("\xEF\xBB\xBF", bytes.substr(0, 3));
    EXPECT_EQ(std::string("\xE4\xB8\xAD" "abcdef\r\n"), bytes.substr(3));
  }
  EXPECT_TRUE(model.GetFileInfo().bHasBom);

  // And back to plain UTF-8.
  ASSERT_TRUE(model.SaveToFile(target, TRUE, FILE_ENCODE_UTF8, false));
  EXPECT_EQ(std::string("\xE4\xB8\xAD" "abcdef\r\n"), ReadAllBytes(target));
  EXPECT_FALSE(model.GetFileInfo().bHasBom);

  ::DeleteFileW(source.c_str());
  ::DeleteFileW(target.c_str());
}

TEST(EditorFileDirectLoad, BomFlagSurvivesLoad)
{
  const std::wstring utf8Bom = WriteFixture("\xEF\xBB\xBFhello\r\n", L"bom_flag_utf8");
  ASSERT_FALSE(utf8Bom.empty());
  {
    TextModel model("prettytext-bom-utf8", false, 0);
    ASSERT_TRUE(model.LoadFile(utf8Bom));
    EXPECT_EQ(FILE_ENCODE_UTF8, model.GetFileInfo().codePage);
    EXPECT_TRUE(model.GetFileInfo().bHasBom);
    EXPECT_EQ("hello\n", ContentOf(model));
  }
  ::DeleteFileW(utf8Bom.c_str());

  // UTF-16LE with BOM: the flag comes from the same probe, and the content is
  // converted from the mapping instead of the buffered path.
  std::string utf16;
  const char  text[] = "hello";
  utf16 += "\xFF\xFE";
  for (const char* c = text; *c != 0; ++c) {
    utf16.push_back(*c);
    utf16.push_back(0);
  }
  const std::wstring utf16Path = WriteFixture(utf16, L"bom_flag_utf16");
  ASSERT_FALSE(utf16Path.empty());
  {
    TextModel model("prettytext-bom-utf16", false, 0);
    ASSERT_TRUE(model.LoadFile(utf16Path));
    EXPECT_EQ(FILE_ENCODE_UTF16LE, model.GetFileInfo().codePage);
    EXPECT_TRUE(model.GetFileInfo().bHasBom);
    EXPECT_EQ("hello", ContentOf(model));
  }
  ::DeleteFileW(utf16Path.c_str());
}

TEST(EditorFileDirectLoad, Gb18030SignatureBom)
{
  // The rare GB18030 BOM settles the encoding during the read, so the file still goes
  // through the mapped conversion instead of the buffered path.
  std::string gbk = "\x84\x31\x95\x33";
  gbk += "\xD5\xE2\xCA\xC7\xD6\xD0\xCE\xC4\r\n";

  const std::wstring path = WriteFixture(gbk, L"gb18030_bom");
  ASSERT_FALSE(path.empty());

  TextModel model("prettytext-gb18030-bom", false, 0);
  ASSERT_TRUE(model.LoadFile(path));
  EXPECT_EQ(FILE_ENCODE_GB18030, model.GetCodepage());
  EXPECT_TRUE(model.GetFileInfo().bHasBom);
  EXPECT_EQ(1, model.GetLines());
  // 这是中文, converted from GB18030 to UTF-8.
  EXPECT_EQ("\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\xAD\xE6\x96\x87\n", ContentOf(model));

  ::DeleteFileW(path.c_str());
}

TEST(EditorFileDirectLoad, ExplicitCodePageReadsOnce)
{
  // A code page the caller supplies used to skip the read and go through the heap
  // path; it is read into the section like any other file and converted from it.
  std::string gbk;
  for (int i = 0; i < 20; ++i) {
    gbk += "\xD5\xE2\xCA\xC7\xD2\xBB\xB6\xCE\xD6\xD0\xCE\xC4 abcdef\r\n";
  }

  const std::wstring path = WriteFixture(gbk, L"gbk_explicit");
  ASSERT_FALSE(path.empty());

  MappedLoad load;
  ASSERT_EQ(EditorFile::LoadMode::FallbackMapped,
            EditorFile::ReadToMapping(path, FILE_ENCODE_GB18030, load));
  ASSERT_TRUE(load.map.IsValid());
  EXPECT_EQ(static_cast<int>(gbk.size()), load.map.GetFileSize());

  EditorFile direct;
  ASSERT_TRUE(direct.InstallConverted(load, path));
  EXPECT_EQ(FILE_ENCODE_GB18030, direct.GetCodepage());

  std::string expected;
  for (int i = 0; i < 20; ++i) {
    expected += "\xE8\xBF\x99\xE6\x98\xAF\xE4\xB8\x80\xE6\xAE\xB5\xE4\xB8\xAD\xE6\x96\x87"
                " abcdef\n";
  }
  const std::string content = ContentOf(direct);
  EXPECT_EQ(expected.size(), content.size());
  EXPECT_TRUE(expected == content) << "converted size " << content.size();

  ::DeleteFileW(path.c_str());
}

TEST(EditorFileDirectLoad, Utf8SequenceCutByBufferEnd)
{
  // A multi-byte sequence whose continuation bytes fall past the end of the
  // buffer. When the length is a multiple of 32 the vector loop consumes the
  // whole buffer and the "still owed" bits are shifted out of the block mask, so
  // these cases used to be reported as valid and left the bytes unrepaired.
  for (int blocks : { 1, 2, 3 }) {
    const size_t len = static_cast<size_t>(blocks) * 32;

    std::string two = std::string(len - 2, 'a');
    two += "\xE4\xB8";              // three byte sequence, one continuation short
    CheckUtf8Parity(two);

    std::string one = std::string(len - 1, 'a');
    one += "\xE4";                   // lead only
    CheckUtf8Parity(one);

    std::string four = std::string(len - 1, 'a');
    four += "\xF0";                  // four byte sequence, no continuation at all
    CheckUtf8Parity(four);
  }

  // The repaired bytes must be the scalar result: the lead becomes '?' and so
  // does the orphan continuation byte after it.
  std::string sample(30, 'a');
  sample += "\xE4\xB8";
  std::vector<unsigned char> bytes(sample.begin(), sample.end());
  CheckUtf8Code(bytes.data(), static_cast<int>(bytes.size()));
  EXPECT_EQ('a', bytes[29]);
  EXPECT_EQ('?', bytes[30]);
  EXPECT_EQ('?', bytes[31]);
}

TEST(EditorFileDirectLoad, Utf8LeadAtBlockEdgeWithTail)
{
  // The last byte of a block is a lead and the buffer continues one byte past the
  // block. The tail is ASCII, so the old "the tail starts with a continuation"
  // check never fired and the lead was dropped.
  std::string three(32, 'a');
  three[31] = static_cast<char>(0xE4);
  three += 'b';
  CheckUtf8Parity(three);

  std::string four(32, 'a');
  four[31] = static_cast<char>(0xF0);
  four += 'b';
  CheckUtf8Parity(four);

  // Same shape but the sequence is complete: it must stay untouched, and the
  // rewind must only hand those three bytes back to the byte loop.
  std::string valid(30, 'a');
  valid += "\xE4\xB8\xAD";          // 33 bytes, char crosses the block end
  CheckUtf8ValidUntouched(valid);
  CheckUtf8Parity(valid);
}

TEST(EditorFileDirectLoad, UrlOnLastLineWithoutNewline)
{
  // The last line of a file that does not end with a newline is emitted after the
  // newline scan, and it still has to take its own URLs with it.
  const std::string bytes = "go http://a.example/one\r\nsee http://b.example/two";
  const std::wstring path = WriteFixture(bytes, L"lastline_url");
  ASSERT_FALSE(path.empty());

  int lines = 0;
  {
    TextModel model("prettytext-lastline-url", false, 0);
    ASSERT_TRUE(model.LoadFile(path));
    lines = model.GetLines();
    ASSERT_EQ(2, lines);

    const int expectedStart[] = { 3, 4 };   // after "go " and "see "
    for (int i = 0; i < lines; ++i) {
      TextLine line(&model, i, false);
      ASSERT_TRUE(line.IsValid()) << i;
      auto *http = line.GetHttpItem();
      ASSERT_NE(nullptr, http) << "line " << i;
      ASSERT_EQ(1, http->line_count) << "line " << i;
      EXPECT_EQ(expectedStart[i], http->wrap_item[0].start_str_pos) << "line " << i;
      EXPECT_EQ(20, http->wrap_item[0].str_len) << "line " << i;
    }
  }
  ::DeleteFileW(path.c_str());
}
