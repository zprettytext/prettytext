# 文本快照（TextSnapshot）说明

`textbuffer/TextSnapshot.h`

> 定位：**某一版本文档文本的只读视图**。给 tree-sitter 解析、高亮查询、增量 diff 用。
> 它不拥有文本：未变行共享文件映射或 `SharedLineText`，改过的行与活模型共享 `SharedLineText`。
> `SharedLineText` 本体见 `SHARED_LINE_TEXT.md`；整体方案见 `VERSION_SHARING_DESIGN.md`。

---

## 1. 里面有什么

### 1.1 数据结构

```cpp
struct SnapshotLine {
  const unsigned char* data = nullptr;  // UTF-8 文本（已越过 head_pad）
  SharedLineText* shared = nullptr;     // 持有引用；映射行为 nullptr
};

class TextSnapshot : public syntax::TextSource {
  std::vector<SnapshotLine> _lines;     // 每行一条（16B/行，不再存 len）
  std::vector<uint32_t> _line_start;    // lineCount + 1 项，最后一项 == Size()
  uint32_t _total_size = 0;             // 全部字节数
  uint64_t _version = 0;                // 构建时的 TextModel::_modifyIndex
  TextMemPool* _pool = nullptr;         // 释放 SharedLineText 用的池
};
```

> **每行字节数不单独存**：`len(row) == _line_start[row+1] - _line_start[row]`（最后一行为 `_total_size - _line_start[row]`），
> 由私有 `LineLen(row)` 派生。这样 `SnapshotLine` 只有两个指针（16B），`_line_start` 保持紧凑（4B/行，二分查找 cache 友好）。

### 1.2 三个「行」相关约定

- **一行以 `\n` 结尾**，最后一行的 `\n` 可有可无；行字节数（`LineLen(row)`，即相邻 `_line_start` 之差）含这个 `\n`。
- 尾随 `\n` **不会**多出一个空行（`LineCount() == _lines.size()`）。
- `_line_start` 有 `lineCount + 1` 项：`_line_start[row]` 是行首字节偏移，`_line_start[lineCount] == _total_size`。

### 1.3 文本字节来自哪里

| 行的来源 | `data` 指向 | `shared` |
|---|---|---|
| 未改过的行（文件映射） | 映射里的 `_offset`（按偏移共享） | `nullptr` |
| 改过的行（池/共享行） | `SharedLineText::Data()` | 持有引用（`Retain`） |

所以**构建快照不复制文本**：映射行直接引用，池行第一次 `MakeShareable()` 时拷一次、之后只 `Retain`。

---

## 2. 接口

### 2.1 只读接口（`syntax::TextSource`，快照的对外身份）

```cpp
uint32_t Size() const;                       // _total_size
char ByteAt(uint32_t offset) const;          // 二分定位行后取字节
void Copy(uint32_t offset, uint32_t len, std::string& out) const;  // 可跨行
int  LineCount() const;
uint32_t LineStartByte(int row) const;       // row 超界会 clamp 到末尾哨兵
const unsigned char* LineData(int row, int* len) const;
const char* ReadChunk(uint32_t byte_index, uint32_t row, uint32_t column,
                      uint32_t* bytes_read) const;  // TSInput.read 用：返回该行剩余字节
```

### 2.2 构建/管理接口（只有 `TextModel` 用）

```cpp
void Reserve(int lines);                     // 预留 _lines/_line_start 容量
void AddLine(const unsigned char* data, int len, SharedLineText* shared);  // Retain + 追加
void Finish();                               // 追加行尾哨兵（O(1)）
uint64_t Version() const; uint64_t SetVersion(uint64_t);
void Release(TextMemPool* pool);             // 释放所有 SharedLineText 引用
```

---

## 3. 谁在什么时候用它

### 3.1 构建（UI 线程，150ms 防抖后）

`TextModel::BuildSnapshot()`：

1. 去重：`_snapshot->Version() == _modifyIndex && LineCount() == _lines` → 直接复用，不重建；
2. 逐行 `line.MakeShareable()`，`AddLine(shared ? shared->Data() : line.Buffer(), line.GetLength(), shared)`；
3. `SetVersion(_modifyIndex)` + `Finish()`，然后 `_snapshot = std::move(snapshot)`，旧的引用计数归零释放。

同一时刻通常 1~3 个快照存活：`TextModel::_snapshot`、服务 `HighlightCache::source_`、以及可能一个待解析任务的 source。

### 3.2 解析（worker 线程）

`TextModel::RequestHighlight` → `SyntaxService::ParseAsync(guid, _snapshot, version, cb)`，`RunTask` 里：

| 用途 | 调用 |
|---|---|
| 行数统计 | `source->LineCount()` → `ParseStats::line_count` |
| 大文件保护 | `source->Size() > kMaxParseBytes`（16MB）→ 不建树 |
| 真正喂给 tree-sitter | `TreeSitterParser::Parse/ParseIncremental` → `MakeInput(&source)` → `TSInput.read` → `TextSourceRead` → `source->ReadChunk(...)` |
| 增量 diff | `old_source = cache.GetSource()`；`ComputeTextEdit(*old_source, *task.source, edit)`（`LineCount/LineData/LineStartByte/ByteAt`）；`PointAtByte` 换算行列 |
| 保存供后续查询 | `HighlightCache::Update(tree, ..., source, stats)` → `source_` |

### 3.3 高亮查询 / 折叠 / 括号匹配（UI 线程，按可见范围）

`HighlightCache` 持 `source_`，`ComputeRuns` / `ComputeFolds` / `ComputeBracketMatch` 用它：

- `LineStartByte(row)` / `LineStartByte(row+1)` → 这一行的字节区间；
- `ByteAt()` → 字符列 ↔ 字节互转（`ByteAtChar`）、判定 `\n`；
- `Size()` / `LineCount()` → 边界。

### 3.4 查询捕获与括号扫描

`TreeSitterParser::Highlight` / `CollectCaptures` / `FindBracketMatch` 用 `text.Size()`、`text.ByteAt()`、`text.Copy()`（读 capture 文本、谓词比较、扫括号）。

### 3.5 另一实现：`StringTextSource`

`syntax/TextSource.h` 里的 `StringTextSource` 是同一接口的「连续字符串」实现，给 `ParseSync`/测试用；`TextSnapshot` 是编辑器侧的按行/共享实现。

---

## 4. 生命周期与约束

- **必须先于 `TextMemPool` 释放**：`Release(pool)` 会对每行 `SharedLineText::Release(pool)`，池没了就不能再释放。
- `TextModel` 在 `~TextModel` / `LoadConstBuffer` / `Reset` 里的顺序都是：
  `SyntaxService::CloseDocument(guid)`（等 worker、丢 cache 引用）→ `_snapshot.reset()` → 再动 `_memPool` / 文件映射。
- 快照是 `std::shared_ptr<const syntax::TextSource>`，由模型、服务 cache、待解析任务共同持有；引用归零即析构并释放行引用。
- `SetVersion` 只在 `BuildSnapshot` 调；`Version()` 用于「文档没变就复用旧快照」。

---

## 5. 什么时候「不该」用它

- **写文本**：快照是只读的，永远不要修改它指向的字节（要写就先让活模型 COW）。
- **按 UTF-16/宽字符索引**：接口全是 **UTF-8 字节**；列↔字节换算由调用方（`ByteAtChar`）负责。
- **当作完整文档历史**：它只保存**一个版本**（靠 `_lines` 里共享的行），没有版本链。

---

## 6. 不变量 / 坑

1. `_line_start.size() == _lines.size() + 1`，最后一项 `== _total_size`。
2. `LineLen(row)`（`_line_start[row+1]-_line_start[row]`）含行尾 `\n`；`ReadChunk` 返回「该行从 column 起的剩余字节」，tree-sitter 据此推进到下一行。
3. `AddLine` 会 `Retain`；漏掉 `Release`（或池先释放）会泄漏/悬空。
4. `Reserve` 不 `Reserve` 也不影响正确性，只是省 realloc。
5. 去重依赖 `Version() == _modifyIndex`：`BuildSnapshot` 之前若内容变了而版本没变，会错误复用（当前所有编辑路径都会 `IncModifyIndex`，正常不会发生）。
6. 映射行 `shared == nullptr`、`data` 指向映射：池/映射释放前快照必须已经释放。

---

## 7. 相关文件

- `textbuffer/TextSnapshot.h`：快照本体。
- `textbuffer/SharedLineText.h` / `SHARED_LINE_TEXT.md`：每行字节的共享/COW。
- `textbuffer/TextModel.cpp`：`BuildSnapshot`、`RequestHighlight`、`Reset/LoadConstBuffer/~TextModel`。
- `syntax/TextSource.h`：`TextSource` 接口 + `StringTextSource`。
- `syntax/SyntaxService.cpp`：`ParseAsync`/`RunTask`（喂给 tree-sitter、建 cache）。
- `syntax/TreeSitterParser.cpp`：`MakeInput`/`TextSourceRead`（`TSInput`）、`Highlight`/`CollectCaptures`/`FindBracketMatch`。
- `syntax/HighlightCache.{h,cpp}`：持有 `source_`，按需 `LineStartByte/ByteAt`。
- `syntax/TextEditDiff.h`：`ComputeTextEdit`/`PointAtByte`（用新旧两个 `TextSource` 求增量编辑）。
- `textbuffer/VERSION_SHARING_DESIGN.md`：整体方案与 Step 1–4。
