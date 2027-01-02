# 启动性能分析

记录客户端启动初始化链路上会阻塞 UI 线程的操作，以及已做的优化和后续建议。

## 一、启动顺序（均为 main/UI 线程）

入口 `projects/PrettyText/main.cpp:wWinMain`：

1. `CheckInstanceAlreadyRun` — 内存映射文件（单实例）
2. `CoInitializeEx` / `OleInitialize`
3. `base::CommandLine::Init`
4. `ZwMiniDump … EnableDump()` — 加载 dbghelp、注册崩溃处理
5. `InitLogging` — 建日志目录、打开日志文件
6. `telemetry::Telemetry::initialize({})` — 见 ①
7. `new PrettyTextContainer` → `TaskManager::Init` → `DWriteFontMgr::Init()` — 见 ⑤
8. `EditorApp_Init(view_)` → `AppImpl::Init` — 见 ⑥，以及主题/语言/设置加载
9. `create_window`
10. `_app->InitView` + `EditorApp_InitView` → `AppImpl::InitView` → `ServerHandler::initialize`（内部走 worker）
11. `PrettyTextContainer::InitView` → `make_controls`：
    - 创建 4 个侧栏 App 并 `InitView`：FileDirTree / FileSearch / **Notebook**（②）/ **Apps**（③）
    - 创建 `EditorAppType_WebApp`（④：WebView2 环境 + webapps.zip）
12. 命令行参数存在时 `_app->OpenFile(...)`

## 二、耗时点

### ① 设备唯一 id（原：WMI，主线程，建窗口前）
`GetHardwareSerialNumber()` 原来走 WMI 枚举 `Win32_BaseBoard` 取主板序列号：需要 COM、首次连接可能几十到几百毫秒，且发生在建窗口之前。

**已优化**：改为读取注册表 `HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid`（Windows 安装时生成、全局唯一）：一次 `RegGetValueA`，微秒级，无需 COM/WMI。`telemetry::Telemetry::initialize()` 直接使用该值（读不到时退化为随机 GUID）。

### ② `NotebookApp::InitView` 递归扫描笔记目录（原：UI 线程）
`NotebookApp::OpenFolder()` → `ZwFileFind::DoFindEx()`（默认 `bRecursion=TRUE`），同步 `FindFirstFileEx/FindNextFile` 全树遍历并逐个回调建树。笔记目录越大越慢，且默认可见的就是 Notebook 侧栏。

**已优化**：改为在 worker 线程上只做磁盘枚举（记录节点），回到 UI 线程后再把节点物化成树节点，磁盘 I/O 不再占用 UI 线程。

> 注：`RefreshFolder`（懒加载）在 `NotebookApp`/`FileDirTreeApp` 中都是注释状态，说明没有按需展开，因此启动时必须一次性建好整棵树，不能简单地把 `DoFindEx` 改成非递归。

### ③ `RemoteSyncDb::Init`（UI 线程）
`AppsData::EnsureStore` → `RemoteSyncDb::Init`：
- `PrettyUtilsDb::Singleton()` 首次构造：打开 `prettyutils.db3` + `sync_schema()`
- `syncdb::Client::init`：打开 `remote_sync_app.db`、`PRAGMA journal_mode=WAL`、`ensureSchema`、`pruneHistoryLocked`

本身是几次磁盘 I/O + 两条 sqlite 连接。曾经更严重的是它与后台同步线程共用一把锁（网络在锁内），已通过“网络不持锁 + 先建树再启同步”修复。

### ④ 启动即创建 WebApp（WebView2 环境 + webapps.zip）
`PrettyTextContainer.cpp` 在 `make_controls` 中 `EditorApp_Create(EditorAppType_WebApp)`：
- `MsEdgeWebView2::InitEnv` → `CreateCoreWebView2EnvironmentWithOptions(..., GetAppDataFolderPath(), ...)`：异步 API，但会创建/校验用户数据目录并拉起 Edge 子进程，首帧需要等它回调。
- 首次 Navigate（`.localhost` URL）时 `WebAppBundle::AcquireActiveArchive()`：读磁盘 bundle（或把嵌入的 `IDR_ZIP_PRETTY_WEBAPP` 约 800KB 拷入内存）+ `CZipArchive::Load`，都在 UI 线程。

**后续建议**：`AcquireActiveArchive` 预热到后台；WebView2 环境尽早触发以与浏览器进程启动重叠。

### ⑤ `DWriteFontMgr::Init()`
`BuildDefaultFaces()`：加载嵌入字体 + 两次 `GetSystemFontCollection()`（Microsoft YaHei、Segoe UI Emoji）。DirectWrite 首次枚举系统字体可能几十毫秒。

**后续建议**：一般可接受；如需进一步压缩，可把 emoji 回退字体的创建延后到首次用到时。

### ⑥ 首次运行 `Init_File()` 资源落盘
`AppImpl::Init_File()`：仅首次运行（无 `setting_new.json`）会 `ExtractRes_ExtractRes` 写出约 18 个文件（setting、14 个语言文件、tauri_bridge.js）。之后每次启动 `PathFileExists` 直接返回。

**后续建议**：首次运行加 splash，避免黑屏期做批量写盘。

### ⑦ 其它中小项（UI 线程，量小）
- `EditorSetting::LoadSettingFromJson`、`ThemeManager::Scan/LoadActive`（目录遍历 + JSON）
- `EditorAppDb` / `PrettyUtilsDb` 首次构造的 `sync_schema()`
- `Encrypt`（CNG `NCryptOpenKey`/`CreatePersistedKey`）在首次读写加密属性时构造
- `WebAppBundle::Initialize` 读取 `current` 标记文件

## 三、已在后台、不阻塞启动

- `ServerHandler::initialize` 的三件事：`HandleDmpFiles`、`PrewarmSyntaxPlugins`、`PrewarmWebAppBundle` 都走 `PostWorkerTask`
- `SendTelemetry` / `checkForNewVersion` 只发起异步 HTTP（`AriaDowloadMgr` + `std::async`，回调经 `PostUITask`）
- webapp bundle 的 manifest 检查和下载（worker）
- syncdb 后台同步循环（独立线程，网络已在锁外）

## 四、变更记录

| 日期 | 改动 |
| --- | --- |
| 2026-10-05 | ① 设备 id 改为读取 MachineGuid（注册表单次读取，取代 WMI）；② Notebook 启动扫描改为后台枚举 + UI 建树 |
