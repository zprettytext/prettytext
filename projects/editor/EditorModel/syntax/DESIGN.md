# Tree-sitter SyntaxService 设计文档

> 状态：**已评审通过（2026）**，P0 已落地（vendoring + SyntaxService + smoke）
> 决策：core=v0.26.11；smoke 测试放 `projects/gtest_cases`；`namespace syntax`；大文件上限 16 MB
> 目标读者：PrettyText 编辑器/PrettyUtils 维护者

---

## 1. 背景

当前编辑器的语法高亮是自研的**多进程**方案：

- 编辑器进程（`PrettyText.exe` → `EditorModel.dll`）通过命名管道请求 `PrettyTextSrv.exe` 子进程；
- 子进程用自研 trie 词法/语义分析器（`editor/SyntaxParser`，约 6,700 行）全量解析；
- 结果序列化为 `ZwTokenTree`，经共享内存 + zstd 压缩回传，客户端加载后用于绘制。

该方案的问题：语言支持靠 JSON 规则、精度有限（Python/SQL/GN 实际是按 C/C++ 规则近似）、多进程 + 共享内存 + 序列化链路复杂、增量同步逻辑（`ZwTokenSync`）已被整体注释成死代码。

本次改用 **tree-sitter**，并改为**单进程**。

---

## 2. 范围

### 2.1 本次（P0，第一个可交付里程碑）

- 把 **tree-sitter core + tree-sitter-c + tree-sitter-cpp + 官方 queries** vendor 进 3rdparty/tree-sitter；
- 在 EditorModel 内实现一个**最小可编译**的 `syntax::SyntaxService` 公共接口；
- 只支持 **C / C++ 颜色高亮**；
- **单进程**：解析在编辑器进程的工作线程执行，不启动 `PrettyTextSrv` 语法子进程；
- 提供一个 smoke 验证（解析样例源码，断言关键字/注释/字符串/数字/预处理/类型等分类正确）；
- 参考并复用 `D:\work\ai\code-highlight`（自有代码）的数据结构与解析封装思路。

### 2.2 非目标（本阶段不做，后续阶段再做）

| 项 | 计划 |
|---|---|
| 折叠 | **需要**，但排在 P2（本阶段只保留接口扩展点，不实现） |
| 增量解析 | P4（先用 debounce 全量重解析） |
| 懒查询（只查可见行） | P4 |
| 多语言（Python/JS/…） | P3 |
| GN | **放弃**（无官方 grammar，且现为近似高亮） |
| 主题新增语义色（type/operator 等） | P1 或 P3 视需要 |

### 2.3 终局目标

单进程、C/C++ + 主流语言、支持折叠、增量解析、懒查询；彻底删除 `ZwTokenTree`、`PrettyTextSrv` 语法链路、共享内存、zstd token 压缩。

---

## 3. 总体架构（单进程）

```
┌───────────────────────────── PrettyText.exe / EditorModel.dll ─────────────────────────────┐
│                                                                                            │
│  TextModel (权威文本, piece table, 已有 GetTextBuffer / GetByteOffset)                       │
│      │  打开 / 切前台 / 编辑(debounce)                                                      │
│      ▼                                                                                     │
│  SyntaxService (EditorModel 导出)                                                          │
│      ├─ 文档表: doc_id → { TSParser, TSTree, TSQuery*, HighlightCache, language }           │
│      ├─ 1 个 worker 线程: 取快照文本 → ts_parser_parse_string → 执行 query → 写缓存           │
│      └─ 解析完成 → on_updated(doc_id, version) 回调（worker 线程）                           │
│      ▼                                                                                     │
│  GetHighlights(doc_id, firstLine, lastLine) → vector<HighlightSpan>                         │
│      ▼                                                                                     │
│  EditorModel/EditorApp 适配层: HighlightSpan → 每字符 SEMANTICS_* 颜色                       │
│      ▼                                                                                     │
│  LineDrawer::GetDrawLineSyntax (替换原 ZwTokenTree 读取)                                     │
│                                                                                            │
└────────────────────────────────────────────────────────────────────────────────────────────┘
        ✗ 无 PrettyTextSrv 语法子进程   ✗ 无管道 RPC   ✗ 无共享内存   ✗ 无 zstd token 压缩
```

关键点：

1. **syntax 模块不依赖编辑器类型**：`SyntaxService` 只返回自己的 `TokenType` + 字节/行区间；`SEMANTICS_*` 映射放在编辑器适配层（P1）。
2. **单进程 + 工作线程**：tree-sitter 全量解析可能阻塞，必须在 worker 线程执行，完成后由调用方 marshal 到 UI 线程重绘。
3. **后续增量**：`TextModel::GetByteOffset(ZwPoint)`（`EditorModel.cpp:464`）可直接把编辑转换成 `TSInputEdit` 的字节偏移，无需新增模型能力。

---

## 4. 目录布局

放在 `projects/editor/EditorModel/syntax/`，头文件按项目约定用 `"editor/EditorModel/syntax/..."` 引用（include 根为 `projects/`）。

```
projects/editor/EditorModel/syntax/
├─ DESIGN.md                       # 本文档
├─ README.md                       # 使用说明 / vendoring 溯源
├─ SyntaxTypes.h                   # TokenType / HighlightSpan / ParseStats（无 tree-sitter 头）
├─ SyntaxService.h                 # 公共接口（唯一对外 API）
├─ SyntaxService.cpp               # 文档生命周期、worker、缓存管理
├─ TreeSitterParser.h/.cpp         # TSParser/TSQuery RAII 封装、query 执行、predicate
├─ HighlightCache.h/.cpp           # 每文档 TSTree + spans 线程安全缓存
├─ QueryRegistry.h/.cpp            # 语言名 → grammar + 组合 query + capture 映射
├─ EmbeddedQueries.h               # 生成的 query 字符串常量（见 §5.3）
├─ smoke/
│   └─ SyntaxSmoke.cpp             # 最小验证（可选独立 target 或挂到 gtest_cases）
└─ thirdparty/                     # vendored 源码已移至 3rdparty/tree-sitter/（见 §16）
```

> 命名沿用项目已有 PascalCase 头文件风格（参考 `TaskManager.h`/`ProcessSampler.h`）。

---

## 5. Vendoring 计划

### 5.1 依赖清单

| 组件 | 仓库 | 建议版本 | License | 说明 |
|---|---|---|---|---|
| tree-sitter core | github.com/tree-sitter/tree-sitter | **v0.26.11**（已定） | MIT | 支持语言 ABI 15，`TSLanguage` 结构与 grammar 一致 |
| tree-sitter-c | github.com/tree-sitter/tree-sitter-c | **v0.24.2** | MIT | ABI 15（v0.23.4 为 ABI 14，仍兼容） |
| tree-sitter-cpp | github.com/tree-sitter/tree-sitter-cpp | **v0.23.4**（本地已有同名 checkout，ABI 15） | MIT | grammar 大，`parser.c` 约 25 MB |

**版本/ABI 约束（已验证）**：

- 本地 `tree-sitter-cpp` 生成产物 `abi_version = 15`，其 `src/tree_sitter/parser.h` 的 `TSLanguage` 结构与 core **v0.25.10 / v0.26.11 完全一致**（含 `metadata`、`max_reserved_word_set_size`）。
- core **v0.26.11**：`TREE_SITTER_LANGUAGE_VERSION 15`、`MIN_COMPATIBLE 13` → 兼容（v0.25.10 同样兼容，备用）。
- core v0.24.4：最高 ABI 14 → **不兼容，禁止使用**。
- 落地时在 `Initialize()` 里用 `ts_parser_set_language` 的返回值做运行期 ABI 校验（失败返回 false 并记录）。

### 5.2 只 vendor 必要文件（不带动 `.git`/示例/绑定）

```
tree-sitter/            lib/src/*.c, lib/src/*.h, lib/src/*.inc,
                        lib/include/tree_sitter/*.h, LICENSE
tree-sitter-c/          src/parser.c, src/tree_sitter/*.h,
                        queries/highlights.scm, LICENSE
tree-sitter-cpp/        src/parser.c, src/scanner.c, src/tree_sitter/*.h,
                        queries/highlights.scm, queries/injections.scm(可不要),
                        LICENSE
```

- tree-sitter core 的 `lib.c` 会 `#include` 其余 `.c/.inc`，**只编译 `lib.c`**。
- 每个 grammar 需保留其 `src/tree_sitter/parser.h`（生成产物自带，含 ABI 结构定义）。
- 保留三份 `LICENSE`，`README.md` 记录来源 repo / tag / commit / 获取日期（MIT 合规）。

### 5.3 Query 嵌入策略（P0 采用内嵌）

- 运行时读 `queries/<lang>/highlights.scm` 依赖 CWD/安装目录，桌面 app 不可靠；
- P0 用一个小脚本把两个 `.scm` 转成 C++ raw string 常量，写入 `EmbeddedQueries.h`（**生成后入库**，构建不依赖脚本）；
- 若日后要热更新 query，再改为从 `PrettyRes`/AppData 加载。

---

## 6. 构建集成

tree-sitter 的编译已拆分为独立 DLL 工程（core + 各 grammar，见 §16）。本节所列的 C++ 封装
（`SyntaxService.cpp`、`TreeSitterParser.cpp`、`HighlightCache.cpp`、`QueryRegistry.cpp`、
`TreeSitterLanguageLoader.cpp`）现在编译进 `EditorModel.vcxproj`；`PrettyUtils` 不再包含任何
tree-sitter 代码。

- `EditorModel.vcxproj`：保留 `3rdparty\tree-sitter\tree-sitter\lib\include` 头文件路径、对
  `TreeSitterCore` 的引用（x64 配置 `DelayLoadDLLs`），以及三个 grammar 的 build-only 引用。
- tree-sitter core 与各 grammar 分别由 `3rdparty/tree-sitter/` 下的 vcxproj 编译成 DLL。

---

## 7. 公共 API（最小可编译接口）

### 7.1 `editor/EditorModel/syntax/SyntaxTypes.h`

```cpp
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace syntax {

// Tree-sitter capture 归类；与编辑器 SEMANTICS_* 的映射放在编辑器适配层。
enum class TokenType : uint8_t {
  Text = 0, Keyword, Function, FunctionMethod, Constructor,
  Variable, VariableMember, VariableParameter,
  Type, TypeQualifier, Namespace, Number, String, StringEscape,
  Comment, Operator, Punctuation, Preprocessor, Constant, Attribute,
  Error, Unknown, Count,
};

const char* TokenTypeName(TokenType type);

// 字节偏移 + 行号（tree-sitter 原生坐标），不做列转换。
struct HighlightSpan {
  uint32_t start_byte = 0;
  uint32_t end_byte   = 0;   // exclusive
  uint32_t start_line = 0;   // 0-based
  uint32_t end_line   = 0;
  TokenType type      = TokenType::Text;
};

struct ParseStats {
  bool     has_error   = false;
  uint32_t line_count  = 0;
  uint64_t version     = 0;
  uint64_t parse_micros = 0;
};

}  // namespace syntax
```

### 7.2 `editor/EditorModel/syntax/SyntaxService.h`

```cpp
#pragma once
#include "SyntaxTypes.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace syntax {

class SyntaxServiceImpl;

// 进程内单例。所有解析在内部 worker 线程执行；查询在调用线程执行。
class SyntaxService {
public:
  static SyntaxService& Instance();

  // 加载 grammar 与 query（内嵌），幂等。失败返回 false。
  bool Initialize();
  void Shutdown();
  bool IsInitialized() const;

  // language 支持归一化名（"cpp" / "c"）与配置名（"C/C++"）。
  static bool IsLanguageSupported(const std::string& language);

  bool OpenDocument(const std::string& doc_id, const std::string& language);
  bool SetLanguage(const std::string& doc_id, const std::string& language);
  void CloseDocument(const std::string& doc_id);
  bool IsDocumentOpen(const std::string& doc_id) const;

  // 解析完成回调；在 worker 线程触发，调用方负责 marshal 到 UI 线程。
  using UpdateCallback = std::function<void(const std::string& doc_id, uint64_t version)>;

  // 异步全量解析（P0）。同一文档只保留最新一次请求（旧请求作废）。
  void ParseAsync(const std::string& doc_id, std::string text_utf8, uint64_t version,
                  UpdateCallback on_updated = nullptr);

  // 同步全量解析（smoke 测试 / 诊断）。
  ParseStats ParseSync(const std::string& doc_id, const std::string& text_utf8,
                       uint64_t version);

  // 查询与 [start_line, end_line] 相交的高亮区间（主线程安全）。
  std::vector<HighlightSpan> GetHighlights(const std::string& doc_id,
                                           uint32_t start_line, uint32_t end_line) const;
  ParseStats GetStats(const std::string& doc_id) const;

private:
  SyntaxService();
  ~SyntaxService();
  SyntaxService(const SyntaxService&) = delete;
  SyntaxService& operator=(const SyntaxService&) = delete;

  std::unique_ptr<SyntaxServiceImpl> impl_;
};

}  // namespace syntax
```

设计取舍：

- **不暴露 TSTree / TSParser**，tree-sitter 细节全部封闭在实现内。
- **不返回列**：tree-sitter 原生是字节偏移；UTF-8 字节→编辑器列转换放在编辑器适配层（可复用 `code-highlight/render_utils` 的思路，P1 再决定是否搬进来）。
- **回调在 worker 线程**：与现有 `TaskManager::PostWorkerTask` 模型一致，编辑器侧再 `PostUITask` 重绘。

---

## 8. Query 策略（C/C++）

### 8.1 官方组合方式

tree-sitter-cpp 的 `tree-sitter.json` 声明 C++ 高亮由**两个** query 组成：

```
1) tree-sitter-c/queries/highlights.scm     (注释/数字/字符串/运算符/预处理/基本类型…)
2) tree-sitter-cpp/queries/highlights.scm   (函数/类/命名空间/模板/C++ 关键字…)
```

P0 必须**按序拼接**后一次性 `ts_query_new`（否则会像 code-highlight 现状那样缺失注释/数字/预处理高亮）。

### 8.2 Predicate 支持

官方 query 含 `#match?`、`#eq?`、`#any-of?`、`#not-*` 等；tree-sitter C API 不自动求值，必须宿主实现。P0 至少实现：

- `#match?` / `#not-match?`（正则，用 `std::regex`）
- `#eq?` / `#not-eq?`
- `#any-of?` / `#not-any-of?`

其余未识别 predicate：整条 match 丢弃并计数（debug 日志）。

### 8.3 capture → TokenType

`QueryRegistry` 维护 capture 名到 `TokenType` 的前缀映射（`keyword.storage`→Keyword、`function.method`→FunctionMethod、`variable.parameter`→VariableParameter、`type.qualifier`→TypeQualifier…），未知 capture → `Unknown`（不参与最终着色或归为 Text，二者取一，默认 Text）。

### 8.4 重叠与优先级（P0 采用可解释的简化规则）

tree-sitter 高亮依赖"后匹配覆盖前匹配 / 子节点覆盖父节点"。P0 规则：

1. 按 query 执行返回顺序遍历 match（官方 query 已按通用→具体排列）；
2. 对每个 capture，把 `[start_byte, end_byte)` 区间**整体覆盖**写入该文档的每行颜色分段表（后写覆盖先写）；
3. 输出前把相邻同类型分段合并。

> 若验收发现与官方/VS Code 效果差异明显，P2 升级为 tree-sitter CLI 的完整高亮优先级算法。

---

## 9. 线程与生命周期

- `SyntaxService` 内部持有：`std::mutex`（文档表）、`std::thread`（worker）、`std::condition_variable`。
- 每文档缓存：`TSParser`、`TSTree`、`TSQuery*`（grammar 级共享，文档级共享指针）、`HighlightCache`、`language`、`last_version`。
- `ParseAsync`：把 `{doc_id, text, version, callback}` 放入任务槽；同一 doc 的新请求覆盖旧请求（旧 `version` 结果直接丢弃）。文档关闭时丢弃其挂起任务。
- `HighlightCache` 用 mutex 保护；`GetHighlights` 加锁读快照。
- `Shutdown`：停止 worker、join、释放所有 TSTree/TSQuery/TSLanguage 资源。
- 内存：`ParseSync`/`ParseAsync` 的文本用 `std::string` 传入，worker 解析期间持有；解析完成后只保留 TSTree 与 spans。
- 大文件保护：`MAX_PARSE_BYTES`（暂定 16 MB，与现状一致），超限则 `OpenDocument` 仍成功但 `ParseAsync` 直接回调 `has_error=false` 且空高亮，避免内存爆炸。

---

## 10. 与 code-highlight 的复用关系

`code-highlight` 为自有代码，可放心复用，但**不整体照搬**（其 STATUS.md 显示从未编译、query 不完整、有调试 I/O、缺 predicate、query 路径依赖 CWD）。复用清单：

| 复用 | 处理 |
|---|---|
| `highlight_types.h` 的 `TokenType`/`HighlightRange`/`Edit` 设计 | 采纳进 `SyntaxTypes.h`（`Edit` P4 才用） |
| `tree_sitter_parser.*` 的 RAII 思路 | 借鉴并重写，补 predicate / 组合 query / ABI 校验 / 去调试 I/O |
| `highlight_cache.*` | 直接借鉴（线程安全 TSTree + ranges） |
| `render_utils.*` | **保留备选**，P1 做字节→列转换时评估搬入或等价实现 |
| `parser_thread_pool.*` | P0 不需要（单 worker），P4 多语言并发时再评估 |
| `syntax_manager.*` | 借鉴接口形态，替换为本文档的 `SyntaxService` |
| `queries/cpp/highlights.scm` | **不用**（仅 77 行、缺基础 capture），改用官方 c + cpp 组合 |

---

## 11. TokenType → SEMANTICS_* 映射（P1 参考，不在 P0 实现）

| TokenType | SEMANTICS_* |
|---|---|
| Text | SEMANTICS_TEXT |
| Keyword / Preprocessor | SEMANTICS_KEYWORD / SEMANTICS_PEDEFINE |
| String / StringEscape | SEMANTICS_STRING |
| Number | SEMANTICS_NUMBER |
| Comment | SEMANTICS_NOTE |
| Function | SEMANTICS_FUNTION |
| FunctionMethod | SEMANTICS_FUNTION_CALL |
| Constructor / Function(声明语境) | SEMANTICS_FUNTION_DEC |
| Type / TypeQualifier / Namespace | SEMANTICS_KEYWORD（P1 可新增主题槽位） |
| Variable / VariableMember / VariableParameter | SEMANTICS_VARIABLE |
| Constant / Attribute | SEMANTICS_VARIABLE_KNOW |
| Operator / Punctuation | SEMANTICS_TEXT（或 P1 新增槽位） |

> 主题结构 `EditorSetting::Theme::attri_arr[32]`（`EditorModelDefine.h` + `EditorAppDefine.h:44` 的 `COLOR_ADJUST=20`）只有约 13 个可用语义槽位；是否扩展主题留待 P1 决定。

---

## 12. 后续阶段概览

- **P1 EditorModel 集成**：`TextModel`/`LanguageMgrClient`/`EditLanguage` 改为调用 `SyntaxService`；`HighlightSpan` → 每字符 `SEMANTICS_*`；`LineDrawer::GetDrawLineSyntax` 换数据源；删除 `PrettyTextSrv` 语法链路、token RPC、共享内存、zstd。
  - **P1-A（已实现）**：新增 `editor_model::SyntaxHighlightData` + `TextModel::RequestHighlight/GetHighlightData`，`RequestGetFileTokenTree` 触发（独立 150ms 防抖）单进程 tree-sitter 解析；`LineDrawer::ApplyInProcSyntax` 用其结果覆盖每字符颜色。折叠仍走旧 token tree（功能不回归），因此子进程暂时保留。
  - **P1-B（已实现）**：折叠改由 tree-sitter fold query 驱动（`FoldRegion` → `SyntaxService::GetFoldRegions` → `TextModel` 的 `SyntaxHighlightData` 折叠表）；`EditorView::HandleCollapseLine` 与 `LineMarker` 不再使用 token tree。子进程彻底停用：不再调用 `PrettyTextAgentClient::Init()`，`PrettyTextSrv` 已从 sln/slnx 移除，编辑器不再创建 256 MB 共享内存 token tree map，编辑/撤销重做不再发送 token RPC（`RpcGetFileTokenTree`/`RpcSyncFileModify`/`RpcSyncEditRecord`/`RpcCloseFile` 均不再调用）。
  - **P1-C（待做，清理）**：物理删除已失效的 token tree / PrettyTextSrv / 自研 SyntaxParser 代码与 `EditorModel` 对 `SyntaxParser` 的工程引用，回收体积与构建时间。
- **P2 折叠**：用 tree-sitter query 收集 `{}`、`#if/#endif`、块注释区间，替换 `ZwTokenTree` 的 `_lines`/`IsWrapperAbleLine`/`GoNextWrapperAbleToken`。
- **P3 多语言**：按语言逐个 vendor grammar + query（Python/JS/HTML/CSS/XML/PHP/Bash/SQL…），并补 `TokenType` 映射与主题。
  - **JSON 已接入**：`tree-sitter-json` v0.24.8（用 tree-sitter-cli 0.26.11 重新生成为 ABI 15）；查询为 `queries/highlights-json.scm`（键用 `@property` 且置于 `(string)` 之后以赢过通用字符串）；折叠 `object`/`array`；`NormalizeLanguage` 支持 `json/jsonc/json5`。
  - **XML 已接入**：`tree-sitter-grammars/tree-sitter-xml` v0.7.0（用 tree-sitter-cli 0.26.11 重新生成为 ABI 15，含外部 scanner）；查询用上游 `xml/highlights.scm`；折叠 `element`/`doctypedecl`/`Comment`/`CDSect`；`NormalizeLanguage` 支持 `xml/svg/xsd/xslt/xsl/rng`。
  - **YAML 已接入**：`tree-sitter-grammars/tree-sitter-yaml` v0.7.2（ABI 15，含外部 scanner + `schema.core.c`）；高亮用上游 `queries/highlights.scm`（键 `@property`、锚点/别名 `@label`、标量/数字/布尔、指令 `@attribute`）；折叠 `block_mapping`/`block_sequence`/`flow_mapping`/`flow_sequence`/`block_scalar`；`NormalizeLanguage` 支持 `yaml/yml`。
  - **JavaScript 已接入**：`tree-sitter-javascript` v0.25.0（自带 ABI 15）；高亮用上游 `queries/highlights.scm` + `highlights-jsx.scm` + `highlights-params.scm` 合并；折叠 `function_declaration`/`arrow_function`/`method_definition`/`class_declaration`/`statement_block`/`object`/`array`/`jsx_element` 等；`NormalizeLanguage` 支持 `javascript/js/jsx/mjs/cjs`。
  - **TypeScript 已接入**：`tree-sitter-typescript` v0.23.2（ABI 14，用 CLI 0.26.11 + `tree-sitter-javascript@0.23.1` 重新生成为 ABI 15）；高亮 = JS 通用 `highlights.scm` + TS 专属 `queries/highlights.scm`（TS 规则放最后以赢得优先级）；**不能并入 JS 的 `highlights-params.scm`**，因为 TS grammar 把参数包在 `required_parameter`/`optional_parameter` 里，`(formal_parameters (identifier) ...)` 会触发 `TSQueryErrorStructure` 导致整条 query 编译失败；参数高亮由 TS 自己的规则提供；折叠 `interface_declaration`/`enum_declaration`/`type_alias_declaration`/`module`/`abstract_class_declaration` 等；`NormalizeLanguage` 支持 `typescript/ts/mts/cts`。
  - **HTML 已接入**：`tree-sitter-html` v0.23.2（ABI 14，用 CLI 0.26.11 重生成为 ABI 15，含外部 scanner + `src/tag.h`）；高亮 `tag_name`/`attribute_name`/`attribute_value`/`doctype`/`comment`；折叠 `element`/`script_element`/`style_element`/`comment`；`NormalizeLanguage` 支持 `html/htm/xhtml`。
    - **注入**：`<script>` 内容注入 JavaScript（范围 `(script_element (raw_text) @content)`），`<style>` 内容注入 CSS（`(style_element (raw_text) @content)`）；两者作为主 HTML 之后的注入层覆盖颜色。
  - **CSS 已接入**：`tree-sitter-css` v0.25.0（自带 ABI 15，**本地补丁**）；高亮 selectors/属性/函数/at-rule/值类型；折叠 `block`/`rule_set`/`media_statement`/`supports_statement`/`keyframes_statement`/`at_rule`/`comment`；`NormalizeLanguage` 支持 `css`。补丁：`declaration`/`last_declaration` 允许前导 `*`，以支持 IE star hack（`*zoom:1`，Asciidoctor/Doxygen 样式表常用）；上游 v0.25.0 在遇到它后会进入级联错误恢复，导致该点之后的高亮（`property_name` 等结构性 capture）全部丢失（表现为“高亮到某处就停”）。
  - **Rust 已接入**：`tree-sitter-rust` v0.24.0（自带 ABI 15，含外部 scanner）；单独编译为 `TreeSitterRust.dll`（仿照 Cpp）；高亮用上游 `queries/highlights.scm`；折叠 `function_item`/`impl_item`/`trait_item`/`mod_item`/`match_expression`/`if_expression`/`loop_expression`/`while_expression`/`for_expression`/`block`/`macro_definition`/`token_tree`/`declaration_list`/`field_declaration_list`/`enum_variant_list`/`line_comment`/`block_comment`；`NormalizeLanguage` 支持 `rust/rs`。
  - **Python 已接入**：`tree-sitter-python` v0.25.0（自带 ABI 15）；高亮用上游 `queries/highlights.scm`；折叠 `function_definition`/`class_definition`/`if_statement`/`for_statement`/`while_statement`/`with_statement`/`try_statement`/`match_statement`/`list`/`dictionary`/`set`/`tuple`/`parameters`/`argument_list`/`comment`；`NormalizeLanguage` 支持 `python/py/pyi/python3`。
  - **Bash 已接入**：`tree-sitter-bash` v0.25.1（自带 ABI 15）；高亮用上游 `queries/highlights.scm`；折叠 `function_definition`/`compound_statement`/`if_statement`/`for_statement`/`while_statement`/`case_statement`/`do_group`/`subshell`/`command_substitution`/`heredoc_body`/`comment`；`NormalizeLanguage` 支持 `bash/sh/shell`。
  - **小型 grammar 合库**：JSON、XML、JavaScript、TypeScript、HTML、CSS、Python 与 Bash 编入同一个 `TreeSitterBasicLanguage.dll`（每个语言各自导出 `tree_sitter_<lang>` 入口），避免为每种小语言新增一个 DLL；后续 YAML/TOML 等可继续并入。
  - **SQL / PowerShell / Batch 已接入（新模块 `TreeSitterExternLanguage`）**：编入单独的 `TreeSitterExternLanguage.dll`。
    - SQL：`@derekstride/tree-sitter-sql` v0.3.11（ABI 14，用 CLI 0.26.11 重生成 ABI 15，含外部 scanner）；`NormalizeLanguage` 支持 `sql`。
    - PowerShell：`tree-sitter-powershell` v0.26.4（自带 ABI 15，含外部 scanner）；支持 `powershell/pwsh/ps1/psm1/psd1`。
    - Batch：`tree-sitter-batch` v0.11.1（ABI 14，用 CLI 0.26.11 重生成 ABI 15）；支持 `batch/bat/cmd`。
    - 高亮用各自上游 `queries/highlights.scm`；折叠 query 为本地 `fold-sql.scm` / `fold-powershell.scm` / `fold-batch.scm`。
  - **Protocol Buffers 已接入**：`mitchellh/tree-sitter-proto` 0.1.0（ABI 13，用 CLI 0.26.11 + `tree-sitter.json` 重生成 ABI 15，并带本地 grammar 补丁：支持 proto2/proto3、`required`/`extensions`/`extend`/`group`、引号形式的 `reserved` 字段名；上游只认 `syntax = "proto3";`，proto2 文件会整体解析失败、把 `"proto2"` 里的 `to` 误词法成关键字）；高亮 = 上游 `queries/highlights.scm` + 本地 `highlights-proto-extra.scm`（补 proto2 关键字、field/enum/oneof 名字与 `stream`）；折叠用上游 `queries/folds.scm`（`message`/`enum`/`service`）；`NormalizeLanguage` 支持 `proto/protobuf/proto3`。
  - **CMake 已接入**：`uyha/tree-sitter-cmake` v0.7.5（ABI 14 + 外部 scanner，用 CLI 0.26.11 重生成 ABI 15）；高亮用本地 `queries/highlights-cmake.scm`（覆写上游 v0.7.5：上游依赖 nvim 专有的 `#lua-match?` 谓词，本服务遇到未知谓词会保留匹配，导致所有命令参数变 `@constant`、所有行注释变 `@keyword.directive`；本地把两处改成等价的 `#match?`）；折叠用上游 `queries/folds.scm`（`if_condition`/`foreach_loop`/`while_loop`/`function_def`/`macro_def`/`block_def`）；`NormalizeLanguage` 支持 `cmake`；`setting_new.json` 的 `allExt` 同时匹配 `*.cmake` 与 `CMakeLists.txt`。注意 `CMakeLists.txt` 也会被 Text 的 `*.txt` 命中，所以 `EditorSetting::DetectFileLanguageFromPath` 现在先用「去掉前导 `*` 后不含通配符」的模式匹配**文件名**（不依赖语言在设置里的顺序），然后再走原来的通配符全路径匹配。
- **P4 增量/懒查询（已实现）**：
  - **增量解析**：`SyntaxService` 保存每文档上一次的 `TSTree`+文本；下次解析时用新旧文本的公共前/后缀差算出保守 `TSInputEdit`，`ts_tree_edit` + `ts_parser_parse(old_tree)` 复用未变子树（编辑时拷贝一份旧树，避免与 UI 查询竞争；文本改由 `TextSource`/`TSInput` 读取，见 §18.4）。
  - **懒高亮**：`ParseAsync` 只解析并存 `TSTree`+文本+行首字节表；颜色与折叠都改为按可见行范围 `GetHighlightRuns`/`GetFoldRegions` 同步计算（`ts_query_cursor_set_byte_range` + 逐行缓存，换树时失效）。`LineDrawer::StartDraw` 先 `PrefetchHighlightRange` 预热可视块，`ApplyInProcSyntax` 读取结果。
  - 实测 9.5 MB `sqlite3.c`（C 语法）：全量解析 ~0.99 s（含此前折叠查询 0.43 s 已移出）；可视范围颜色 **0.37 ms**（命中缓存 0.011 ms）；追加一行后的增量解析 **0.28 s**。对比改造前全文档 query+转换 ~5 s+。
  - 行号→字节由 `TextSource` 按需提供（`source->LineStartByte(row)`，不再拷贝 `line_starts_` 表）；字节→字符列在服务内部完成（`HighlightRun` 直接返回字符列）。
  - **滚动性能（CMake 等谓词多的 query）**：`CollectCaptures` 的耗时大头是每个 match 的 predicate 求值（CMake 有 ~30 条，其中一条是 100+ 分支的 builtin 命令正则）与 regex_search。现在：
    - `EvaluatePredicates` 对「query + pattern + 引用到的 capture 文本」做结果缓存（`predicate_cache_`，上限 8192，满后整体清空），重复出现的命令名直接命中；`std::regex` 编译加 `std::regex::optimize`。
    - 查询按**连续行块**执行：`HighlightCache::ComputeRuns` 把缺数据的行合并成块（一次 `parser.Highlight` 处理整个可视范围），`TextModel::EnsureHighlightRange`/`PrefetchHighlightRange` 负责分组与预热（`LineDrawer::StartDraw` 按可视行数 + `MAX_DRAW_LINE_LEN` 列窗口调用），所以滚动时每个可视块只付出一次 query 的 cursor 建立/遍历开销。超过列窗口的长行仍按原方式单独查询，不把整行拉进块查询。
    - 超长行（>64KB）仍被跳过；折叠查询同样按块执行，并在块内含超长行时整块跳过。
  - **后台内存释放**：切到后台后 `TextModel::SetForeground(false)` 取消待跑的高亮/括号任务，并排一个 30 s 的 UI 延迟任务 → `ReleaseHighlightCaches()`：
    - `SyntaxHighlightData::ReleaseMemory()`：把 `_lines`（含每行 runs）和 5 个 per-row 表全部 swap 成空 vector，`LineCount()` 变 0（`clear()` 不还 capacity，所以必须 swap）；
    - `SyntaxService::ReleaseMemory(doc_id)`：`DocState::epoch++` 后 `HighlightCache::Clear()`（删主树/注入树、丢 `source_`、清 `line_cache_` 并 `rehash(0)` 归还桶数组）。
    - 文档不关闭；回到前台 `SetForeground(true)` → `RequestHighlight()` 重新建快照并**全量重解析**（树已丢，不再有“无重解析恢复”）。
    - `epoch` 的作用：30 s 清理与一次已发出的 worker 解析竞争时，旧解析不得把树重新写回 cache；同理 `TextModel` 在后台时忽略 parse 回调的 `Reset/Redraw`。
    - `_snapshot`（~20B/行 + SharedLineText 引用）刻意保留：避免后台/前台切换时重建快照，也让清理路径不涉及「快照先于 TextMemPool 释放」的顺序约束。

---

## 13. 体积影响（已测算，see 调研报告）

- tree-sitter core ≈ 0.4–0.5 MB。
- tree-sitter-cpp ≈ **4.7–5.0 MB**（主要是 `ts_parse_table` 3826×570×2 = 4.16 MB，单符号不可裁剪）。
- tree-sitter-c ≈ 0.8–1.2 MB。
- **P0（C/C++）合计 ≈ +6–7 MB**。
- 参考：现 `SyntaxParser.lib` 7–10 MB，但实机 `EditorModel.dll` 仅 1 MB（大量被链接器裁剪）；移除旧解析器可回收一部分，净增预估 +4–5 MB。
- 移除 zstd token 压缩后可回收 `zstd.dll`（654 KB），P1 完成。

---

## 14. 本阶段验收标准（P0）

1. `EditorModel.vcxproj` 在 x64 Release / FinalRelease 能编译通过（C 与 C++ 源文件都通过）。
2. `syntax::SyntaxService` 公开接口稳定，`SyntaxTypes.h` 不包含任何 tree-sitter 头（隔离已验证）。
3. smoke 用例通过：对一段 C 与一段 C++ 样例，`ParseSync` 后 `GetHighlights` 至少正确识别：注释、字符串、数字、关键字、预处理指令、函数名、类型名；`has_error` 正确。
4. `Initialize()` 对 ABI 不匹配能安全失败（返回 false，不崩溃）。
5. 无调试输出、无内存泄漏（同进程 Run/Shutdown 循环后资源释放；可用现有 gtest 或最小 main 验证）。
6. 不修改编辑器现有行为（P0 只是新增模块；接线在 P1）。

---

## 14b. P0 实现清单（已落地）

| 路径 | 说明 |
|---|---|
| `syntax/SyntaxTypes.h` | `TokenType` / `HighlightSpan` / `ParseStats`，不含 tree-sitter |
| `syntax/SyntaxService.h/.cpp` | 公共 API、文档表、worker 线程、16 MB 上限 |
| `syntax/TreeSitterParser.h/.cpp` | RAII 封装、query 执行、predicate、优先级收敛 |
| `syntax/HighlightCache.h/.cpp` | 每文档线程安全 TSTree + spans |
| `syntax/QueryRegistry.h/.cpp` | 语言归一化、grammar + 组合 query |
| `syntax/EmbeddedQueries.h` | 由 `tools/embed_queries.py` 生成 |
| `3rdparty/tree-sitter/{tree-sitter,tree-sitter-c,tree-sitter-cpp,tree-sitter-rust,tree-sitter-basic-language}` | vendored 源码 + LICENSE（basic-language 内含 json/xml/js/ts/html/css/python/bash） |
| `projects/gtest_cases/test_syntax_service.cpp` | gtest smoke（初始化/语言/颜色/异步/大文件） |

构建接入：tree-sitter 的 `.c` 拆到独立 DLL 工程（core + 每种语言），syntax 封装编进
`EditorModel.vcxproj`，详见第 16 节；`EditorModel.vcxproj` 保留
`..\..\..\3rdparty\tree-sitter\tree-sitter\lib\include` 头文件路径与对 `TreeSitterCore` 的引用；
`gtest_cases.vcxproj` 增加 EditorModel 引用。

---

## 15. 风险与待确认

| # | 风险/问题 | 处理 |
|---|---|---|
| 1 | 官方 c+cpp query 是否完整覆盖注释/数字/预处理 | smoke 逐类断言；缺则补 query |
| 2 | `#match?` 正则语义与大小写/`\b` 差异 | 用 `std::regex`（ECMAScript），对照官方高亮结果校准 |
| 3 | 高亮优先级简化规则的观感差异 | P0 验收时对比；必要时 P2 上完整算法 |
| 4 | tree-sitter 第三方 C 代码在 `/W3` 下的告警噪音 | 对第三方文件降告警级别 |
| 5 | 大文件内存 | P0 设 16 MB 上限（与现状一致） |
| 6 | 是否需要把 `render_utils` 一并搬入 | P0 不做；P1 视列转换需求决定 |
| 7 | smoke 测试挂载位置（新 target vs `projects/gtest_cases`） | 待确认，见下 |

### 已确认决策（2026）

1. **core 版本**：**v0.26.11**（对齐 vcpkg）。
2. **smoke 测试**：加到 `projects/gtest_cases`（需给该工程加 EditorModel 引用）。
3. **命名空间**：`namespace syntax`。
4. **大文件上限**：16 MB。
5. 先落地 "vendoring + `SyntaxService` 最小实现 + smoke"，**暂不接编辑器**。

---

## 16. DLL 拆分与按需加载（体积优化，已落地）

### 16.1 动机

tree-sitter 的 grammar 数据是二进制膨胀的主要来源（cpp 约 5 MB，c 约 1 MB）。把它们编进
`EditorModel.dll` 会让每个加载它的模块都背上全部 grammar。改为独立 DLL 后，主库只保留
轻量封装，grammar 按当前打开的语言在运行时加载。

### 16.2 产物

| 项目 | 产物 | 内容 | 加载方式 |
|---|---|---|---|
| `3rdparty/tree-sitter/tree-sitter/TreeSitterCore` | `TreeSitterCore.dll` | tree-sitter runtime（`lib.c`） | 链接期导入，`/DELAYLOAD` 延迟到 `Initialize()` 时加载 |
| `3rdparty/tree-sitter/tree-sitter-c/TreeSitterC` | `TreeSitterC.dll` | `tree_sitter_c` | 首次用到 `c` 时 `LoadLibrary` |
| `3rdparty/tree-sitter/tree-sitter-cpp/TreeSitterCpp` | `TreeSitterCpp.dll` | `tree_sitter_cpp` | 首次用到 `cpp` 时 `LoadLibrary` |
| `3rdparty/tree-sitter/tree-sitter-rust/TreeSitterRust` | `TreeSitterRust.dll` | `tree_sitter_rust` | 首次用到 `rust` 时 `LoadLibrary` |
| `3rdparty/tree-sitter/tree-sitter-extern-language/TreeSitterExternLanguage` | `TreeSitterExternLanguage.dll` | `tree_sitter_sql`、`tree_sitter_powershell`、`tree_sitter_batch` | 首次用到 `sql` / `powershell` / `batch` 时 `LoadLibrary`（同一模块） |
| `3rdparty/tree-sitter/tree-sitter-basic-language/TreeSitterBasicLanguage` | `TreeSitterBasicLanguage.dll` | `tree_sitter_json`、`tree_sitter_xml`、`tree_sitter_javascript`、`tree_sitter_typescript`、`tree_sitter_html`、`tree_sitter_css`、`tree_sitter_python`、`tree_sitter_bash` | 首次用到对应语言时 `LoadLibrary`（同一模块） |

`PrettyUtils.dll` 不再包含任何 tree-sitter 代码；`EditorModel.dll` 编译 `TreeSitterParser` /
`HighlightCache` / `QueryRegistry` / `SyntaxService` 封装，并只保留 `tree_sitter/api.h`（仅头文件）。
C 源文件仍 vendored 在 `3rdparty/tree-sitter/`，由上述 DLL 工程引用编译。

### 16.3 运行时加载

`syntax/TreeSitterLanguageLoader.*` 负责：

- `LoadCoreRuntime()`：`Initialize()` 时显式 `LoadLibraryW` 加载 `TreeSitterCore.dll`；缺失则
  `Initialize()` 返回 false（走 delay-load failure 之前先失败，避免结构化异常）。
- `LoadLanguageModule(lang)`：按归一化语言名映射到 `TreeSitterC.dll` / `TreeSitterCpp.dll` /
  `TreeSitterRust.dll` /
  `TreeSitterBasicLanguage.dll`（json / xml / javascript / typescript / html / css / python / bash 共用）、
  `TreeSitterExternLanguage.dll`（sql / powershell / batch 共用），从 EditorModel.dll 所在目录加载并
  `GetProcAddress("tree_sitter_<lang>")`。**加载过的模块常驻进程**，保证 `TSLanguage` 指针
  以及由它派生的 TSTree / TSQuery 始终有效。
- 不提供卸载：grammar 模块一旦加载就**常驻到进程结束**。`TSLanguage` 指针会被已存在的
  TSTree / TSQuery 引用，卸载会导致悬空指针；grammar 数量少且“用到才加载”，常驻不会造成膨胀。
  `QueryRegistry::Shutdown()` 只释放 parser / query，保留下一次重新编译所需的 DLL 缓存。

`QueryRegistry::Find()` 改为惰性创建：首次请求某语言时加载 grammar DLL 并编译 query，成功缓存，
失败也缓存为 “不可用”，避免每次取可见行高亮都重试 `LoadLibrary`。grammar 缺失时语法服务静默
退化为无高亮，`IsLanguageSupported()` 仍按语言名返回 true。

### 16.4 导出

- **grammar DLL**：`parser.c` 自身在 `_WIN32` 且未定义 `TREE_SITTER_HIDE_SYMBOLS` 时用
  `TS_PUBLIC = __declspec(dllexport)` 导出 `tree_sitter_<lang>`，所以 grammar 工程不定义该宏、
  也不需要 `.def`。
- **core DLL**：公开 API 没有导出标注，用 `TreeSitterCore.def`（`tools/gen_core_def.py` 从
  `api.h` 生成，排除仅 WASM 构建才定义的 `ts_wasm_store_new` 等 3 个符号）。

### 16.5 构建接入

- `EditorModel.vcxproj`：编译 `syntax/` 下的 C++ 封装；新增 `ProjectReference` 到
  `TreeSitterCore`（提供导入库）和三个 grammar 的 build-only 引用；x64 配置的
  `DelayLoadDLLs` 追加 `TreeSitterCore.dll`。
- `build/PrettyText_New.sln` / `.slnx`：`Utils` 目录下新增 4 个 DLL 工程。
- 所有工程输出到同一个 `bin\$(Configuration)\$(Platform)\`，运行时按同目录查找。

### 16.6 约束

- grammar DLL 与 core 的 ABI 版本必须匹配（当前均为 15）；`ts_parser_set_language` 失败会被
  `TreeSitterParser::Init` 捕获并返回 false，不影响进程。
- 新增语言时：新增一个 grammar 工程，并在 `TreeSitterLanguageLoader.cpp` 的 `SpecFor` 与
  `QueryRegistry::NormalizeLanguage` / `EnsureLanguage` 中登记。若语法较小，可把 `parser.c`
  （含外部 scanner）直接加入 `tree-sitter-basic-language` 工程，并在 `SpecFor` 中复用
  `TreeSitterBasicLanguage.dll`（每个语言各自导出 `tree_sitter_<lang>`）。

---

## 17. Markdown（block + inline，已落地）

范围：只高亮 **Markdown 源码（左侧）**；右侧 `MarkdownView`（PrettyUtils 的 md4c 预览）完全不动。

### 17.1 两个 grammar

Markdown 不能只用一个 grammar：

- `tree-sitter-markdown`（block）：标题/列表/引用/围栏代码块/分隔线；行内内容只产出 `(inline)` 节点。
- `tree-sitter-markdown-inline`（inline）：粗体/斜体/删除线/行内代码/链接等。

两者编入同一个 `TreeSitterMarkdown.dll`：block 源码在 `src/`，inline 源码在 `inline/src/`，
各自导出 `tree_sitter_markdown` / `tree_sitter_markdown_inline`。

上游 v0.5.3 的 `parser.c` 已是 ABI 15，且 `tree_sitter/parser.h` 与 core 完全一致，无需重生成。

### 17.2 解析流程（注入层）

`TreeSitterParser` 支持多个可选的“注入层”（`AddInjection` / `ParseInjections`）：

1. 主 grammar 解析全文 → `tree_`；
2. 每层有一个范围查询（编译在**主** language 上，如 `(inline) @content`）拿到字节区间；
3. 该层 grammar 用 `ts_parser_set_included_ranges` 对同一 buffer 重解析 → 一个注入树；
4. `Highlight()` 先跑主 query（layer 0），再按加入顺序跑各注入层（layer 1、2…），后者覆盖前者；
   `@none` 会画成 Text 以清除父节点颜色。

`HighlightCache` 现在持有 `tree_` 与 `std::vector<TSTree*> injection_trees_`；`SyntaxService::RunTask`
在 worker 线程（持 `parse_mutex_`）把主树与各注入树都建好再交给 cache。markdown 的 inline、
HTML 的 `<script>`/`<style>` 都走这一套机制。

### 17.3 语言接线

- `NormalizeLanguage`：`markdown` / `md` / `mdown` / `mkd` → `markdown`。
- `SpecFor`：`markdown` 与 `markdown_inline` 都 → `TreeSitterMarkdown.dll`（同一模块，不同入口）。
- `QueryRegistry::EnsureLanguage("markdown")` 同时加载两个 grammar 并调用
  `AddInjection(inline, kQueryMarkdownInline, "(inline) @content")`。
- `editor_app::EditorModel::OnLoadData`：当 app type 为 `EditorAppType_Markdown` 时直接把语言设为
  `Markdown`（不依赖用户可编辑的 `setting_new.json`）；资源里的 `setting_new.json` 也补了
  `Markdown`（`*.md;*.markdown;*.mdown;*.mkd`）供普通文本编辑器识别 `.md`。

### 17.4 capture 映射（过渡方案）

官方 query 用的是 nvim-treesitter 风格的 capture，`MapCapture` 先复用现有 TokenType/主题槽位：

| capture | TokenType | 主题槽 |
|---|---|---|
| `text.title` | Keyword | SEMANTICS_KEYWORD |
| `text.strong` | Constructor | SEMANTICS_FUNTION_DEC |
| `text.emphasis` | FunctionMethod | SEMANTICS_FUNTION_CALL |
| `text.literal` | String | SEMANTICS_STRING |
| `text.uri` | Attribute | SEMANTICS_PEDEFINE |
| `text.reference` | Variable | SEMANTICS_VARIABLE |
| `punctuation.special` | Constant | SEMANTICS_VARIABLE_KNOW |
| `string.escape` | StringEscape | SEMANTICS_STRING |

后续可在 `TokenType`/`TokenTypeToSemColor`/主题 `attri_arr[16..31]` 里加 heading / bold / italic /
link / inline-code 专用色。

### 17.5 后续扩展位

- **围栏代码块 injection**：block 的 `injections.scm` 已规定
  `(fenced_code_block (info_string (language)) (code_fence_content))`；实现时把每个代码块按
  `language` 用已注册的 `c`/`cpp`/`json`（以及后续语言）parser 重解析，作为更高的 layer 覆盖
  markdown。当前 `@none` 已把代码内容清空，等待注入着色。
- **预览复用**：若以后右侧 md4c 预览也要吃 tree-sitter，可在 `SyntaxService` 上提供“按字节区间取
  spans”的接口，`MarkdownView` 按 range 查询；本阶段不做。

---

## 18. Vue / TSX 与注入裁剪修复（2026 补充）

本节汇总 Vue 单文件组件、TSX 两种语法的接入，一次影响所有“多段注入”语言的高亮错位修复，
以及“每次编辑固定开销”的收尾优化。

### 18.1 TSX

- grammar：`tree-sitter-typescript` v0.23.2 的 `tsx` grammar，vendored 到
  `3rdparty/tree-sitter/tree-sitter-basic-language/typescript/tsx/`。上游 tarball 里的
  `parser.c` 是 ABI 14，已用 `tree-sitter-cli@0.26.11` + `tree-sitter-javascript@0.23.1`
  重新生成为 ABI 15（与 vendored TS 用同一份 `common/scanner.h`）。
- 高亮 = JS 通用 `highlights.scm` + JS `highlights-jsx.scm` + TS `highlights.scm`
  （TS 规则最后，赢得优先级）；折叠用 TS 的 fold。
- `NormalizeLanguage` 支持 `tsx`；`SpecFor("tsx")` → `TreeSitterTsx.dll`；
  `scripts/syntax_plugins.py` 新增 `tsx` 插件（download-only，不进 Min 基线）。

### 18.2 Vue SFC

- grammar：`tree-sitter-grammars/tree-sitter-vue`（自带 ABI 15，含 `src/tag.h` 与外部
  scanner），vendored 到 `3rdparty/tree-sitter/tree-sitter-vue/`。
- 高亮 = `queries/html_tags/highlights.scm` + `queries/vue/highlights.scm`
  （后者首行 `; inherits: html_tags`，所以先拼 html_tags）；折叠 `queries/vue/folds.scm`。
- 注入层（现于 `QueryRegistry::EnsureLanguage("vue")` 运行时加载并 `AddInjection`）：
  - `<script>`、`{{ }}`、指令值 → TypeScript；
  - `<style>` → CSS；
  - **`<script lang="tsx">` / `lang="jsx">` → TSX**。
- 动态选 grammar 靠**范围查询里的 predicate**：`ParseInjections` 现在会评估范围查询的
  predicate（`#eq?` / `#any-of?` / `#set!` / `#match?` 等），于是可以写

  ```
  (script_element
    (start_tag (tag_name) @_tag
      (attribute (attribute_name) @_attr
        (quoted_attribute_value (attribute_value) @lang)))
    (raw_text) @content)
  (#eq? @_attr "lang") (#any-of? @lang "tsx" "jsx")
  ```

  该 tsx 层加在 typescript 层**之后**，所以对 tsx/jsx 段覆盖前者；`lang="ts"` 与无 `lang`
  仍走 TypeScript。predicate 用的 regex cache 是**局部**变量，不碰 `Highlight()`（UI 线程）
  共享的 `regex_cache_`。
- **范围查询里只有 `@content` 会被当作注入区间**（`ParseInjections` 按 capture 名过滤）。
  `@_tag` / `@_attr` / `@lang` 这类 helper capture 只供 predicate 使用，否则会被当成注入内容，
  让被注入的 grammar 去解析并重新着色 `script` / `lang` / `tsx` 这些字节（曾导致 `<script>`
  开始标签与 `</script>` 结束标签颜色不一致）。
- 限制：`<script lang="scss|less">` 仍按 CSS 解析（只保证基础高亮），要完美支持需再加
  grammar 与分支。

### 18.3 注入裁剪修复（`EmitClippedCapture`）

**症状**：同一注入层有**多段互不相连区间**的语言（Vue 的 `<script>`/指令段、HTML 的多个
`<script>`/`<style>`、Markdown inline 等），某些行会“高亮到一半就停”，后半段整片变默认色。

**根因**：`ts_parser_set_included_ranges` 用的是该层所有区间的并集，tree-sitter 允许生成的
节点**跨越区间之间的空洞**。实测 `:index="sub.path"` 的 TS 注入树里出现 `member_expression
[38,57]`，跨过了两段指令值之间的空白。注入层在主层（layer 0）之后绘制，于是这个跨空洞节点被
query 捕获成一个**大区间**（如 `[53, 行尾]`），把主 grammar 的颜色整片覆盖掉。

**修复**：`ParseInjections` 现在把每层合并后的 `merged` 区间一并输出，随 `TSTree` 存入
`HighlightCache`（`injection_ranges_`）；`Highlight()` 对每个注入层的 capture 调用
`EmitClippedCapture`，把 capture 与该层各区间求交，只保留落在区间内的部分。区间**不放在共享的
`InjectionLayer`** 上（`ParseInjections` 在 worker、`Highlight` 在 UI，放共享字段有数据竞争），
而是与 tree 一起按文档/版本走 cache。该修复对所有“多段注入”的语言生效。

### 18.4 每次编辑的固定开销

P4（§12）已把解析做成增量，但编辑后仍有多处 O(行数)。本次把这些压到最小：

| 位置 | 之前 | 现在 |
|---|---|---|
| worker diff | `ComputeTextEdit` 逐行 `memcmp` | `lines_equal` 先比存储指针（未变行在快照间共享 mapping 偏移 / 同一 `SharedLineText`），不同才 `memcmp` |
| worker 行表 | `BuildLineStarts()` 全行拷贝 | 已删除；`HighlightCache` 按需 `source->LineStartByte(row)` |
| UI `SyntaxHighlightData::Reset` | 每次重建 5 个 O(行数) 数组 | **世代号（epoch）**：行数不变时只 `++_currentGen`（O(1)）；`_gen[row] == _currentGen` 才算有效，`Line()` 也按世代判有效、过期返回空 |
| UI `BuildSnapshot()` | 遍历全部行 + 再遍历建行表 | `AddLine` 单趟维护行表、`Finish()` O(1)；文档版本未变时直接复用旧快照 |

- 世代号让 `Reset` 在“字符编辑（行数不变）”时 O(1)，且不会漏失效。**不能**改成“只失效编辑
  命中的行”：在文件开头插入 `/*` 会让后面所有行变成注释色，而 `TSInputEdit` 只覆盖那一处；
  精确知道高亮变化行需要 `ts_tree_get_changed_ranges`，复杂且仍有词法边角。
- 仍剩的最后一次 O(行数) 只有 `BuildSnapshot()` 本身（仅在文档真的改了时才跑）；十万行以下
  约几十微秒，暂不做分块持久化快照（脏区间 + rope 的收益要到 10 万行以上才明显，而错位是
  “静默高亮错乱”的失败模式）。

### 18.5 相关文件

- `scripts/syntax_plugins.py`：`tsx`/`vue` 插件定义与 `GENERATED_PROJECT_IDS`。
- `scripts/gen_syntax_projects.py`：生成 `TreeSitterTsx.vcxproj` / `TreeSitterVue.vcxproj`
  并注册进 sln/slnx。
- `syntax/QueryRegistry.cpp`：`NormalizeLanguage`、`EnsureLanguage` 的 tsx/vue 分支与注入。
- `syntax/TreeSitterParser.{h,cpp}`：范围查询 predicate 评估、`EmitClippedCapture`、
  注入区间随树传递、`ParseInjections` 同时输出 `out_ranges`。
- `syntax/TreeSitterLanguageLoader.cpp`：`SpecFor` 增加 `tsx`/`vue`。
- `syntax/HighlightCache.{h,cpp}`：`injection_ranges_`、按需读取行首、去除 `line_starts_`。
- `syntax/SyntaxHighlightData.{h,cpp}`：世代号失效。
- `textbuffer/TextSnapshot.h` / `textbuffer/TextModel.cpp`：单趟快照、去重、按需行首。
- `projects/PrettyRes/json/setting_new.json`：`TSX`（`*.tsx`）与 `Vue`（`*.vue`）语言项。

---

## 19. 折叠行尾部显示闭合标签

折叠一个成对区域时，除了隐藏中间内容，还隐藏**闭合行本身**，并在折叠行后面用一个**折叠图标（icon font）**加**灰色**的闭合行文本，得到 `<script  lang="tsx"><icon>...</script>` 这样的单行效果（闭合文本用灰色表示不可编辑）。

### 19.1 行为

- `EditorView::HandleCollapseLine`：`skipLine = GetFoldEnd(line) - line`（比原来多隐藏闭合行一行），并取闭合行的文本（去掉换行、去掉前导空白，最多 200 字节）作为尾巴（**不加省略号**，省略号由绘制层的折叠图标代替）。
- `EditorView::CollapseLine(line, collapsLines, tail)`：把尾巴存进 `p_line_collapse_item`。
- 对任何 fold 区域统一生效：标签对得到 `...</script>` / `...</template>`，大括号块得到 `...}`。

### 19.2 存储

复用 `p_line_collapse_item` 已有字段：

| 字段 | 含义 |
|---|---|
| `tailPos` | 尾巴 UTF-8 字节数（0 表示无尾巴） |
| `tailCh` | 尾巴 Unicode 字符数 |
| `preText` | 保留 |

尾巴字节紧跟在结构体之后（`CollapseTailText(p)`）。为了让这段变长数据有位置，`BufferLine::CheckGetExLineItem` / `CheckGetCollapseItem` 增加了 `extraBytes` / `tailBytes` 参数，`TEXT_LINE_EX_COLLAPSE` 的分配大小为
`sizeof(p_line_collapse_item) + tailBytes + sizeof(p_ex_line_item) - 4`。

### 19.3 绘制

`LineDrawer::GetNomalDrawInfo` 在画完本行真实字符后（且仅在最后一个 wrap 子行），若该行有折叠项：

1. 先追加一个**折叠图标** `DrawItemInfo`：`uniCode = 11`、`flags |= ZWSYNTAX_ATTI_ICOFONT | ZWSYNTAX_ATTI_COLLAPSE`、`width = szChar.x * 2`、`chWide *= 2`，颜色 `EditorLineNumberActive`（`PaintLineToScreen` 里对 `uniCode == 11` 走 `DrawIconFont`）。
2. 再用 `uft8_to_unicode` 逐字符解码尾巴，通过 `GetDrawCharInfo` 追加到 `_drawItemInfos`，颜色固定 `TextDisabled`（灰，表示不可编辑），并增加 `drawCharCount`。

另外，折叠行自身的**行尾换行符不绘制**：主循环里 `if (pCollapse != nullptr && it.IsEnter()) break;`，否则开白空格显示开启时会在图标前多出一个 `↵`（表现为 `{↵<icon>}`）。

要点：

- 尾巴**只进绘制缓冲**，不进入 `TextLine`/模型，所以光标、选区、编辑、搜索、行列计算完全不受影响；折叠行真实长度不变。
- 它在 `ApplyInProcSyntax` 之前追加；语法高亮只覆盖真实字符区间（服务端按行长度裁剪），图标/尾巴保持各自颜色（高亮不会覆盖）。
- 上限 `MAX_DRAW_LINE_LEN`（1024）与尾巴 200 字节双重限制。
- `UnCollapseLine` 删除折叠项，同时释放尾巴分配。

### 19.4 相关文件

- `line/NormalLine.h`：`p_line_collapse_item` 语义 + `CollapseTailText`。
- `line/BufferLine.{h,cpp}` / `line/TextLine.{h,cpp}`：`CheckGetCollapseItem(tailBytes)` / `CheckGetExLineItem(..., extraBytes)`。
- `editor/mvc/EditorView.{h,cpp}`：`CollapseLine(..., tail)`、`HandleCollapseLine`。
- `editor/draw/LineDrawer.cpp`：`GetNomalDrawInfo` 追加尾巴。

---

## 20. 解析取消与单次解析时间上限

### 20.1 问题

某些输入会让 tree-sitter 在**树平衡**（`ts_parser__balance_subtree` → `ts_subtree_compress` →
`ts_subtree_summarize_children`）上耗掉大量时间，例如
`expat/testdata/largefiles/aaaaaa_attr.xml`（10 MB 单行、一个巨大的属性值；实测单次解析 15.4 s，
同目录的 `aaaaaa_text/cdata/comment.xml` 只要 110–160 ms）。表现：

- 打开文件后 worker 线程 100% CPU 跑十几秒到几分钟，高亮迟迟不出现；
- 关闭该文件时 `CloseDocument` 要等这次解析结束（为了释放 `TextSource` 引用），
  于是 **UI 线程卡死**；
- 编辑时旧解析被新请求替代，但旧解析仍在跑，CPU 一直不空。

实测（本机 Release DLL）：正常 XML `nes96.xml`（2.9 MB）787 ms、`wordnet_glossary.rdf`
（15.1 MB）6.8 s；C++ grammar 3.9 MB 1.3 s、11.6 MB 4.1 s。即正常吞吐约 3 MB/s，
病态输入（巨大属性值）远低于此。取消延迟实测 ≈ 6 ms。

### 20.2 做法

- `TreeSitterParser::Parse / ParseIncremental / ParseInjections` 增加可选
  `ParseControl*` 参数：内部改用 `ts_parser_parse_with_options` + `progress_callback`，
  由 `ParseControl::cancel`（原子标志，可跨线程置位）和 `ParseControl::budget_ms`
  （单次解析墙钟上限）中断解析。取消后调用 `ts_parser_reset`：否则下一次
  `ts_parser_parse` 会因为 `ts_parser_has_outstanding_parse` 走 `resume_parsing`
  路径，接着跑被中断的旧栈。
- `SyntaxService` 每个文档持有当前解析的 `ParseControl`（`DocState::parse_control`）：
  - `CloseDocument`：先置位取消，再照旧等 worker 释放 `TextSource`（现在只等几毫秒）；
  - `ParseAsync` / `ParseSync` 新请求：取消被替代的旧解析（旧结果本来就要丢弃）；
  - `ReleaseMemory` / `Shutdown`：取消在跑的解析，避免 join 卡住。
- **时间上限** `ParseBudgetFor(size)` = 1000 ms + size/2 MB（上限 30 s）：实测正常吞吐
  约 3 MB/s，2 MB/s 的阈值留有 1.5–2 倍余量（`aaaaaa_attr.xml` 的预算约 5.9 s，实测需要 15.4 s）。
  超时则取消解析、记 `LOG(WARNING)`、清空高亮，并记下该文档的 `parse_disabled_bytes`；
  源大小不缩到它的一半就跳过解析（`ReleaseMemory`、切换语法、关闭文档时清零），
  这样病态文件只烧一次 CPU，之后编辑不再反复重试。
- 取消的解析**不写缓存**（保留旧树，下一次仍可增量解析）；超时则写空树（无高亮）。

### 20.3 相关文件

- `syntax/TreeSitterParser.{h,cpp}`：`ParseControl`、`ParseProgressCallback`、`RunParse`。
- `syntax/SyntaxService.cpp`：`DocState::parse_control/parse_disabled_bytes`、`CancelParse`、
  `NewParseControl/ParseBudgetFor`、`RunTask` 的取消与超时分支。
