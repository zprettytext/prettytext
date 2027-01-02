#pragma once

#include "SharedLineText.h"
#include "editor/EditorModel/syntax/TextSource.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace editor_model {

// One line of a snapshot: its text bytes plus an optional retained SharedLineText.
// The byte length is not stored: it is the difference between consecutive
// `_line_start` entries (see LineLen), which keeps the index array compact and
// avoids two fields having to stay in sync.
struct SnapshotLine {
  const unsigned char* data = nullptr;  // UTF-8 text (after the head pad)
  SharedLineText* shared = nullptr;     // retained ref, or null for mapping-backed lines
};

// An immutable, read-only view of the document text at one version.
//
// Unchanged lines reference the read-only file mapping (also shared by the live
// model); changed lines reference a reference-counted SharedLineText shared with
// the live model. Building a snapshot copies no text (it only Retains), and a
// later edit of a shared line copy-on-writes, leaving this snapshot untouched.
//
// The snapshot does not own the file mapping: it must be released before the
// file mapping is closed/reloaded, and before the owning TextMemPool is reset.
class TextSnapshot : public syntax::TextSource {
public:
  TextSnapshot() = default;
  explicit TextSnapshot(TextMemPool* pool) : _pool(pool) {}
  ~TextSnapshot() override { Release(_pool); }

  TextSnapshot(const TextSnapshot&) = delete;
  TextSnapshot& operator=(const TextSnapshot&) = delete;

  void Reserve(int lines) {
    const size_t n = lines > 0 ? static_cast<size_t>(lines) : 0u;
    _lines.reserve(n);
    _line_start.reserve(n + 1);
  }

  // Retains `shared` (when non-null) and appends the line, keeping the byte
  // offset table up to date so Finish() is O(1) (a single build pass). `len`
  // only feeds the offset table; the per-line length is the difference between
  // consecutive offsets.
  void AddLine(const unsigned char* data, int len, SharedLineText* shared) {
    if (shared != nullptr) shared->Retain();
    _line_start.push_back(_total_size);
    _lines.push_back(SnapshotLine{data, shared});
    _total_size += static_cast<uint32_t>(len);
  }

  // Appends the end-of-text sentinel; must be called after all AddLine calls.
  void Finish() { _line_start.push_back(_total_size); }

  // --- syntax::TextSource -------------------------------------------------
  uint32_t Size() const override { return _total_size; }
  int LineCount() const override { return static_cast<int>(_lines.size()); }
  uint32_t LineStartByte(int row) const override {
    if (_line_start.empty()) return 0;
    if (row <= 0) return _line_start[0];
    if (row >= static_cast<int>(_line_start.size())) return _line_start.back();
    return _line_start[row];
  }

  const unsigned char* LineData(int row, int* len) const override {
    if (row < 0 || row >= static_cast<int>(_lines.size())) {
      *len = 0;
      return nullptr;
    }
    *len = static_cast<int>(LineLen(row));
    return _lines[row].data;
  }

  char ByteAt(uint32_t offset) const override {
    if (_lines.empty()) return '\0';
    int row = RowOf(offset);
    while (row < static_cast<int>(_lines.size())) {
      const uint32_t start = _line_start[row];
      const uint32_t len = LineLen(row);
      if (offset >= start && offset < start + len) {
        return static_cast<char>(_lines[row].data[offset - start]);
      }
      if (start > offset) break;
      ++row;
    }
    return '\0';
  }

  void Copy(uint32_t offset, uint32_t len, std::string& out) const override {
    out.clear();
    if (_lines.empty() || len == 0) return;
    int row = RowOf(offset);
    uint32_t pos = offset;
    while (row < static_cast<int>(_lines.size()) && len > 0) {
      const uint32_t start = _line_start[row];
      const uint32_t line_len = LineLen(row);
      if (pos >= start && pos < start + line_len) {
        uint32_t take = start + line_len - pos;
        if (take > len) take = len;
        out.append(reinterpret_cast<const char*>(_lines[row].data) + (pos - start), take);
        pos += take;
        len -= take;
      } else {
        if (pos < start) pos = start;
        // pos is on an empty/short line (or already past it): advance to the next.
        const uint32_t next = start + line_len;
        if (pos < next) pos = next;
      }
      ++row;
    }
  }

  const char* ReadChunk(uint32_t, uint32_t row, uint32_t column,
                        uint32_t* bytes_read) const override {
    if (row >= _lines.size()) {
      *bytes_read = 0;
      return nullptr;
    }
    const uint32_t line_len = LineLen(static_cast<int>(row));
    if (column >= line_len) {
      *bytes_read = 0;
      return nullptr;
    }
    *bytes_read = line_len - column;
    return reinterpret_cast<const char*>(_lines[row].data) + column;
  }
  // ------------------------------------------------------------------------

  uint64_t Version() const { return _version; }
  void SetVersion(uint64_t version) { _version = version; }

  // Releases every retained SharedLineText. Safe to call more than once.
  void Release(TextMemPool* pool) {
    if (pool == nullptr) return;
    for (const SnapshotLine& line : _lines) {
      if (line.shared != nullptr) line.shared->Release(pool);
    }
    _lines.clear();
    _line_start.clear();
    _total_size = 0;
  }

private:
  // Byte length of `row`, derived from consecutive `_line_start` entries. The
  // last row falls back to `_total_size` so it also works before Finish().
  uint32_t LineLen(int row) const {
    const int n = static_cast<int>(_lines.size());
    if (row < 0 || row >= n) return 0;
    const uint32_t start = _line_start[row];
    const uint32_t end = (row + 1 < static_cast<int>(_line_start.size()))
                             ? _line_start[row + 1]
                             : _total_size;
    return end > start ? end - start : 0;
  }

  int RowClamped(int row) const {
    if (row < 0) return 0;
    if (row >= static_cast<int>(_lines.size())) return static_cast<int>(_lines.size()) - 1;
    return row;
  }

  // Last row whose start is <= offset.
  int RowOf(uint32_t offset) const {
    auto it = std::upper_bound(_line_start.begin(), _line_start.end(), offset);
    int row = static_cast<int>(it - _line_start.begin()) - 1;
    if (row < 0) row = 0;
    if (row >= static_cast<int>(_lines.size())) row = static_cast<int>(_lines.size()) - 1;
    return row;
  }

  TextMemPool* _pool = nullptr;
  std::vector<SnapshotLine> _lines;
  std::vector<uint32_t> _line_start;  // lineCount + 1 entries; last == Size()
  uint32_t _total_size = 0;
  uint64_t _version = 0;
};

}  // namespace editor_model
