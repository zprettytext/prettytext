# SharedLineText 设计与实现

`textbuffer/SharedLineText.h`（header-only，无 .cpp）

> 定位：一行的文本字节的「不可变 + 引用计数」形态。让同一行文本能被**活模型**和
> **只读解析快照**同时引用，写入方必须先 Copy-on-Write。
> 上层背景见 `VERSION_SHARING_DESIGN.md`（方案 B）；本文只讲 `SharedLineText` 本身。

---

## 1. 为什么需要它

编辑器里一行的字节有**三种存放形态**（`ZWLINE_MEM_MODE`，见 `NormalLine.h`）：

| 形态 | 含义 | 谁拥有 | 能共享吗 |
|---|---|---|---|
| `LINE_MEM_MODE_FILEBUF = 0` | 指向文件映射（`_offset`），只读 | 文件映射 | **本来就是共享的**（按偏移引用） |
| `LINE_MEM_MODE_POOL = 1` | `TextMemPool` 里一块可写缓冲 | 该行独占 | 不能（会被原地改写） |
| `LINE_MEM_MODE_SHARED = 2` | `SharedLineText*`，不可变 + 引用计数 | 引用计数 | **可以**（本文对象） |

只有映射形态天然能共享。`SharedLineText` 就是把后两种形态也变成可共享形态：
一旦创建就**不再原地修改**，活模型和快照各持一个引用；谁要写就先 `Clone`（COW）。

它解决的目标是：`TextModel` 每次重解析前要构造一个**只读文本版本**递给 tree-sitter，
不希望为此复制整个文档。没有它就只能把「改过的行」整份拷贝进快照。

---

## 2. 内存布局

对象头和文本字节在**同一块** `TextMemPool` 分配里，所以「发布/释放」是一次分配、一次原子操作：

```
 TextMemPool 分配块 (pool->malloc_buffer)
 ┌──────────────────────────────┬─────────────┬───────────────────────────┐
 │  SharedLineText 对象头        │  head_pad   │  capacity 个文本字节        │
 │  _refs | _len | _capacity |   │  (保留前缀)  │  Data() 从这里开始          │
 │  _head_pad                    │             │                           │
 └──────────────────────────────┴─────────────┴───────────────────────────┘
 ^ RawBase()                     ^ Data() = RawBase() + _head_pad
```

- `_refs`：`std::atomic<int>`，初值 **1**（创建者的那一份引用）。
- `_len`：有效文本字节数（**不含** `head_pad`）。
- `_capacity`：分配里能容纳的文本字节数（≥ `_len`），用于原地增长（`ReserveSpace` 不扩容时可复用）。
- `_head_pad`：文本前的保留前缀，取值来自 `TextLineTrait::_len_head_pad`（`TextModel` 构造/`SetPreLineLen` 设置）。
  `Buffer()` 返回的正是 `Data()`（已经越过该前缀）。

对象头大小 = `std::atomic<int>` + 3×`int` = **16 字节**（按 4/8 对齐后仍为 16）。每个共享行额外占用 = 16 + `head_pad` + `capacity`。

---

## 3. API 与语义

```cpp
class SharedLineText {
  static SharedLineText* Create(TextMemPool* pool, int head_pad,
                                const unsigned char* data, int len, int capacity = -1);

  const unsigned char* Data() const;      // RawBase() + head_pad（只读文本）
  const unsigned char* RawBase() const;   // 分配基址
  int Length() const;                     // == _len
  int Capacity() const;                   // == _capacity
  int HeadPad() const;                    // == _head_pad

  unsigned char* MutableData();           // 仅 IsShared()==false 时有效
  unsigned char* MutableRawBase();        // 仅 IsShared()==false 时有效
  void SetLength(int len);                // 仅 IsShared()==false 时有效

  void Retain();                          // _refs++（relaxed）
  void Release(TextMemPool* pool);        // fetch_sub(1)==1 时析构 + pool->free_buffer
  bool IsShared() const;                  // _refs > 1（relaxed）

  SharedLineText* Clone(TextMemPool* pool) const;  // 复制一份当前字节的新对象（仍不共享）
};
```

要点：

- **`Create` 会拷贝** `data` 的 `len` 字节（`head_pad` 前缀清零），所以调用后源缓冲可以随意处置。
- `capacity < len` 时会提升为 `len`；`capacity` 通常传 `len`（精确分配）或原 `Capacity()`（原地复用）。
- `Clone` 只是 `Create(pool, _head_pad, Data(), _len, _capacity)`，即**保容量复制**。
- `Release` 必须传**同一个** `pool`（对象就分配在它上面）。计数归零前对象一直有效，归零后析构 + 归还 pool 空闲链。
- `IsShared()` 表示「除我之外还有人持有」：`true` → 不能原地写，先 `Clone`。

---

## 4. 与行模型的集成

### 4.1 指针放在哪

- **非 buf 行**（`NormalLine`，`IsBufLine()==false`）：`_line_data` 解释为 `SharedLineText*`，`_mem_mode = LINE_MEM_MODE_SHARED`，`_len` = 字节数。
- **buf 行**（`BufferLine`，有 ex-item / wrap / collapse 等）：`BufferLine::_shared` 持有 `SharedLineText*`，`BufferLine::_data` 指向 `_shared->MutableRawBase()`，`BufferLine::_len` = 字节数，`_head->_mem_mode = LINE_MEM_MODE_SHARED`。

`TextLine::Buffer()` / `RawBuffer()` 会按形态返回 `MutableData()` / `MutableRawBase()`。
`NormalLine::SetLength` / `BufferLine::SyncSharedLength` 在写完 `_len` 后，把同一个 `SharedLineText::_len` 也同步过去（前提是已独占，见 §5）。

### 4.2 升级为共享：`TextLine::MakeShareable()`

`BuildSnapshot()` 逐行调用它来决定「这行能不能被快照共享」：

| 当前形态 | 返回 | 副作用 |
|---|---|---|
| 非 buf + SHARED | 已有对象 | 无 |
| 非 buf + POOL | 新建的 `SharedLineText` | 拷贝该行字节，`_line_data` 改成对象，`_mem_mode = SHARED` |
| 非 buf + FILEBUF | `nullptr` | 映射行「按偏移」共享，不需要对象 |
| buf + 已有 `_shared` | 已有对象 | 无 |
| buf + POOL | 新建对象 | `_shared = 对象`，`_data = MutableRawBase()`，mode 改 SHARED |
| buf + FILEBUF | `nullptr` | 同上 |

即 **POOL 行第一次被快照引用时会拷贝一次**，之后每个新快照只是 `Retain`（不再拷）。

### 4.3 转成 BufferLine：`TextLine::ConvertToBufferLine()`

非 buf 行因为要挂 ex-item（wrap/collapse/http…）转成 `BufferLine` 时，如果原来是 SHARED，
直接把 `_line_data` 里的指针**移交**给 `BufferLine::_shared`（**不 Retain**，所有权转移，引用数不变）。

---

## 5. Copy-on-Write 规则（最关键）

**不变量：任何「写」发生前，被写的 `SharedLineText` 必须 `IsShared()==false`（独占）。**

写入路径都会先做唯一化：

| 位置 | 行为 |
|---|---|
| `TextLine::SetLength` | 若该行 SHARED 且 `IsShared()`，先 `ReserveSpace(len, true)` 克隆，再改长度 |
| `TextLine::ReserveSpace` | SHARED 时：`IsShared()` 或 `Capacity()<len` → `Create` 一份新对象（旧数据 + 更大 capacity），`Release` 旧对象 |
| `BufferLine::EnsureUnique` | `_shared && IsShared()` → `Create` 复制，`Release` 旧对象，`_data` 指向新基址 |
| `BufferLine::ReserveLength` | 先 `EnsureUnique`，再按需要换一个更大 capacity 的对象 |
| `BufferLine` 的 `Insert/Delete/...` | 先 `EnsureUnique`，改完后 `SyncSharedLength()` 同步 `_len` |
| `NormalLine::SetLength` | 写完 `_len` 后同步 `SharedLineText::_len`（此刻已独占） |

`MutableData()` / `SetLength()` 只允许在 `IsShared()==false` 时调用——这是内部约定，不是运行时检查。

---

## 6. 快照如何用它

`TextSnapshot`（`textbuffer/TextSnapshot.h`）每行是：

```cpp
struct SnapshotLine {
  const unsigned char* data;   // SharedLineText::Data() 或映射偏移
  SharedLineText* shared;      // 持有引用；映射行为 nullptr
};
// 行字节数不存：len(row) == _line_start[row+1] - _line_start[row]
```

- `AddLine(data, len, shared)`：`shared->Retain()` 后记录。
- 快照被释放时（`TextSnapshot::Release(pool)` / 析构）：对每个 `shared` 调 `Release(pool)`。

因此**同一份字节可以同时被模型（1 个引用）和 N 个快照引用**：
快照构造零文本拷贝（只 Retain），模型后续编辑该行时才 COW。

---

## 7. 引用计数生命周期

```
POOL 行 ──MakeShareable()──► SharedLineText(_refs=1)   ← 模型持有 1
                                   │
             BuildSnapshot: Retain │ (_refs=2)          ← 快照持有 1
                                   │
   模型再次命名同一行(Retain) 或   │   Worker 释放旧快照: Release
   编辑该行(IsShared → Clone)      │   (_refs 回到 1)
                                   ▼
                        无引用时 Release → 析构 + free_buffer
```

释放点：

- **删行**：`TextModel::ReleaseLine`（非 buf SHARED → `Release`；buf → `BufferLine::DeInit` → `FreeLineMem` → `Release`）。
- **重置/析构**：`TextLine::FreeLineMemory`、`BufferLine::FreeLineMem`。
- **快照**：`TextSnapshot::Release`。

**顺序要求**：快照必须先于 `TextMemPool` 释放。`TextModel` 在 `~TextModel` / `LoadConstBuffer` / `Reset` 里都是
「先 `SyntaxService::CloseDocument`（等 worker、丢 cache 引用）→ `_snapshot.reset()` → 再动 `_memPool`/映射」。

后台 30 秒的 `ReleaseHighlightCaches` **不**关闭文档、**不**释放 `_snapshot`：它只丢高亮内存（
`SyntaxHighlightData::ReleaseMemory` + `SyntaxService::ReleaseMemory`，后者在 UI 线程释放 cache 的 `source_` 引用），
所以不涉及「快照先于池」的顺序。

---

## 8. 不变量清单

1. `SharedLineText` 一旦 `IsShared()` 就**只读**；写入方要么独占、要么先 `Clone`。
2. `_refs` 初值 1；`Release` 用同一个 `pool`，计数归零才真正 `free_buffer`。
3. `_head_pad` / `_capacity` 创建后固定；增长时 `Create` 要带上旧 `head_pad` 和足够的 `capacity`。
4. `Data()/Length()` 是快照读到的内容，必须与「该行当时的字节」一致（靠 COW 保证）。
5. `BufferLine::_data == _shared->MutableRawBase()`，且 `BufferLine::_len == _shared->Length()`（由 `SyncSharedLength` 维持）。
6. `MakeShareable()` 不改变字节内容（第一次只做一次拷贝），FILEBUF 行不建对象。
7. `ConvertToBufferLine` 对 SHARED 行是**所有权转移**（不 Retain、不 Release）。

---

## 9. 线程模型

- `Retain` / `Release` / `IsShared` 都是 `std::atomic`，可跨线程。
- **读方（快照）** 只调 `Data()` / `Length()`（const），字节不会在其脚下改变（写方永远是独占写）。
- **写方（活模型）** 在 UI 线程；编辑器写入前的 `IsShared()` 检查和实际写入不是原子操作，但：
  - 并发的引用变化只可能来自 worker **释放旧快照**（`Release`）；
  - 若检查时看到 `true` → 多克隆一次（安全）；
  - 若看到 `false` → 说明 worker 已不再持有该对象（安全）。
  - `Retain` 只发生在 `BuildSnapshot()`（UI 线程，与写方同线程），不会并发。
- 结论：共享后的字节是**不可变**的，读写可安全并发；唯一要守的是「写前独占」这条纪律。

---

## 10. 常见坑

- **忘了 COW**：在 `IsShared()==true` 时直接写 `MutableData()` → 污染快照，高亮/解析读到旧版本内容。
- **`SyncSharedLength` 前没 `EnsureUnique`** → 改到别人也引用的对象长度。
- **错用 pool**：`Release`/`Create` 必须用创建它的 `TextMemPool`；`_memPool.Reset()` 之后不能再 `Release`。
- **只 `Retain` 不 `Release`** → 泄漏（计数永远 ≥1，行删除/清空都回收不掉）。
- **`ConvertToBufferLine` 后再 `Release` 原指针** → 重复释放（该路径是所有权转移）。
- **增长时丢掉 `head_pad`/`capacity`** → 越界或前缀被覆盖；`Create` 要显式传旧 `head_pad`。

---

## 11. 相关文件

- `textbuffer/SharedLineText.h`：对象本体。
- `textbuffer/TextSnapshot.h`：快照按 `Retain`/`Release` 引用它。
- `textbuffer/TextModel.cpp`：`BuildSnapshot()`、`ReleaseLine`/`ReleaseLineRange`/`ReleaseNodeLines`、`Reset/LoadConstBuffer/~TextModel`。
- `line/NormalLine.h` / `NormalLine.cpp`：`LINE_MEM_MODE_SHARED`、`SetLength`、`InitLine`。
- `line/BufferLine.{h,cpp}`：`_shared`、`EnsureUnique`、`ReserveLength`、`SyncSharedLength`、`FreeLineMem`、`DeInit`。
- `line/TextLine.{h,cpp}`：`MakeShareable`、`ConvertToBufferLine`、`ReserveSpace`、`SetLength`、`Buffer`/`RawBuffer`、`FreeLineMemory`。
- `textbuffer/TextMemPool.h`：对象所在的分配池（现为 PrettyUtils 的 `ZwEditMemPool` 的别名，`editor_model::TextMemPool = ZwEditMemPool`）。
- `textbuffer/VERSION_SHARING_DESIGN.md`：整体方案与 Step 1–4。
