# tree-sitter 插件出包与客户端更新机制

> 记录当前实现（发布侧打包/上传 + 客户端检查/比较/安装）的实际行为。
> 设计背景与决策见 `projects/editor/EditorModel/syntax/PLUGIN_DESIGN.md`。

## 1. 发布侧：怎么出包

### 1.1 单一数据源

`scripts/syntax_plugins.py` 是唯一注册表：

- `SCHEMA = 1`、`ABI = 15`、`BASE_URL = https://plugin.prettytext.cc/tree-sitter/v15/`
- `PLUGIN_DIR_NAME = "tree-sitter-plugin"`：DLL 输出目录，也是安装包内的子目录名
- `PLUGINS`：每种语言一个 `Plugin` 条目，声明 `id / name / dll / entry / version / languages / sources / includes / highlights / fold / injections / requires / build_dll`

`ABI` 决定 R2 通道目录（`tree-sitter/v<abi>/`）和公网基址；客户端硬编码同一个 ABI 值，两条通道互不干扰。

随 Min 包发布的基线语言由 `install/prettytext_install.nsi` 的 Min 文件列表决定，`scripts/verify_syntax_plugins.ps1` 的 `$BaselineDlls` 负责自检；manifest 不再带 `baseline` 标记。

### 1.2 编译与打包

入口：`release_syntax_plugins.bat` → 初始化 VS 环境 → `build_syntax_plugins.py --build --config FinalRelease --out release/syntax-plugins` → `upload_syntax_plugins.py`。

`build_syntax_plugins.py`：

1. `--build` 时按 `Plugin.project_path` 逐个调用 MSBuild（使用 `$(SolutionDir)` 解析输出路径），产物落在 `bin/<config>/<platform>/tree-sitter-plugin/`，构建产物名如 `TreeSitterGo.dll`。
2. `package_plugin()` 把 DLL 重命名为包内名 `tree_sitter_<id>.dll`，收集 highlights + injection queries + fold + `LICENSE.txt`，写入包内单包 `manifest.json`（`id/schema/abi` + `version/file/entry/dll/languages/requires/highlights/fold/extra_entries/injections`），用于已装索引与离线导入。
3. zip 文件名为 `<id>-<version>-<runid>.zip`；`runid` 为本次运行的 UTC 秒级时间戳（`_run_id()`）。每次构建先清空输出目录中的旧 zip。
4. 顶层 `manifest.json` 含 `schema / abi / generated_at / base_url / plugins`，每个插件条目附 `size`（zip 字节数）与整包 `sha256`。

### 1.3 上传

`upload_syntax_plugins.py`：

- 桶 `prettytext-plugin`，默认前缀 `tree-sitter/v15/`，AWS SigV4 签名 PUT；凭证来自 `R2_ACCESS_KEY_ID` / `R2_SECRET_ACCESS_KEY` / `R2_ENDPOINT`（兼容旧拼写 `R2_EENPOINT`）。
- zip 设 `public, max-age=31536000, immutable`；manifest 设 `no-cache`。
- 上传后对 manifest 做 HEAD 验证。
- `prune_referenced()` 删除前缀下不再被新 manifest 引用的旧包，仅保留 `manifest.json` 与被引用文件。

## 2. 客户端：怎么检查和比较更新

### 2.1 触发点

- 启动时 `ServerHandler::PrewarmSyntaxPlugins()` 在 worker 上预热 `c / cpp / python / javascript`，按客户端版本只执行一次。
- 打开文件时 `TextModel::RequestHighlight()` 发现语言非 Ready → `RequestBackgroundLanguageInstall()` → worker 上 `SyntaxService::EnsureLanguageReady()`。

### 2.2 语言归一化

`QueryRegistry::NormalizeLanguage()`：先查硬编码别名表（`c++/cxx → cpp` 等），未命中再查 `LanguagePluginManager::HasPluginLanguage()`——即 manifest 的 `languages` 或已装插件的语言表。因此新增语言只需发布插件，无需改客户端代码。

### 2.3 获取 manifest

`LanguagePluginManager` 逻辑：

- URL 由 ABI 推导：`AbiChannelBaseUrl() + "manifest.json"`，即 `https://plugin.prettytext.cc/tree-sitter/v15/manifest.json`。
- `EnsureRemoteManifest()`：已加载则直接返回；未加载且未尝试过则 `RefreshManifest()` 走网络；失败只记一次 `remote_attempted_`，本次会话不再重试，离线时回退本地已装插件。
- 解析统一走 `ApplyManifest()`（也可由已有 JSON 直接调用，例如测试和离线导入）。

### 2.4 状态判断与版本比较

`GetStatus()` 返回三态：

- 未安装但在 manifest 中 → `NotInstalled`
- 已安装但 `CompareVersions(本地版本, manifest版本) < 0` → `NotInstalled`（触发更新）
- 否则 → `Installed`

`PluginVersion.h` 的 `CompareVersions()` 把版本串按数字段比较（如 `0.25.0-1`），因此 `0.10.0-1 > 0.9.0-1`、`0.25.0-10 > 0.25.0-9`；缺失的尾部组件按 0 处理。

### 2.5 下载、校验与安装

`EnsureInstalledById()`：

1. ABI 硬校验：`manifest.abi` 必须与编译期 `kGrammarAbi = 15` 一致。
2. 本地版本 >= manifest 版本时直接返回；否则进入下载流程。
3. 按 plugin id 做 10 分钟失败冷却，避免离线时反复请求。
4. 递归安装 `requires` 声明的依赖。
5. GET zip → 校验 `size` → BCrypt 计算 `sha256` 并比对。
6. 写入 `.download-<ver>.zip` → 解压到 `.staging-<ver>` → 确认含 `manifest.json` → 删除旧版本目录并 `rename` 原子激活 → `RescanInstalled()`。

`RescanInstalled()` 自身持有 `mutex_`，安装路径与查询路径都安全；扫描时用 `CompareVersions()` 选最高版本目录。

### 2.6 本地布局与生效

```
<模块目录>/tree-sitter-plugin/v15/<id>/<version>/
  manifest.json
  tree_sitter_<id>.dll
  queries/*.scm
  LICENSE.txt
```

`SyntaxService::EnsureLanguageReady()` 安装成功后 `Invalidate` 对应语言，`LoadLanguageModule()` 从已装 DLL + manifest 的 `entry` 加载；`QueryRegistry::EnsureLanguage()` 的通用分支从包内读取 highlights/fold，因此新语言无需内置查询表。

## 3. 当前边界

- manifest 每进程只拉取一次；已缓存 parser 的语言在本次会话内不会因新版本发布而重载，重启后生效。
- `Status::NotInstalled` 兼指"未安装"与"本地版本落后"。
- 包名使用时间戳而非内容哈希，同一秒内重复发布会复用 URL。
- 下载插件的 `injections` / `extra_entries` 尚未被客户端消费；依赖注入的语言仍走内置逻辑。
- 下载请求未设置超时；manifest 未实现 `client_min` / `api_level` 能力门限。

## 4. 源码索引

| 文件 | 职责 |
| --- | --- |
| `scripts/syntax_plugins.py` | 语言注册表、ABI、基址、基线集合 |
| `scripts/build_syntax_plugins.py` | 编译、打包、生成 manifest、size/sha256 |
| `scripts/upload_syntax_plugins.py` | R2 上传、缓存头、HEAD 验证、旧包清理 |
| `scripts/release_syntax_plugins.bat` | 发布入口 |
| `projects/editor/EditorModel/syntax/plugin/PluginVersion.h` | 数值化版本比较 |
| `projects/editor/EditorModel/syntax/plugin/LanguagePluginManager.*` | manifest 拉取、状态判断、下载/校验/原子安装 |
| `projects/editor/EditorModel/syntax/plugin/PluginManifest.*` | 顶层/单包 manifest 解析 |
| `projects/editor/EditorModel/syntax/QueryRegistry.cpp` | 语言归一化、查询装配 |
| `projects/editor/EditorModel/syntax/TreeSitterLanguageLoader.cpp` | 从已装 DLL + entry 加载 grammar |
| `projects/editor/EditorModel/syntax/SyntaxService.cpp` | Ready 状态、安装后重建 parser |
| `projects/editor/EditorApp/editor/global/ServerHandler.cpp` | 启动预热 |
| `projects/editor/EditorModel/textbuffer/TextModel.cpp` | 打开文件时触发后台安装 |
| `projects/gtest_cases/test_syntax_service.cpp` | 版本比较、manifest 语言、并发安全回归测试 |
