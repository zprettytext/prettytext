#pragma once

#include "TextSource.h"

#include <cstdint>
#include <cstring>

namespace syntax {

// A tree-sitter point (row, byte column), without depending on tree-sitter types.
struct TextEditPoint {
  uint32_t row = 0;
  uint32_t column = 0;
};

// One contiguous edit that turns the old text into the new text.
struct TextEdit {
  uint32_t start_byte = 0;
  uint32_t old_end_byte = 0;
  uint32_t new_end_byte = 0;
  TextEditPoint start_point;
  TextEditPoint old_end_point;
  TextEditPoint new_end_point;
};

// Byte offset -> point. Matches tree-sitter's row model, where a trailing '\n'
// advances the row even though the editor's line list has no extra empty line.
inline TextEditPoint PointAtByte(const TextSource& source, uint32_t byte) {
  TextEditPoint point;
  const int rows = source.LineCount();
  if (rows <= 0) return point;
  const uint32_t size = source.Size();
  if (byte > size) byte = size;

  int lo = 0;
  int hi = rows - 1;
  while (lo < hi) {
    const int mid = lo + (hi - lo + 1) / 2;
    if (source.LineStartByte(mid) <= byte) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }

  const uint32_t line_start = source.LineStartByte(lo);
  int line_len = 0;
  source.LineData(lo, &line_len);
  const uint32_t column = byte - line_start;
  if (column >= static_cast<uint32_t>(line_len)) {
    const bool ends_with_newline =
        line_len > 0 &&
        source.ByteAt(line_start + static_cast<uint32_t>(line_len) - 1) == '\n';
    point.row = ends_with_newline ? static_cast<uint32_t>(lo) + 1 : static_cast<uint32_t>(lo);
    point.column = ends_with_newline ? 0 : static_cast<uint32_t>(line_len);
  } else {
    point.row = static_cast<uint32_t>(lo);
    point.column = column;
  }
  return point;
}

// Builds a conservative single edit that turns `old_src` into `new_src`: the
// common line prefix/suffix is kept and everything between is replaced. This is
// exact for one contiguous change and still a valid (if larger) description when
// several edits happened since the last parse, so tree-sitter reparses more but
// stays correct.
inline void ComputeTextEdit(const TextSource& old_src, const TextSource& new_src,
                            TextEdit& edit) {
  const int old_rows = old_src.LineCount();
  const int new_rows = new_src.LineCount();

  const auto lines_equal = [](const TextSource& a, int ra, const TextSource& b, int rb) {
    int la = 0;
    int lb = 0;
    const unsigned char* da = a.LineData(ra, &la);
    const unsigned char* db = b.LineData(rb, &lb);
    if (la != lb) return false;
    if (la == 0) return true;
    // Unchanged lines share their storage across snapshots (mapping offset or
    // the same SharedLineText), so pointer identity is an exact and cheap
    // equality test here; different storage is re-compared byte-wise.
    if (da == db) return true;
    return std::memcmp(da, db, static_cast<size_t>(la)) == 0;
  };

  int first = 0;
  const int min_rows = old_rows < new_rows ? old_rows : new_rows;
  while (first < min_rows && lines_equal(old_src, first, new_src, first)) ++first;

  int last_old = old_rows - 1;
  int last_new = new_rows - 1;
  while (last_old >= first && last_new >= first &&
         lines_equal(old_src, last_old, new_src, last_new)) {
    --last_old;
    --last_new;
  }

  edit.start_byte = old_src.LineStartByte(first);
  edit.old_end_byte =
      last_old >= first ? old_src.LineStartByte(last_old + 1) : edit.start_byte;
  edit.new_end_byte =
      last_new >= first ? new_src.LineStartByte(last_new + 1) : edit.start_byte;
  edit.start_point = PointAtByte(old_src, edit.start_byte);
  edit.old_end_point = PointAtByte(old_src, edit.old_end_byte);
  edit.new_end_point = PointAtByte(new_src, edit.new_end_byte);
}

}  // namespace syntax
