# P8 预研：`index_` 用红黑树（`PrettyUtils/base/algorithm/RedBlackTree.h`）是否合适

> 状态：**历史决策记录**。当时的 `index_` 已演化为当前 `LocalIndexProvider` 的 ordered index；
> 当前实现见 `docs/explorer-code-guide.md`。
>
> 结论：**不建议**。红黑树解决的是"增量插入要快"，但我们的瓶颈不在这里；
> 它会带来 **+205~235 MB 内存**、**扫描变慢 3–6 倍**、**读路径要加锁**，而且这个头文件**只有节点，没有容器**，还要自己写一层。
> 若确实想要"树级增删 + 数组级遍历"，推荐 **分块有序数组（chunked sorted array）**，代价只有 1% 内存。

---

## 1. 先看这个头文件本身

| 项 | 现状 |
|---|---|
提供的类型 | **只有 `RBTreeNode<T,P>`**；没有 `RBTree`/`Set`/`Map` 容器，没有 root 持有者、没有 size |
插入/删除 | `rbInsertLeft/rbInsertRight`（调用者先自己找到位置）、`rbDelete`、`fixInsert` |
查找 | **没有** `find/lower_bound/search`；只有 `leftest/righttest/next` |
遍历 | `next()`（迭代，好）；`iterate(cb)`（**递归 + 每节点一次 `std::function` 调用**，390 万节点时不可用） |
SENTINEL | `static RBTreeNode* SENTINEL`（声明在类里，需要用户定义并初始化；**全局共享**） |
内存布局 | `T leftDelta + T selfDelta + P payload + int color + 3 指针` = 24 B 指针 + 4~12 B 数据 + 对齐 ⇒ **40 B/node**，再加 `malloc` 头（Windows 16 B）≈ **56 B/node** |
线程安全 | 无；旋转会改动指针，**读者不能与写者并发遍历** |
元数据 | `leftDelta/selfDelta` 是为"子树聚合量"设计的（`updateTreeMetadata` 向上走）。我们只需要集合语义，得喂一个空 delta 类型 |

即：**要接入就得自己写 200~300 行包装**（root/size/Sentinel 初始化、按比较器 insert/erase、lower_bound、owning 分配器、迭代器），并补测试。

---

## 2. 用我们真实的量级算账（3,931,899 条）

| 维度 | 现在的扁平数组 `std::vector<RecId>` | 红黑树（按 56 B/node） |
|---|---|---|
**内存** | **15.7 MB**（4 B/条） | **~220 MB**（+205 MB） |
**启动构建** | 并行排序 **300–400 ms**（19 线程） | 390 万次"查找+插入+再平衡"，单线程 ≈ **1.5–3 s**（且难并行） |
**整库扫描**（每次输入都做） | 顺序内存 ≈ 2 ms + 逐行取记录的随机访问 | **遍历指针链**：390 万 × ~80 ns ≈ **+300 ms**（用 `iterate()` 更差） |
**增量更新**（每批几十~几百条） | 过滤墓碑 O(n) 15–25 ms + 排序新的 k 条 + `std::merge` O(n) ~3 ms | **O(k log n) ≈ 0.2 ms** ← **唯一明显优势** |
**并发** | 数组整体 swap，读者**零锁** | 旋转改指针 ⇒ 必须读写锁，扫描期间写者阻塞 |

增量更新的优势换来的收益量级：每 2.5 s 省 ~20 ms ≈ **CPU 的 1%**；
而代价是常驻内存 +205 MB、每次按键扫描 +300 ms 量级。**得不偿失**。

> 注：`+300 ms` 是"遍历树"的开销；现在的扫描已经是"顺序读 index_ + 每条一次随机 `rec(id)`"，
> 用户实测 `*` 查询 ~29 ms/1.2M（≈90 ms/3.9M），树化后会涨到 300–400 ms —— 直接破坏"打字跟手"。

---

## 3. 如果目标是"增删查改方便"，有更合适的结构

| 方案 | 插入成本 | 遍历成本 | 内存 | 说明 |
|---|---|---|---|---|
A 现状：扁平数组 + 批量 merge | O(n) per batch（15–25 ms） | **最快**（顺序） | **4 B/条** | 已被实测证够用 |
**B 分块有序数组**（chunked / rope：每块 4096 个 id） | **O(chunk) memmove ≈ µs** | 接近顺序（块内连续） | ~4.1 B/条 | 推荐：树级插入 + 数组级遍历 |
C B+ 树（叶子是数组页） | 同 B | 同 B | ~4.5 B/条 | Everything 的做法；实现量更大 |
D 数组 + 墓碑留在表里（不清理） | **O(log n) 二分定位 + O(k) 插入** | 顺序，但扫描时跳过死项 | 4 B/条 + 死项 | 想"完全不做 O(n) 过滤"时最省事 |

**D 其实能消掉现状唯一弱点**：批量更新时不再做 O(n) 的墓碑过滤（死项留在数组里，扫描时按 `attrs`/`nextVersion` 跳过），
插入用二分 + memmove（k 条一批 ≈ k×15 MB/2 的 memmove，其实也不便宜）。
**B 是折中最佳**：把数组切成块，插入只 memmove 一个块（~16 KB），遍历仍是"按块顺序读"。

---

## 4. 还有一条更省事的路：让"排序"留在 MMF 里

按执行计划 §7（S2）的设想：**`index_` 由服务端构建并写进映射**（服务端是唯一写者、有增量 merge 的现成代码，也有 CPU 余量）。
那样客户端根本不需要 `index_`：只映射这块有序的 `RecId[]`（4 B/条，390 万 = 15.7 MB，仍是顺序遍历），
换代时一起重写。**任何树结构都不需要**，客户端内存还能再降 15 MB。

---

## 5. 建议

1. **P8 客户端 `index_` 仍用扁平有序数组**（现状）；
2. 若担心"增量更新时的 O(n) 过滤"，按 **D**（死项留在表里、扫描时跳过）或 **B**（分块数组）改，成本 100 行以内；
3. 若坚持要树：**不要直接用这个头文件**（它没有容器、没有查找、`iterate` 递归 + `std::function`），
   要么补 200–300 行包装 + owning 分配器（池化，否则 390 万次 `malloc` 只会更慢），要么换 `std::map`/`absl::btree_map` 这类成熟容器；
4. **真正值得投入的是 S2**（把有序表放进 MMF），它同时解决"启动构建 300–400 ms"和"增量维护"两件事。

---

## 6. 如果仍要评估"树 + 池化分配器"的最佳情况

假设节点池化（每块 64K 节点，无 `malloc` 头）：节点 40 B → 390 万 = **156 MB**（仍 +140 MB）。
insert 仍是 22 次指针跳（~10–20 ns/跳，多数命中 L2/L3）≈ 0.3 µs → 一批 200 条约 0.06 ms ✓。
遍历仍在 ~150–250 MB 的指针网络上跳，**每次遍历 ≈ 200–300 ms**。
结论不变：**内存与扫描代价换那 1% 的 CPU，不划算。**

---

## 7. 重新评估：参照 `EditorRBTree.h` 的"**块树**"模式（推荐方向）

看过 `projects/editor/EditorModel/core/EditorRBTree.{h,cpp}` + `textbuffer/TextBlock.h` 后，结论要修正：
**它不是"一个节点一条记录"的树，而是"一个节点一个 64 元素的块 + 子树计数"**，也就是我前面说的 B+ 树形态。

```cpp
#define TEXT_BLOCK_ITEM_COUNT 64           // 每块 64 条
class TextBlockDelta { int _lines, _logicLines, _byteOffset; };   // 子树聚合量
using EditorRBTreeNode = RBTreeNode<TextBlockDelta, TextBlock>;  // T=聚合, P=块

// 按"第几行"定位：用 leftDelta 做 rank 搜索，O(log 块数)
int EditorRBTree::getOffsetAt(int line) { ...x->leftDelta.GetLines() > line... }
```

关键点：**树的节点数 = 记录数 / 64**。3.93M 条 → **61,400 个块节点**，而不是 393 万个节点。

### 7.1 按我们的量级算账

| 维度 | 扁平数组（现状） | 一节点一条的 RB 树 | **块树（64/块，参照 EditorRBTree）** |
|---|---|---|---|
节点/块数 | — | 3,931,899 | **61,400** |
**内存** | **15.7 MB** | ~220 MB | **≈19 MB**（15.7 MB ids + 3.4 MB 节点/vector 头） |
按 rank 取第 i 行（`RowAt`） | **O(1)** | O(log n)≈22 跳 | O(log 61400)≈16 跳（~1 µs，屏内 50 行 ≈ 50 µs，可忽略） |
按名字插入 k 条 | O(n) merge + O(n) 过滤（15–25 ms/批） | 0.3 µs/条 | **~1 µs/条**（块内二分 + ≤64×4 B 的 memmove；满则 split，摊还很低） |
整库遍历（每次按键） | 顺序 ≈2 ms | 指针链 ~300 ms | **块内连续（每块 256 B）**，≈10–20 ms |
并发 | 数组整体 swap，读者**零锁** | 需读写锁 | 需读写锁（扫描持读锁 10–20 ms，期间更新等） |

**这就是"树级增删 + 数组级遍历"**，而且内存只比扁平数组多 ~3.4 MB（+22%），不像逐条 RB 树那样 +200 MB。

### 7.2 具体设计（如果走这条路）

```cpp
struct Block {                       // 一个叶子块
    RecId ids[kBlockCap];            // kBlockCap = 64..512（建议 256 起步再实测）
    uint32_t n;                      // 块内元素数
    // 排序键不额外存：比较时用 rec(ids[i]) 的 compareName
};
using Node = RBTreeNode<SubtreeCount /*u32 元素总数*/, Block>;
// 子树聚合 = 元素个数（不是"块数"），这样 rank 访问才是 O(log 块数)

insert(key):
    ① 从 root 找"最后一个 firstKey <= key 的块"（O(log 块数)）
    ② 块内 lower_bound（块内元素有序）→ memmove 插入
    ③ 若 n == cap → 从中间 split 成两块，把新块插到树里，向上更新子树计数
erase(key): 块内 memmove 删除；若块过空（< cap/4）→ 与邻块合并（或懒合并）
rank(i):    沿 leftDelta 走（同 getOffsetAt）
iterate():  用 next() 走块链（不要用 RBTreeNode::iterate：它是递归 + 每节点 std::function）
```

需要写的是 **块容器的 key 有序插入 / split / 合并 / rank 访问 / 迭代器**，约 **250–350 行 + 测试**；
`RBTreeNode` 的旋转、再平衡、`updateTreeMetadata` 可以直接复用（但注意上面的坑）。

### 7.3 从 `EditorRBTree` 直接照搬要注意的三点

| 坑 | 说明 |
|---|---|
`iterate(cb)` 是**递归 + 每节点一次 `std::function`** | 61,400 块还能接受，但应当用 `next()` 迭代；否则每块一次虚调用 |
`SENTINEL` 是模板的 **static 成员**，需要定义并初始化，且**全局共享** | 多棵树/多线程要小心；建议初始化一次后只读 |
没有"按比较器查找"的入口，`getOffsetAt` 是行号专用、`InsertLeft/Right` 也不做比较 | 我们的"按名字定位块"必须自己写（块的 firstKey 比较） |
线程安全 | 旋转改指针 ⇒ 读者不能并发遍历；用 `std::shared_mutex`（读=扫描，写=增量） |

### 7.4 结论与优先级

| 方案 | 内存 | 扫描 | 增量 | 工作量 |
|---|---|---|---|---|
**S2：服务端把有序 `RecId[]` 写进 MMF** | 客户端 0（映射 15.7 MB） | **最快** | 服务端维护 | 中（扩 MMF 布局 + 服务端 merge） |
**块树（本节的 64/256 块）** | **19 MB** | 10–20 ms | **~1 µs/条** | 250–350 行 |
块数组（2 层，无树平衡） | 16 MB | 顺序 | 块内 memmove | 150 行 |
扁平数组（现状） | **15.7 MB** | **2 ms** | O(n)/批 | 0 |
逐条 RB 树（上一版评估的那个头文件） | 220 MB | 300 ms | 0.3 µs | 200–300 行包装 |

**建议顺序：S2 → （若客户端仍需自建）块树 → 块数组 → 现状数组**。
如果 P8 确定"客户端自己维护 name 序"，那么**块树就是最佳选择**，`EditorRBTree` 的模式可以直接借鉴（但要按 §7.3 修三处）。

---

## 8. 块大小 64 → 1024 的评估（结论：**可以，而且更好**，但树的必要性也下降了）

按 3,931,899 条计算：

| 项 | 64/块 | **1024/块** | 4096/块 |
|---|---|---|---|
块数 | 61,400 | **3,840** | 960 |
块节点开销（56 B） | 3.4 MB | **215 KB** | 54 KB |
ids 本体 | 15.7 MB | 15.7 MB | 15.7 MB |
**总内存（块内内联数组）** | ~19 MB | **~15.9 MB** | ~15.8 MB |
rank 搜索（`RowAt`） | 16 跳 + 块内 O(1) | **12 跳** + O(1) | 10 跳 |
块内二分 | 6 次比较 | **10 次** | 12 次 |
单条插入的 memmove | 128 B | **~2 KB（≈70–150 ns）** | ~8 KB |
一批 200 条分散到 ~10 块 | 10×128 B | **10×4 KB ≈ 40 KB ≈ 1–2 µs** | 10×16 KB ≈ 6 µs |
整库遍历（扫描） | 61,400 次指针跳 ≈ +5 ms | **3,840 次 ≈ +0.3 ms** | 960 次 ≈ +0.1 ms |

**关键变化：块数从 6.1 万降到 3.8 千**，于是：

1. **遍历几乎等于顺序读**：3,840 次跳 + 15.7 MB 连续读 ≈ **2.3 ms**（扁平数组 ~2 ms）——扫描性能基本回到现状；
2. **内存基本等于扁平数组**：15.7 MB ids + 215 KB 节点 = **15.9 MB**；
3. **块内 memmove 仍然很便宜**：单条平均 2 KB（~100 ns），一批 200 条 ≈ 1–2 µs；
4. **split 更罕见**：1024 满才分裂，分裂成本 = 拷 512 条（2 KB）。

### 8.1 两个实现要点

| 要点 | 建议 |
|---|---|
块内存储 | **内联固定数组** `RecId ids[1024]`（4 KB/节点）而不是 `std::vector`，避免每块 24 B 头 + 堆块松弛（1024 容量按 75% 装载会浪费 ~5 MB）；4 KB 也正好是页大小，缓存/TLB 友好 |
分裂/合并阈值 | 满 **(1024)** 时从 512 处 split；块内元素 **< 256** 时与邻块合并（否则长期增删后碎片化严重） |
批量插入优化 | 一批到来时**先按目标块分组**，每块只做一次 memmove（200 条最多 10 次 4 KB，而不是 200 次）——把 15–25 ms 的 O(n) 过滤彻底变成 ~µs |

### 8.2 重要推论：块 = 1024 时，**RB 树本身可以不要了**

3,840 个块的话，"定位块"用**二级数组**就够了：

```
blocks[]              // 有序块数组（每块 1024 ids，块内有序）
firstKeys[] / prefix[] // 每块首键 + 前缀元素数（3,840 × 4 B ≈ 15 KB，常驻 L2）
```
- 定位：对 `firstKeys` 二分 = 12 步，**全在 15 KB 数组里 → 全部命中 L1/L2**（比 12 次指针跳更可预测）；
- rank 访问：对 `prefix[]` 二分 = 12 步（同上），块内再 +offset；
- 插入：块内 memmove（2 KB）+ 若 split 则 `blocks[]`/`prefix[]` 各 memmove 一块（4 KB + 4 B），
  3,840 块的数组搬移 ≈ 一次性 15 KB ≈ 1 µs，且 split 摊还很稀；
- **没有旋转、没有 SENTINEL、没有递归遍历、没有静态成员** → 代码量降到 **~120–150 行**，且完全可测。

也就是说：**块越大，树的收益越小**。64/块（6.1 万块）时树有意义；1024/块（3.8 千块）时
"有序块数组 + 前缀和"更简单、更快、更好维护。

### 8.3 建议

| 选择 | 评价 |
|---|---|
**1024/块 + 二级数组（无 RB 树）** | ✅ **推荐**：15.9 MB、扫描 2.3 ms、插入 ~1 µs、代码 ~150 行 |
1024/块 + RB 树（复用 `EditorRBTree` 模式） | 可行，但在这个块数下树的平衡几乎用不到，只多了实现与并发复杂度 |
64/块 + RB 树 | 只有在"块内 memmove 成为瓶颈"时才更优（我们的量级不是） |

沿用 §7.4 的优先级：**S2（服务端把有序表放进 MMF）> 1024 块二级数组 > 块树 > 现状数组 > 逐条 RB 树**。

---

## 9. 已实现：`mmf/mmf_block_index.h`（1024 块 + 二级数组）

```cpp
class BlockIndex {                          // 名字序 RecId 索引，无树
  static constexpr size_t kCap = 1024;      // 每块 1024 个 id（4 KB，页友好）
  std::vector<std::unique_ptr<Block>> blocks_;   // Block = { uint32_t ids[1024]; uint32_t n; }
  std::vector<uint32_t> firstKeys_;              // 块首键（定位块）
  std::vector<size_t>   prefix_;                 // 前缀元素数（rank 访问）
  void setLess(Less);                            // (name, parentFrn, frn) 由调用方提供
  void rebuild(vector<RecId>&);                  // 批量构建：排序后整块打包
  RecId at(size_t rank) const;                   // O(log 块数)
  size_t insert(RecId); void insertBatch(vector<RecId>&); bool erase(RecId);
  template<class Fn> void forEach(Fn&&) const;   // 块内连续 → 顺序读
  std::string verify() const;                    // 全量不变量自检
  size_t bytes() const;
};
```

`Rebuild` 满块打包，`insert` 走"定位块 → 块内二分 → memmove（≤4 KB）"，满 1024 才 split（从 512 处切），
块 < 256 与邻块合并。**没有旋转、没有 SENTINEL、没有递归遍历**。

### 9.1 自检结果（`mmfidx_test.cpp`，独立程序）

| n | 块数 | 构建 | 2000 次批量插入 | 1000 次随机删除 | 内存 | 校验 |
|---|---|---|---|---|---|---|
60,000 | 117 | — | 2.08 ms | 0.39 ms | 0.5 MB（7.9 B/id） | **PASS** |
400,000 | 781 | 94 ms | 7.04 ms | 1.22 ms | 3.1 MB（8.0 B/id） | **PASS** |
**3,931,899** | **3,840** | **107.8 ms** | — | — | **15.1 MB** | **PASS** |

- **整库顺序遍历 3.9M：1.60 ms**（扁平数组约 2 ms，几乎无差）；
- `at(rank)` 抽样与 `std::sort` 参考序完全一致；
- 增量插入/删除后 `verify()` 通过，且与参考序逐条一致。

> 注意内存是 **8 B/id** 而不是 4 B：split-at-full 后平均填充率 ~50%，块内是固定数组。
> 想压到 ~5.3 B/id 可改成 **B 树式 2/3 分裂**（满时把 2/3 留给新块）；当前量级 15.1 MB 已与扁平数组同量级，
> 暂不做。

### 9.2 开发中修掉的 3 个 bug（记下来避免重犯）

| bug | 现象 | 原因 |
|---|---|---|
`rebuild` 里 `blocks_.push_back(std::move(blk))` 之后又读 `blk->ids[0]` | 立即 AV（空指针读） | **use-after-move**；改成先取 firstKey 再 move |
split 后总是往"下半块"插入 | 40 万条规模下块间失序（`verify` 报 blocks overlap） | `lo` 是在**满块**上算的；split 后要按 `lo >= half` 决定插 b 还是 b+1，偏移要减 half |
测试里把 `verify()` 写进 for 循环 | 40 万条时"卡住" | `verify` 是 O(n)，套循环变成 O(n²)（测试自身的 bug） |

### 9.3 下一步（P8 接线）

1. 客户端 `LocalIndexProvider` 用它替换 `std::vector<RecId> _ids`：
   - 启动/换代：`rebuild(所有 live 且 current 的 RecId)`；
   - 增量：`insertBatch(新增)` + `erase(失效)`（`tombstone || nextVersion != 0`）；
   - `RowAt(rank)` → `at(rank)`；扫描 → `forEach`。
2. 比较器 = `(nameFold, parentFrn, frn)`（与 §5.2 的排序键一致）；
3. 并发：扫描（`forEach` 1.6 ms / 3.9M）持读锁，增量持写锁（`std::shared_mutex`）。
