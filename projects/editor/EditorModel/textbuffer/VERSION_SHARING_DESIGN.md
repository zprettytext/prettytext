# 文本多版本共享设计（方案 B）

> 状态：**Step 1a/1b 已完成**（`SharedLineText` / `LINE_MEM_MODE_SHARED` / `MakeShareable` / COW）；
> **Step 2 已完成**（`TextSnapshot` 只读快照）；**Step 3 已完成**（`syntax::TextSource` + `TSInput`
> 解析 + 查询从快照读，已删除 `HighlightCache::text_`）。
> 目标：让 `TextModel` 支持「当前版本 + 最近解析版本」共存，使 tree-sitter 不再需要整串
> `HighlightCache::text_` 拷贝，且增量解析可以直接基于版本做。
> 本文档只覆盖 **Step 1（行文本可共享）** 及后续步骤的接线方案，先不动 RB 树的持久化。

---

## 1. 现状：单版本已经「映射共享 + 改动行独占」

一行的文本现在有三种存储形态：

| 形态 | 判定 | 数据位置 | 可变性 |
|---|---|---|---|
| 文件映射 | `!IsBufLine() && _mem_mode == LINE_MEM_MODE_FILEBUF` | `_originFileBuf + _offset` | 只读，天然可共享 |
| Mem pool | `!IsBufLine() && _mem_mode == LINE_MEM_MODE_POOL` | `_line_data`（pool 分配） | 可变，单属主 |
| BufferLine | `IsBufLine()` | `_p_buffer_line->_data` | 可变；`_head->_mem_mode` 再决定它指向映射还是 pool |

- 「文件映射」形态是零拷贝、只读、可跨版本共享的 —— 这正是方案 B 的基础。
- 行组织为 `EditorRBTree`（节点是 64 行的 `TextBlock`，带 `_byteOffset` 增量），
  按字节偏移找行是 O(log n)。
- 编辑路径：`TextLine::ReserveSpace()` 把 FILEBUF/POOL 行升级为可写缓冲；之后
  `TextLine::Insert/Delete` 通过 `GetBufferLine()`（**浅拷贝** `BufferLine`，共享 `_data`）
  原地改字节。

**结论**：只有 FILEBUF 形态已可共享；POOL / BufferLine 形态是原地可变、单属主，
多版本共存会互相破坏。Step 1 要解决的就是把它们变成「不可变、引用计数、写时复制」。

---

## 2. Step 1 的核心对象：`SharedLineText`

新增 `textbuffer/SharedLineText.h`：

- 一次 pool 分配同时容纳对象头 + 文本字节；
- `_refs` 原子引用计数，初值 1；
- `Data()/Length()` 一旦创建不可变；
- `Retain()` / `Release(pool)`；`Clone(pool, head_pad)` 做写时复制；
- `IsShared()` 用于判断是否需要 COW。

```cpp
SharedLineText* t = SharedLineText::Create(pool, /*head_pad=*/0, data, len);
t->Retain();          // 快照持有一份
...
if (t->IsShared()) {  // 写入前
  SharedLineText* c = t->Clone(pool, 0);
  t->Release(pool);
  t = c;
}
```

FILEBUF 形态不需要 `SharedLineText`：它本来就是「指向只读映射」的不可变引用，
快照只需保存 `{offset, len}`。

---

## 3. 集成方案（Step 1b）

统一表示：在 `NormalLine` 的空闲 `_mem_mode` 值上新增一种模式，并让 `BufferLine`
也持有同一个对象。

```
LINE_MEM_MODE_FILEBUF = 0   // 只读映射，可共享
LINE_MEM_MODE_POOL    = 1   // 单属主 pool 缓冲（保留）
LINE_MEM_MODE_SHARED  = 2   // 不可变、引用计数：_line_data 解释为 SharedLineText*
```

**为什么需要新 mode？** `_mem_mode` 的语义是「`_line_data`/`_data` 指向什么」：
FILEBUF = 映射偏移，POOL = 裸 pool 指针。而 POOL 不能直接改写成 `SharedLineText*`，因为：

- `NormalLine::InitLine()` 用**一个静态 `lineData[128]`** 表表所有空行，它不是 pool 分配、
  也不是 `SharedLineText`；新增 `TextBlock::InsertLines` 会大量调用 `InitLine`。
- 到处都按「裸缓冲」使用 `_line_data`（长度在 `_len`、地址直接 `+_len_head_pad`）。

所以用 `_mem_mode == 2` 来区分「裸 pool」和「refcounted 对象」，与两者共存，改动面最小。
另一种选择是「POOL 一律等于 `SharedLineText*`」，不需要新 mode，但必须把静态空行改成
一个不朽的 `SharedLineText`（或单独一个 mode 给空行），并且每个 pool 行都多一个对象头。

注意：`_mem_mode` 对 buf 行也复用（`BufferLine._head->_mem_mode` 标记 `_data` 的归属），
所以 SHARED 同样能表达「buf 行的 `_data` 是共享对象」。

需要改的触点：

1. **读取路径**（`TextLine::Buffer/RawBuffer/GetLength/FreeLineMemory`、
   `NormalLine::GetByteLen/SetLength`）：`_mem_mode == SHARED` 时经
   `SharedLineText::Data()/Length()` 取值；`Buffer(trait)` 仍返回 `Data()`（已达 head_pad 之后）。
2. **写入路径**（`TextLine::ReserveSpace`、`TextLine::Insert/Delete` 前的
   `GetBufferLine`）：SHARED 或共享的 `BufferLine` 先 `Clone()` 再写。
   FILEBUF 已经是「分配新缓冲再拷贝」，天然 COW，不用动。
3. **`BufferLine`**：`_data` 若来自 pool，改为持有 `SharedLineText*`（`_head->_mem_mode == SHARED`），
   释放走 `Release`；`ReserveLength` 需要时 `Clone`。
4. **创建点**（`TextlineLoadHelp`、`TextLine::ReserveSpace`、`TextLine::Init`、
   `TextLine::ConvertToBufferLine`）：pool 形态统一改为 `SharedLineText::Create`。
5. **释放点**（`BufferLine::FreeLineMem/DeInit`、`TextLine::FreeLineMemory`）：
   `free_buffer(_data)` → `Release(pool)`；`SharedLineText::Release` 在计数归零时
   `free_buffer(self)`。

### 行删除的释放（已修复）

- 原先 `TextModify::DeleteLines` 只对 `NormalLine` 描述符做 `memmove` 再 `Delete(node)`，
  **不释放**被删行的 pool 缓冲 / `BufferLine` / ex-items / `SharedLineText` 引用；
  只有 `ReserveLength` 重分配和整池 `_memPool.Reset()` 会回收，长时间/反复 Format 会持续增长。
- 现在：`TextModel::ReleaseLine(NormalLine&)` 释放单行资源（`BufferLine::DeInit` + `free_buffer`
  对象 / `SharedLineText::Release` / `free_buffer(_line_data)`；FILEBUF 不拥有、跳过）；
  `ReleaseLineRange/ReleaseNodeLines` 在 `TextModify::DeleteLines` 的两处 `memmove` 之前，
  以及 `TextModel::DeleteTextNode` 里调用。`free_buffer` 归还给 pool free list，可复用。
- 安全性：`BuildSnapshot` 对每一行都调 `MakeShareable`，所以被快照引用过的行一定是
  SHARED（或 FILEBUF）；删除时 `Release` 只减活行引用，快照那份保留，不悬空。
- 前置修复：`NormalLine::InitLine()` 不再用共享的静态 `lineData[128]`，改为 `_line_data = nullptr`
  （空行无 owned 缓冲），`TextLine::Buffer/RawBuffer` 对 null 返回一个只读占位（`gEmptyLineBuffer`），
  `ReserveSpace` 加 null 保护；`BufferLine::DeInit` 的 ex-items 从 `free()` 改为 `free_buffer()`。
  否则 `free_buffer(static)` / `_getValidBufferLen(nullptr)` 会出错。

**不变量**：任何「写入」发生前，被写的那份 `SharedLineText` 必须 `IsShared() == false`。

### 集成时的坑（已确认）

- **`_len` 的含义分行型**：非 buf 行 `_len` = 字节长度；buf 行 `_len` = 逻辑/子行数，
  真正的字节长度是 `_p_buffer_line->_len`（见 `NormalLine.cpp` 的
  `GetSubLines/SetLength/GetByteLen`）。SHARED 只作用于**非 buf 行**，所以 `_len` 仍是字节长度；
  但 `SetLength` 必须同时更新 `SharedLineText::_len`（只在唯一化之后调用）。
- **`NormalLine::InitLine()` 用了一个静态 `lineData[128]` 表示所有空行**。这是既有的
  「全局只读共享」，集成时要么保持不动，要么也换成 `SharedLineText`，但绝不能对它写入。
- **`BufferLine._data` 的归属由 `_head->_mem_mode` 决定**：`FILEBUF` 时它指向映射、不拥有；
  只有 `POOL` 时才由 pool 拥有。`FreeLineMem` 已按此判断，换成 `Release` 时不能破坏这个条件。
- **`GetBufferLine()` 是浅拷贝**（`bufferLine = *_p_buffer_line`，共享 `_data`）：
  因此必须在浅拷贝**之前**对原始 `BufferLine`/`SharedLineText` 做唯一化，浅拷贝之后写的是同一份唯一缓冲。

风险点：
- `GetBufferLine()` 的浅拷贝会复制 `SharedLineText*`；因此必须在浅拷贝**之前**
  对原对象做唯一化，浅拷贝后写的是同一份唯一缓冲，语义不变。
- `BufferLine` 对象本身也是 pool 分配、目前只做整池回收；若要让快照持有
  `BufferLine` 对象，则需要对象级回收 —— 但推荐快照只持有 `SharedLineText*`，
  不持有 `BufferLine`（快照不需要 ex-items / 渲染缓存）。

---

## 4. 实现细节（Step 1 / 2 / 3）

### Step 1：行文本可共享（已完成）

- `SharedLineText`：一次 pool 分配装对象头 + pad + 文本；原子 `_refs`；`Retain/Release/IsShared/Clone`；
  `Create(pool, head_pad, data, len, capacity)`、`Data/RawBase/Length/Capacity/HeadPad/SetLength`。
- `NormalLine` 新增 `LINE_MEM_MODE_SHARED = 2`：非 buf 行 `_line_data` 存 `SharedLineText*`；
  buf 行由 `BufferLine::_shared` 持有（`_data` 指向其 raw base，`_len` 与对象同步）。
- 读：`TextLine::Buffer/RawBuffer` 加 SHARED 分支；`BufferLine::Buffer/RawBuffer` 因为 `_data`
  仍指向 raw base，不变。
- 写（COW 闸口）：`TextLine::ReserveSpace`（非 buf SHARED）与 `BufferLine::ReserveLength`（buf
  SHARED）在被共享或容量不足时 `Create` 克隆/扩容并 `Release` 旧对象；`BufferLine::EnsureUnique`
  在 `Insert/Delete/DeleteChar` 入口兜底；`TextLine::SetLength` 在改长度前先 COW（覆盖 `SetText`、
  `TextModify` 里的直接截断）。长度同步：`BufferLine::SyncSharedLength` 与 `NormalLine::SetLength`。
- 释放：`BufferLine::FreeLineMem`、`TextLine::FreeLineMemory` 对 SHARED 走 `Release`。
- `TextLine::MakeShareable()`：映射行返回 nullptr（已可用 offset 共享）；pool/buf 行转换为
  `SharedLineText`（不释放旧缓冲，arena 语义）。

### Step 2：只读版本快照（已完成）

- `TextSnapshot : syntax::TextSource`：`vector<SnapshotLine{data, SharedLineText*}>` +
  `_line_start`（`AddLine` 里维护，`lineCount+1` 个绝对字节起点）。每行字节数不单独存，
  由相邻 `_line_start` 之差派生（`LineLen(row)`），所以 `SnapshotLine` 只有两个指针。
  - `AddLine` 对非空 `shared` 做 `Retain`；`Release` 逐个递减；
  - `ByteAt/Copy/LineData/ReadChunk` 走行索引；`ReadChunk` 直接返回某行剩余字节；
  - 行模型与编辑器 `TextLine` 一致：尾随 `\n` **不**产生额外空行。
- `TextModel::BuildSnapshot()`：遍历 live `TextLine`，`MakeShareable()` 后 `AddLine`，然后
  `Finish()` + `SetVersion(_modifyIndex)`。首次快照只对 pool 行做一次 `SharedLineText` 拷贝，
  之后每次解析都是 O(行数) 的 `Retain`，**不拷文本**。
- `_snapshot` 为 `std::shared_ptr<TextSnapshot>`；`Reset/LoadConstBuffer/~TextModel` 先
  `CloseDocument` 再释放，确保在 pool/映射释放前无人再用。

### Step 3：`TSInput` + 从快照查询（已完成）

- **`syntax::TextSource`**：只读接口（`Size/ByteAt/Copy/LineCount/LineStartByte/LineData/ReadChunk`），
  syntax 侧无编辑器依赖；`StringTextSource` 自持文本，供 `ParseSync`/测试。
- **解析**：`TreeSitterParser::Parse/ParseIncremental/ParseInjections` 改用 `TSInput`：
  `MakeInput(&source)` 把 `TextSource*` 作为 payload，`TextSourceRead` 转发到
  `source->ReadChunk(byte_index, position.row, position.column, bytes_read)`。tree-sitter 可多次
  调用拿不同行的 chunk，行缓冲含 `\n`，拼接即全文。
- **查询**：`HighlightCache` 的 `std::string text_` 换成 `std::shared_ptr<const TextSource> source_`；
  `Highlight/CollectCaptures/CaptureText/EvaluatePredicates/FindBracketMatch` 全部改为 `const
  TextSource&`（`text.Size()`、`text.ByteAt()`、`text.Copy()`）。`ByteAtChar` 也用 source。
- **增量 diff**：`syntax/TextEditDiff.h` 的 `ComputeTextEdit(old, new, TextEdit&)` 按**行**做公共
  前/后缀（`LineData` + `memcmp`），产出字节区间 + 点；`SyntaxService` 转成 `TSInputEdit`。
  `PointAtByte` 按 tree-sitter 行模型（尾随 `\n` 前进一行）计算点。
- **生命周期**：快照是 `shared_ptr`，服务 `HighlightCache` 也持有；`TextModel` 在
  `Reset/LoadConstBuffer/~TextModel` 先调 `SyntaxService::CloseDocument(_guid)`。
  `CloseDocument` 会移除该 doc 的待处理任务，并等 worker 完成在跑的任务（`parsing_doc_` +
  `parse_done_cv_`，`parsing_doc_` 在持有 `queue_mutex_` 时设置/清除），保证返回后没有任务再
  持有该 doc 的 `TextSource`，之后 model 才能安全释放 pool/映射。

### Step 4：持久化行结构（未做，可选）

当前快照是「扁平行引用表」，内存 O(行数)（约 24B/行）。若要 O(改动行数) 的引用开销，需要把
`EditorRBTree` 改成持久化（路径复制）或另建行段 rope。一般只需保留 live + lastParsed 两个版本。

---

## 5. 内存与线程

- 快照成本 = O(改动行数) 个 `SharedLineText*` + 被改动行的字节（一般极少），
  FILEBUF 行零成本。
- `_refs` 用原子操作；快照一旦发布即只读，worker 读、UI 写各版本，互不加锁。
- `SharedLineText` 由 `TextMemPool` 分配，所以快照生命周期不能超过 `TextModel`
  （`Reset()` 会整池释放）。若快照要跨 reload 存活，需要把 pool 或该分配提升到
  版本级 arena。
