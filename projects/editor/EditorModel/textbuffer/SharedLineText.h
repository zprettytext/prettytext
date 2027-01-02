#pragma once

#include "editor/model/EditorModelDefine.h"
#include "TextMemPool.h"

#include <atomic>
#include <cstring>
#include <new>

namespace editor_model {

// Immutable, reference-counted line text.
//
// A line's bytes are currently stored in three shapes (see
// VERSION_SHARING_DESIGN.md): a read-only range of the file mapping, a mutable
// pool buffer on NormalLine, or BufferLine::_data. Only the mapping shape is
// naturally shareable. SharedLineText is the shareable shape for the other two:
// once created it is never mutated, so the live model and a read-only parsed
// snapshot can both reference it. A writer must Clone (copy-on-write) first.
//
// Object header and text bytes live in one TextMemPool allocation, so publish /
// release is a single allocation and a single atomic.
class SharedLineText {
public:
  // Copies `len` bytes of `data` after `head_pad` reserved bytes. `capacity` (>= len)
  // is how many text bytes the allocation can hold; it lets Reserve grow in place
  // without reallocating. Returns nullptr when the pool allocation fails.
  static SharedLineText* Create(TextMemPool* pool, int head_pad, const unsigned char* data,
                                int len, int capacity = -1) {
    const int pad = head_pad > 0 ? head_pad : 0;
    if (capacity < len) capacity = len;
    void* mem = pool->malloc_buffer(
        static_cast<int>(sizeof(SharedLineText)) + pad + capacity, false);
    if (mem == nullptr) return nullptr;

    SharedLineText* self = new (mem) SharedLineText();
    self->_len = len;
    self->_capacity = capacity;
    self->_head_pad = pad;
    if (pad > 0) std::memset(self->MutableRawBase(), 0, static_cast<size_t>(pad));
    if (data != nullptr && len > 0) {
      std::memcpy(self->MutableData(), data, static_cast<size_t>(len));
    }
    return self;
  }

  // Text bytes (after the head pad). Immutable.
  const unsigned char* Data() const { return RawBaseAt(this) + _head_pad; }
  // Allocation base (before the head pad).
  const unsigned char* RawBase() const { return RawBaseAt(this); }

  int Length() const { return _len; }
  int Capacity() const { return _capacity; }
  int HeadPad() const { return _head_pad; }

  // Only valid while IsShared() is false.
  unsigned char* MutableData() { return RawBaseAt(this) + _head_pad; }
  unsigned char* MutableRawBase() { return RawBaseAt(this); }
  void SetLength(int len) { _len = len; }

  void Retain() { _refs.fetch_add(1, std::memory_order_relaxed); }

  void Release(TextMemPool* pool) {
    if (_refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      this->~SharedLineText();
      pool->free_buffer(this);
    }
  }

  bool IsShared() const { return _refs.load(std::memory_order_relaxed) > 1; }

  // Copy-on-write target: a fresh, unshared copy of the current bytes.
  SharedLineText* Clone(TextMemPool* pool) const {
    return Create(pool, _head_pad, Data(), _len, _capacity);
  }

private:
  SharedLineText() = default;
  ~SharedLineText() = default;
  SharedLineText(const SharedLineText&) = delete;
  SharedLineText& operator=(const SharedLineText&) = delete;

  static unsigned char* RawBaseAt(SharedLineText* self) {
    return reinterpret_cast<unsigned char*>(self) + sizeof(SharedLineText);
  }
  static const unsigned char* RawBaseAt(const SharedLineText* self) {
    return reinterpret_cast<const unsigned char*>(self) + sizeof(SharedLineText);
  }

  std::atomic<int> _refs{1};
  int _len = 0;
  int _capacity = 0;
  int _head_pad = 0;
};

}  // namespace editor_model
