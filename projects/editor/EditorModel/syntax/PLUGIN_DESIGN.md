# Tree-sitter 语言插件化 设计文档

> 状态：**P0 已落地**（per-language 工程 + 打包脚本已入库），P1+ 待动工
> 关联文档：`DESIGN.md`（tree-sitter 语法服务本体，P0–P4 已落地）
> 目标读者：PrettyText 编辑器 / 发布维护者

---

## 0. 背景与结论

tree-sitter 支持的语言越来越多，grammar 数据体积大，全部打进客户端安装包后：

- 安装后磁盘占用持续增长；
- 每次新增语言都要主包发版；
- 安装包与自动更新包随之变大。

本方案把**非基线语言**从主包移出，做成按语言细分的**插件包**，托管到 R2 公共桶，运行时按需下载、校验、装配。

### 结论摘要

| 维度 | 结论 |
|---|---|
| 插件 DLL 依赖 | **无**任何 tree-sitter DLL 依赖，仅依赖 MSVC 运行时 + UCRT + KERNEL32 |
| 插件与客户端耦合 | 只有 **grammar ABI** 和 **capture 词汇表**；无 PE 导入耦合 |
| 版本维护 | **不做 client↔plugin 1:1 版本**；用「ABI 通道 + 能力门限 + manifest」解耦 |
| 安装包收益 | 下载体积约 **-15%**；安装后占用约 **-39%**（详见第 1 节） |
| 最大收益 | **新增语言不再增大主包**；每次自动更新都少 ~1.5–2 MB |
| 前置风险 | NSIS 更新会清空 `$INSTDIR` → 插件缓存必须放在独立目录（第 5 节） |

---

## 1. 实测数据与关键发现

### 1.1 当前体积（`bin/FinalRelease/x64`）

| DLL | 原始 | gzip -9 | 内容 |
|---|---:|---:|---|
| TreeSitterCore | 160 KB | 87 KB | tree-sitter runtime |
| TreeSitterC | 625 KB | 79 KB | c |
| TreeSitterCpp | 5.57 MB | 434 KB | cpp |
| TreeSitterRust | 1.12 MB | 123 KB | rust |
| TreeSitterBasicLanguage | 3.82 MB | 480 KB | json/xml/js/ts/html/css/python/bash |
| TreeSitterExternLanguage | 3.64 MB | 472 KB | sql/powershell/batch |
| TreeSitterMarkdown | 718 KB | 132 KB | markdown(block+inline) |
| **合计** | **15.65 MB** | **1.81 MB** | |

- release 目录 `.dll + .exe` 原始合计 **38.8 MB**，tree-sitter 占 **15.3 MB = 39.4%**。
- 安装包 **12.7 MB**；按 gzip 估算 tree-sitter 约占 **1.88 MB = 15.2%**。
- grammar 解析表的压缩比约 **8.7:1**，所以**下载体积收益有限，磁盘收益显著**。

### 1.2 单语言体积估算（按 parser.c 源码占比折算 gzip，近似值）

| 语言 | 估算包大小 | 语言 | 估算包大小 |
|---|---:|---|---:|
| cpp | ~434 KB | c | ~79 KB |
| sql | ~362 KB | python | ~64 KB |
| bash | ~184 KB | javascript | ~53 KB |
| markdown | ~132 KB | batch | ~13 KB |
| typescript | ~163 KB | css | ~10 KB |
| rust | ~123 KB | xml | ~5 KB |
| powershell | ~98 KB | json/html | ~1 KB |

> 按语言细分后，只装 Python 的用户只需下 ~64 KB，而不是现在 480 KB 的 BasicLanguage 组。

### 1.3 NSIS 更新清空安装目录（重要）

`install/prettytext_install.nsi`：

```
Function ClearLastInstall
  ReadRegStr $R1 HKCU "...\PrettyText" "InstallDir"
  RMDir /r "$R1"        ; 整个安装目录被删除
FunctionEnd
```

默认安装目录是 `$LOCALAPPDATA\PrettyText`。因此：

- **下载的插件绝不能放在 `$INSTDIR`**，否则每次自动更新被清空。
- 插件缓存使用独立目录：**`%LOCALAPPDATA%\PrettyTextPlugins\`**（与安装目录同级，更新不影响）。
- 卸载脚本需要显式清理该目录（见第 7 节）。

---

## 2. 插件 DLL 依赖评估（问题 6）

用 `dumpbin -dependents` 实测所有 DLL：

| DLL | 导入依赖 |
|---|---|
| TreeSitterCore.dll | KERNEL32, VCRUNTIME140, api-ms-win-crt-* |
| TreeSitterC / Cpp / Rust | KERNEL32, VCRUNTIME140, api-ms-win-crt-* |
| TreeSitterBasicLanguage | KERNEL32, VCRUNTIME140, api-ms-win-crt-* |
| TreeSitterExternLanguage | KERNEL32, VCRUNTIME140, api-ms-win-crt-* |
| TreeSitterMarkdown | KERNEL32, VCRUNTIME140, api-ms-win-crt-* |

**结论：**

1. **grammar DLL 之间、grammar 与 core 之间没有任何 PE 导入依赖。**
   - grammar 的 `parser.c` 只用到自身静态数据和 `tree_sitter/parser.h`（纯结构体头文件）；
   - 不调用 core 的任何 `ts_*` 函数；
   - 导出符号只有 `tree_sitter_<lang>()`，由客户端 `GetProcAddress` 调用。
2. 运行时依赖只有 **MSVC 运行时 + Universal CRT + kernel32**，客户端本来就已携带/系统自带（Win10+）。
3. `EditorModel.dll` 只 **delay-load TreeSitterCore.dll**，不链接任何 grammar DLL。
4. 因此插件包**可以完全独立分发**，加载路径灵活。

### 2.1 真正需要注意的耦合（非 PE 层）

| 耦合点 | 说明 | 处理 |
|---|---|---|
| `TSLanguage` 结构布局 | grammar 自带 `src/tree_sitter/parser.h`，必须与 core 期望一致 | 用 ABI 通道强校验；`ts_parser_set_language` 运行期兜底 |
| ABI 版本号 | 当前均为 15，core v0.26.11 支持 13–15 | manifest 声明 `abi`，客户端按通道拉取 |
| 导出符号名 | `tree_sitter_<lang>` | manifest 声明 `entry` |
| query capture 词汇 | 客户端 `MapCapture` 只认识现有 capture 名 | 未知 capture 降级为 Text，不崩溃；必要时用 `client_min` 门限 |
| 编译工具链 | 必须与客户端同 MSVC 运行时/设置 | 同一 CI、同一 props（`MultiThreadedDLL`） |

---

## 3. 版本依赖与多版本维护策略（问题 8、10）

### 3.1 硬结论

**不做「client 1.0 ↔ plugin 1.0，client 2.0 ↔ plugin 2.0」的 1:1 版本矩阵。**
原因：

- N 个客户端版本 × M 个插件 = N×M 组合，无法维护；
- R2 上只保留新版本会让老客户端拉不到兼容插件；
- grammar 上游版本与客户端发版节奏完全不同。

### 3.2 推荐模型：ABI 通道 + 能力门限 + manifest

```
/plugins/tree-sitter/
  v15/                      <- 硬门限：core ABI 15
    manifest.json
    python-0.25.0-1-<runid>.zip
    cpp-0.23.4-2-<runid>.zip
    ...
  v16/                      <- 未来 core 升 ABI 时新增，老客户端不受影响
    manifest.json
    ...
```

manifest 头字段：

```json
{
  "schema": 1,
  "abi": 15,
  "client_min": "0.7.5.205",
  "api_level": 1,
  "generated_at": "2026-01-01T00:00:00Z",
  "base_url": "https://plugin.prettytext.cc/tree-sitter/v15/",
  "plugins": { }
}
```

| 字段 | 作用 | 类型 |
|---|---|---|
| `abi` | tree-sitter grammar ABI，硬门限 | 硬 |
| `api_level` | 客户端插件 API 能力级别（新增 manifest 能力时 +1） | 硬（软） |
| `client_min` | 插件要求的最低客户端版本（semver） | 软 |
| `plugins[].version` | 上游 grammar 版本 + 构建号，如 `0.25.0-1` | — |
| `plugins[].yanked` | 标记问题版本，客户端不回退到它 | — |

客户端请求流程：

1. 读取自身 core ABI（编译期常量）→ 请求 `v<abi>/manifest.json`；
2. 过滤 `client_min <= 本机版本` 且 `api_level <= 本机能力`；
3. 选每个插件满足条件的最高版本；
4. 下载 → 校验 → 安装。

### 3.3 何时开新通道

只有当 **core ABI 变化**（tree-sitter 升级导致 `TSLanguage` 布局/ABI 变化）时才新开 `v16`。此时：

- 老客户端继续用 `v15`，永远能拉到兼容插件；
- 新客户端用 `v16`；
- 两个通道并行维护，直到老客户端占比可忽略。

### 3.4 固定版本（可选，建议）

客户端内置一份编译期随包发布的 **pinned catalog**（`EmbeddedPluginCatalog`），记录本次发版验证过的插件精确版本 + sha256：

- 默认优先使用 pinned 版本，保证可复现；
- 用户可在设置里选择「自动更新语言支持」，允许拉取 manifest 最新版；
- 好处：不需要维护多份 artifact，同时兼顾稳定与可更新。

### 3.5 结论对比表

| 方案 | 维护成本 | 老客户端可用性 | 推荐 |
|---|---|---|---|
| 1:1 client↔plugin 版本 | 极高（N×M） | 差 | ✗ |
| ABI 通道 + 能力门限 | 低（每 ABI 一条线） | 好（并行通道） | **✓** |
| 纯最新版覆盖 | 最低 | 差（老客户端断供） | ✗ |

---

## 4. 插件粒度与清单（问题 3）

### 4.1 粒度

**每种语言一个插件**（符合 license 隔离与合规诉求）。特例：

- `markdown` 一个包内含 **block + inline 两个 grammar**（同一语言单元，必须同包）。
- `cpp` 的高亮需要 C 的通用 query 文本 → 把 C 的 `highlights.scm` **直接打进 cpp 包**（几十 KB），避免运行时依赖。
- `html` 的 `<script>/<style>` 注入需要 JavaScipt/CSS 的 **grammar** → 用 `requires: ["javascript","css"]` 表达真实依赖。

### 4.2 包结构

```
python-0.25.0-1-<runid>.zip
├─ manifest.json              # 单包元数据（冗余自顶层，便于离线导入）
├─ tree_sitter_python.dll
├─ queries/
│   ├─ highlights.scm
│   └─ fold.scm
└─ LICENSE.txt                # 上游 MIT 许可证
```

### 4.3 顶层 manifest 与查询编排

把现有 `QueryRegistry::EnsureLanguage` 的 if/else **声明化**，这样以后加语言不必改客户端代码：

```json
{
  "plugins": {
    "python": {
      "version": "0.25.0-1",
      "file": "python-0.25.0-1-<runid>.zip",
      "size": 90000,
      "sha256": "…",
      "entry": "tree_sitter_python",
      "dll": "tree_sitter_python.dll",
      "languages": ["python", "py", "pyi", "python3"],
      "requires": [],
      "queries": {
        "highlights": ["queries/highlights.scm"],
        "fold": ["queries/fold.scm"]
      }
    },
    "cpp": {
      "entry": "tree_sitter_cpp",
      "requires": [],
      "queries": {
        "highlights": ["queries/c-highlights.scm", "queries/cpp-highlights.scm"],
        "fold": ["queries/fold.scm"]
      }
    },
    "html": {
      "entry": "tree_sitter_html",
      "requires": ["javascript", "css"],
      "queries": {
        "highlights": ["queries/highlights.scm"],
        "fold": ["queries/fold.scm"],
        "injections": [
          {
            "language": "javascript",
            "queries": ["queries/js-highlights.scm", "queries/js-params.scm"],
            "range": "(script_element (raw_text) @content)"
          },
          {
            "language": "css",
            "queries": ["queries/css-highlights.scm"],
            "range": "(style_element (raw_text) @content)"
          }
        ]
      }
    },
    "markdown": {
      "entry": "tree_sitter_markdown",
      "extra_entries": { "markdown_inline": "tree_sitter_markdown_inline" },
      "queries": {
        "highlights": ["queries/highlights.scm"],
        "fold": ["queries/fold.scm"],
        "injections": [
          {
            "language": "markdown_inline",
            "queries": ["queries/inline-highlights.scm"],
            "range": "(inline) @content"
          }
        ]
      }
    }
  }
}
```

> 设计取舍：**查询编排放 manifest**，好处是新增语言零客户端发版；风险是 manifest 成为逻辑来源。作为兜底，客户端内置一份随包 catalog（覆盖基线与已知语言），manifest 不可用时仍能工作。
>
> query 文件里若有本地补丁（如 CSS star-hack、XML scanner 修复），补丁在 **DLL 源码**里，不在 query，所以 manifest 化不影响这些修复。

### 4.4 语言归一化

`NormalizeLanguage` 的别名表（`c++/cxx`、`js/jsx/mjs/cjs` 等）可以继续留在代码，也可以放进 manifest 的 `languages` 字段。建议：manifest 的 `languages` 作为主来源，代码里保留基线别名表用于离线兜底。

---

## 5. 托管与目录布局（问题 4、9）

### 5.1 R2 公共桶

- 桶名：`prettytext-plugin`
- 对象前缀：`tree-sitter/v15/`（grammar ABI 通道）
- 公共访问基址：`https://plugin.prettytext.cc/tree-sitter/v15/`

服务端布局：

```
prettytext-plugin/tree-sitter/v15/
  manifest.json                 # 顶层清单（问题 9 指定）
  python-0.25.0-1-<runid>.zip
  cpp-0.23.4-2-<runid>.zip
  c-0.24.2-1.zip
  ...
```

即：

- `https://plugin.prettytext.cc/tree-sitter/v15/manifest.json`
- `https://plugin.prettytext.cc/tree-sitter/v15/python-0.25.0-1-<runid>.zip`

### 5.2 客户端本地布局

**关键：不能放 `$INSTDIR`（会被更新清空）。**

```
%LOCALAPPDATA%\PrettyTextPlugins\
  catalog.json                  # 本地 manifest 缓存（含 ETag/时间戳）
  python\
    0.25.0-1\
      manifest.json
      tree_sitter_python.dll
      queries\...
      manifest.json             # 解开即完整（原子 rename 保证）；无此文件视为未安装
      .tmp\                     # 下载/解压中的临时目录
```

- 同一用户下 Zoom / Public 共用缓存。
- 版本化目录便于回滚与 GC。
- 安装脚本卸载时需清理：`RMDir /r "$LOCALAPPDATA\PrettyTextPlugins"`（见第 7 节）。

### 5.3 插件解析优先级

1. 客户端内置基线（随安装包，放在 `$INSTDIR` 或由本地目录提供）；
2. `%LOCALAPPDATA%\PrettyTextPlugins\<id>\<ver>\`（下载或 Full 包预置）；
3. 都不可用 → 触发下载 / 优雅退化。

---

## 6. 客户端运行时设计

### 6.1 新增模块

`projects/editor/EditorModel/syntax/plugin/`：

| 文件 | 职责 |
|---|---|
| `LanguagePluginManager.h/.cpp` | 单例；`EnsureInstalledAsync`、`IsInstalled`、`InstalledVersion`、`ListInstalled`、`Uninstall`、`InstallFromFile`、`UpdateAll`、`GC` |
| `PluginManifest.h/.cpp` | 顶层/单包 manifest 解析（`nlohmann::json`） |
| `PluginCatalog.h/.cpp` | 内置随包 catalog（基线/已知语言的离线兜底） |
| `PluginPaths.h/.cpp` | 插件根目录、版本目录、临时目录 |
| `PluginInstaller.h/.cpp` | 下载→sha256→解压→原子 rename→GC 的安装状态机 |

### 6.2 现有文件改动

| 文件 | 改动 |
|---|---|
| `TreeSitterLanguageLoader.cpp` | `SpecFor()` 改为查 manifest/表；`LoadLanguageModule` 从插件目录加载，返回 `NotInstalled / Missing / Loaded` 三态 |
| `QueryRegistry.h/.cpp` | `EnsureLanguage` 的编排改为读取 manifest；query 文本从插件目录读取；新增"需下载"状态 |
| `EmbeddedQueries.h` / `embed_queries.py` | 过渡期保留作 fallback；基线语言继续可用 |
| `SyntaxService.h/.cpp` | 暴露语言状态与 `EnsureLanguageReady(lang, cb)` |
| `TextModel::RequestHighlight`（`TextModel.cpp:963`） | 未安装时发起下载，UI 提示"正在获取 X 语言支持"，完成后重新触发高亮；离线静默退化 |
| `EditorModel.vcxproj` | 加入 `syntax/plugin/*`；grammar 的 `ProjectReference` 改为 build-only（供打包），不再随主包发布 |
| 设置 UI | "语言支持"页：列表、版本、安装/更新/卸载、离线导入 `.zip`、磁盘占用 |

### 6.3 首次打开未安装语言的流程

```
打开 .py 文件
  → NormalizeLanguage("Python") = "python"
  → LanguagePluginManager::IsInstalled("python") = false
  → SyntaxService 返回 NotInstalled
  → 启动 EnsureInstalledAsync("python")
       ├─ 拉取/读 manifest（带缓存）
       ├─ 解析 requires（python 无）
       ├─ AriaDowloadMgr 下载（带进度）
       ├─ sha256 校验
       ├─ 解压到 .staging-<ver> → 校验 manifest.json → 原子 rename
       └─ 回调
  → 回调里重新触发 RequestHighlight
  → 解析、上色
```

- 下载是异步的，而高亮本来就是 **debounce + worker + 懒查询**，天然契合，不阻塞 UI。
- 无网：显示一次提示，退化为纯文本，不反复重试；设置页可手动重试。

---

## 7. 发布与双包（问题 2、7）

### 7.1 两个安装包

| 包 | 内容 | 面向 |
|---|---|---|
| **Min 包** | 客户端 + 基线语言（`core + json + xml + yaml + markdown`） | 默认下载，体积最小 |
| **Full 包** | 客户端 + 全部语言插件（预置到插件缓存目录） | 企业 / 离线 / 内网 |

- 两个包由同一 build 产物生成，NSIS 用不同 define 区分（如 `/DPACKTYPE=Min|Full`）。
- **不要复用现有 `INSTTYPE`**：它当前表示发布渠道（Zoom / Public）。Min/Full 是正交维度，建议新增 `PACKTYPE`。
- Full 包需把插件写入 `%LOCALAPPDATA%\PrettyTextPlugins\`（而非 `$INSTDIR`），使其免于更新清空：
  ```
  SetOutPath "$LOCALAPPDATA\PrettyTextPlugins\python\0.25.0-1"
  File /r "...\python\*"
  ```
- 卸载新增：`RMDir /r "$LOCALAPPDATA\PrettyTextPlugins"`。

### 7.2 自动更新

现有 `ServerHandler::checkForNewVersion()` 请求 `https://prettytext.cc/update/latest`，返回 `Zoom/Public` 两键。加入 Min/Full 后建议：

- 注册表记录安装时的 `PackType`；
- `latest.json` 扩展为四键（`ZoomMin/ZoomFull/PublicMin/PublicFull`）或嵌套 `{Zoom:{Min,Full},Public:{...}}`；
- 客户端按 `InstallType + PackType` 选对应更新包；
- Min 用户更新只下 Min 包；Full 用户下 Full 包。
- 允许用户在设置里切换（Min↔Full），切换即触发一次对应包安装。

### 7.3 打包脚本改动

| 脚本 | 改动 |
|---|---|
| `scripts/build_syntax_plugins.py`（新增） | 从 `bin` 收集 per-language DLL + query，打 zip，算 sha256，生成 `manifest.json`，输出到 R2 同步目录 |
| `scripts/release_to_github.py` | release 目录只保留 `TreeSitterCore.dll` + 基线语言 DLL；其余 grammar DLL 不再进 release 目录（改由插件脚本发布） |
| `scripts/release_prettytext.py` | 生成 Min / Full 两个安装包 |
| `install/prettytext_install.nsi` | 新增 `PACKTYPE`；Full 时预置插件到 `%LOCALAPPDATA%\PrettyTextPlugins`；卸载清理 |

### 7.4 构建侧前置改造：按语言拆分 DLL

现在 grammar 是**分组编译**的（BasicLanguage 一个 DLL 含 8 个 grammar），无法在打包时拆开。要按语言出包，必须先把 grammar 拆成 **每语言一个 DLL 工程**：

- 约 17 个 vcxproj（可用脚本从模板生成）：`c, cmake, cpp, rust, python, bash, javascript, typescript, html, css, json, xml, sql, powershell, batch, proto, markdown`。
- 有外部 scanner 的语言需同时编译 `scanner.c`：cmake、cpp、rust、python、bash、javascript、typescript、html、css、xml、sql、powershell、markdown(block+inline)。
- 无 scanner：c、json、batch、proto。
- markdown 一个工程输出 `tree_sitter_markdown` + `tree_sitter_markdown_inline` 两个导出。
- `TreeSitterCore` 工程不变。

> 备选（风险更低的过渡）：先按现有 6 个分组 DLL 出 6 个"包"跑通链路，再逐步拆成 per-language。但既然确定要 per-language，建议直接一次拆到位。

---

## 8. 基线语言选择（问题 1）

确定基线：**`core + json + xml + yaml + markdown`**。

- `TreeSitterCore.dll`（87 KB gz）必须随包，保证语法服务运行时基础与 ABI 基准。
- json/xml/yaml/markdown 四者原始合计 < 1 MB（实测约 970 KB），压缩后仍很小，适合做"开箱即用"的演示与兜底。

实现中基线集合由两处清单共同维护，增删基线语言时必须同步：

| 位置 | 作用 |
| --- | --- |
| `install/prettytext_install.nsi` 的 Min 文件列表 | 实际写入安装包的内容 |
| `scripts/verify_syntax_plugins.ps1` 的 `$BaselineDlls` | 覆盖安装自检 |

manifest 不携带 `baseline` 标记：是否随包发布由安装包内容决定，客户端通过能否从本地加载 grammar DLL 来判断，无需读该字段。

### 8.1 体验补救：后台预热

由于 C/C++ 不在基线，首次打开 `.cpp` 需下载 ~434 KB。建议：

- 安装完成后（首次启动、联网时）后台 **静默预热 top-N 语言**（如 c、cpp、python、javascript），用户无感；
- 设置页显示预热/下载状态；
- 企业可关闭预热（纯按需）。

> 需要你确认是否启用预热以及 top-N 名单；默认建议 `c, cpp, python, javascript`。

---

## 9. 安全

阶段一暂不做签名，但仍需：

1. **HTTPS**：R2 公共桶走 `https://plugin.prettytext.cc/tree-sitter/v15/`。
2. **sha256**：顶层 manifest 每包声明哈希，落盘前校验。
3. **防 zip-slip**：解压拒绝绝对路径、`..`、盘符；只允许白名单后缀（`manifest.json`、`*.dll`、`queries/*.scm`、`LICENSE*`、`*.txt`）。
4. **原子安装**：先解压到 `.staging-<ver>`，校验含 `manifest.json` 后 rename 成 `<ver>`（rename 原子，故目录出现即完整；不再写 `.ok`）。
5. **加载**：用完整路径 `LoadLibraryW`。
6. （后续加固）Authenticode 签名 + 加载前校验，防 EDR 拦截与篡改。

---

## 10. 风险与缓解

| 风险 | 缓解 |
|---|---|
| 首启无网、语言未装 | 基线 + 优雅退化 + 设置页可见 + 离线 zip 导入 |
| 更新清空安装目录导致插件丢失 | 插件缓存放 `%LOCALAPPDATA%\PrettyTextPlugins`（第 5.2 节） |
| AV/EDR 拦截从用户目录 LoadLibrary | 后续代码签名；仅 HTTPS；哈希校验 |
| 下载中断/损坏 | 临时文件 + sha256 + 重试 + Range 续传 |
| ABI 漂移 | ABI 通道 + `ts_parser_set_language` 兜底 |
| query 与 grammar 不匹配 | query 与 grammar 同包同版本发布，禁止单独更新 |
| manifest 成为单点逻辑 | 客户端内置 catalog 兜底；manifest 不可用时用基线/已装 |
| 磁盘占用累积 | 版本目录 + 旧版本 GC + 设置页清理 |
| Min/Full 更新错配 | 注册表记录 PackType，按类型取更新包 |

---

## 11. 待确认决策

| # | 决策点 | 建议 |
|---|---|---|
| 1 | 基线语言 | `core + json + xml + yaml + markdown`（已定） |
| 2 | 是否后台预热 top-N | 建议启用，默认 `c, cpp, python, javascript` |
| 3 | 查询编排放 manifest 还是代码 | 建议 manifest 为主 + 内置 catalog 兜底 |
| 4 | Full 包插件写入位置 | `%LOCALAPPDATA%\PrettyTextPlugins`（免更新清空） |
| 5 | Min/Full 与 Zoom/Public 的组合与更新键 | 4 键或嵌套 JSON |
| 6 | 是否启用 pinned catalog | 建议启用（可复现） |
| 7 | 是否直接拆 per-language vcxproj | 建议直接拆到位 |

---

## 12. 分阶段实施

- **P0 构建与托管（不动客户端）** —— *已落地*
  1. grammar 拆 per-language vcxproj：`scripts/syntax_plugins.py`（注册表）+
     `scripts/gen_syntax_projects.py`（生成 `3rdparty/tree-sitter/plugins/*.vcxproj`
     并注册进 `build/PrettyText_New.sln` / `.slnx`，幂等）；C/Cpp/Rust/Markdown 复用现有工程；
  2. `scripts/build_syntax_plugins.py`：打 `<id>-<version>-<runid>.zip`（DLL + highlights/fold/injections 全部 query + LICENSE +
     单包 manifest）。文件名带**本次发布时间戳**（`<runid>`）：每次重新发布都是新 URL，避免 CDN 旧缓存；上传脚本默认 `--prune` 清理未被 manifest 引用的旧包。
     同时生成顶层 `manifest.json`（含 size/sha256/abi/base_url）；
     17 个语法 DLL 统一输出到 `bin\<配置>\<平台>\tree-sitter-plugin\`（与安装包子目录同名，
     `PLUGIN_DIR_NAME`）；`TreeSitterLanguageLoader` 增加该子目录作为回退搜索路径；
  3. `scripts/upload_syntax_plugins.py`：已上传 16 个对象到 R2 `prettytext-plugin/tree-sitter/v15/`
     并通过签名 HEAD 逐个验证；公网基址 **`https://plugin.prettytext.cc/tree-sitter/v15/`** 已验证可读
     （manifest 与 zip 均 200，Content-Type 已由上传脚本写入）。
     （分组工程 `TreeSitterBasicLanguage`/`TreeSitterExternLanguage` 过渡期保留，P3 移除。）
- **P1 客户端骨架** —— *已落地*
  1. `syntax/plugin/PluginManifest.*`：manifest 解析（顶层与单包）；
     `syntax/plugin/LanguagePluginManager.*`：本地已装索引（扫描 `<插件根>/<id>/<版本>/manifest.json` + DLL 是否存在）、
     远端 manifest 拉取（`HttpRequestMgr::GetSync`）、下载、sha256（BCrypt）校验、解压、依赖解析、原子安装；
  2. `PrettyUtils::ExtractZipToDirectory`（导出，复用 minizip + 防 zip-slip）；
  3. `TreeSitterLanguageLoader`：新增 `SyntaxModuleDirectory` / `SyntaxPluginRoot`，
     常规模块缺失时从已安装插件 DLL + manifest 的 entry 加载（`LoadLanguageFromPath`）；
  4. `QueryRegistry`：优先读已安装插件目录的 query 文件，读不到回退 `EmbeddedQueries.h`；
     新增 `Invalidate` 以便安装后重建 parser；
  5. `SyntaxService`：新增 `LanguageStatus` / `GetLanguageStatus` / `EnsureLanguageReady`（阻塞，供 worker 调用）；
  6. 插件走 **grammar ABI 通道** `.../tree-sitter/v15/`：`BASE_URL` 由 `ABI` 推导，
     客户端 `LanguagePluginManager` 的 `kGrammarAbi` 同样推导 manifest/下载基址；
  7. `EditorModel` / `PrettyUtils` FinalRelease x64 编译链接通过。
     cpp 插件新增 `queries/namespace.scm`（与内置拼接一致），版本递增为 `0.23.4-2` 并已重传。
- **P2 按需接线** —— *已落地（按用户要求不做任何 UI 提示）*
  1. `TextModel::RequestHighlight`：语言非 Ready 时调 `RequestBackgroundLanguageInstall`，
     在 TaskManager worker 上 `EnsureLanguageReady`（静默下载/校验/解压），完成后回 UI 线程重跑高亮；
  2. `LanguagePluginManager`：增加 10 分钟失败冷却，离网时不频繁重试；
  3. `ServerHandler::PrewarmSyntaxPlugins`：每客户端版本一次，静默后台预热 `c/cpp/python/javascript`；
  4. `SyntaxService::Initialize/Shutdown` 加初始化互斥，避免预热 worker 与 UI 并发重复起线程；
  5. 设置页 / 进度提示 / 离线导入 **不做**（静默后台下载）。
- **P3 双包瘦身** —— *已落地*
  1. 客户端 `SpecFor` 切到 per-language DLL；移除分组工程
     `TreeSitterBasicLanguage`/`TreeSitterExternLanguage`（EditorModel/sln/slnx 引用移除，vcxproj 删除）；
  2. 插件 DLL 统一在 `tree-sitter-plugin\` 子目录；`release_to_github.py` 整体拷贝该目录；
  3. NSIS：`/DPACKTYPE=Min|Full`，Min 只装 `TreeSitterJson/Xml/Yaml/Markdown.dll`，Full 装全部；
     `ClearLastInstall` 更新前把 `tree-sitter-plugin` 移出再还原，避免更新丢插件；卸载随 `$INSTDIR` 清理；
     安装根目录只保留 `TreeSitterCore.dll`；`release_to_github.py` 发布前会清掉发布目录里遗留的根级 `TreeSitter*.dll`，
     `verify_syntax_plugins.ps1` 会检测安装根目录的冗余 grammar DLL；
  4. `release_prettytext.py`：**Public 和 Zoom 都出 Min + Full**（`prettytext_<ver>_min.exe` / `_full.exe`）；
     `generate-latest.js` 对缺失的 Min/Full 容错（每个渠道至少一个即可）；
     `generate-latest.js` 输出 `{Zoom|Public:{version,releaseNotes,Min,Full}}`；
     客户端按注册表 `PackType` 选更新包（`wintools::GetInstallPackType`）；NSIS 写 `PackType`；
  5. `server.js` 的 `/client/download/latest/:type` 兼容新旧格式。
     覆盖安装：`ClearLastInstall` 保留 `tree-sitter-plugin` 后会先删掉其顶层 `*.dll`，
     再由安装包写入本类型的 grammar 集合，因此 `Full → Min` 不会残留多余的顶层 DLL；
     已下载插件在 `<id>\<version>` 子目录中被保留。
  6. `scripts/verify_syntax_plugins.ps1`：覆盖安装自检脚本（按 `PackType` 校验顶层 DLL 集合、
     列出已下载插件、检查 `manifest.json`）。用法：
     `powershell -ExecutionPolicy Bypass -File scripts\verify_syntax_plugins.ps1 -ExpectedPackType Min|Full`。
- **P4 扩展与运维**
  1. Go / Java / C# / Makefile 全部走插件路径新增；
  2. 增量更新、GC、遥测（安装率/失败率）、灰度。

---

## 13. 收益预估

| 指标 | 现在 | 插件化（Min 包） |
|---|---:|---:|
| 安装包下载 | 12.7 MB | ~10.9 MB（-14%） |
| 安装后占用 | 38.8 MB | ~23.5 MB（-39%） |
| 新增语言主包增量 | +0.5~5.6 MB | **0** |
| 自动更新下载 | 12.7 MB | ~10.9 MB |
| Full 包 | — | ≈ 现状 + 插件目录结构（可离线） |

核心收益：**磁盘占用与未来增长被隔离**；下载收益为次要。
