#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace syntax {

// Read-only access to one version's document text. Implemented by the editor's
// TextSnapshot; kept free of editor/tree-sitter types so the syntax module stays
// independent of the text model.
class TextSource {
public:
  virtual ~TextSource() = default;

  // Total UTF-8 byte length.
  virtual uint32_t Size() const = 0;

  // Byte at an absolute offset; offset must be < Size().
  virtual char ByteAt(uint32_t offset) const = 0;

  // Copies [offset, offset+len) into `out` (replacing its contents).
  virtual void Copy(uint32_t offset, uint32_t len, std::string& out) const = 0;

  // Line index helpers (a "line" ends after its '\n'; the last line may not).
  virtual int LineCount() const = 0;
  virtual uint32_t LineStartByte(int row) const = 0;
  virtual const unsigned char* LineData(int row, int* len) const = 0;

  // TSInput.read-compatible reader: bytes remaining on `row` from `column`.
  virtual const char* ReadChunk(uint32_t byte_index, uint32_t row, uint32_t column,
                                uint32_t* bytes_read) const = 0;
};

// Convenience source over a contiguous UTF-8 string (tests / ParseSync).
class StringTextSource : public TextSource {
public:
  explicit StringTextSource(const std::string& text) : _text(text) {
    // Lines end after their '\n'; a trailing '\n' does not create an extra empty
    // line (matches the editor's TextLine model).
    _line_start.push_back(0);
    const uint32_t size = static_cast<uint32_t>(_text.size());
    for (uint32_t i = 0; i < size; ++i) {
      if (_text[i] == '\n' && i + 1 < size) _line_start.push_back(i + 1);
    }
    _line_start.push_back(size);
  }

  uint32_t Size() const override { return static_cast<uint32_t>(_text.size()); }
  char ByteAt(uint32_t offset) const override { return _text[offset]; }
  void Copy(uint32_t offset, uint32_t len, std::string& out) const override {
    if (offset > _text.size()) offset = static_cast<uint32_t>(_text.size());
    if (offset + len > _text.size()) len = static_cast<uint32_t>(_text.size() - offset);
    out.assign(_text, offset, len);
  }

  int LineCount() const override {
    // A trailing '\n' yields an empty last line, matching the editor model.
    return static_cast<int>(_line_start.size()) - 1;
  }
  uint32_t LineStartByte(int row) const override {
    if (_line_start.empty()) return 0;
    if (row <= 0) return _line_start[0];
    if (row >= static_cast<int>(_line_start.size())) return _line_start.back();
    return _line_start[row];
  }
  const unsigned char* LineData(int row, int* len) const override {
    const int rows = static_cast<int>(_line_start.size()) - 1;
    if (row < 0 || row >= rows) {
      *len = 0;
      return nullptr;
    }
    const uint32_t start = _line_start[row];
    const uint32_t end = _line_start[row + 1];
    *len = static_cast<int>(end - start);
    return reinterpret_cast<const unsigned char*>(_text.data()) + start;
  }
  const char* ReadChunk(uint32_t, uint32_t row, uint32_t column,
                        uint32_t* bytes_read) const override {
    const int rows = static_cast<int>(_line_start.size()) - 1;
    if (row >= static_cast<uint32_t>(rows)) {
      *bytes_read = 0;
      return nullptr;
    }
    const uint32_t start = _line_start[row];
    const uint32_t end = _line_start[row + 1];
    if (start + column >= end) {
      *bytes_read = 0;
      return nullptr;
    }
    *bytes_read = end - (start + column);
    return _text.data() + start + column;
  }

private:
  std::string _text;
  std::vector<uint32_t> _line_start;
};

}  // namespace syntax
