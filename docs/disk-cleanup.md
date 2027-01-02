# 磁盘清理（Disk Cleanup）

WebView2 内的磁盘清理工具：页面用 web 技术绘制，native 负责目录遍历、体积统计、删除与回收站操作。
本文是调研与设计稿，尚未实现。

- 计划页面地址：`https://prettytext.localhost/diskcleanup`
- 计划入口：主菜单 **应用 → 磁盘清理**；首页磁贴；可选拖入文件夹直接分析

## 0. 决策记录（2026-12-13）

| 编号 | 决策 | 影响 |
| --- | --- | --- |
| D1 | 默认模式采用文档建议：缓存 / 临时 / 开发者缓存永久删除，用户文件与回收站走回收站；结果区分"已释放"与"已移入回收站" | §7.4、§7.7、§8.3 按原样执行，不再讨论 |
| D2 | 提权复用 `PrettyTextSrv`（runas 启动的常驻服务），不做"重启应用为管理员" | 新增 §7.11 的前置条件；提权删除单列为 Phase 2.5 |
| D3 | 页面与 native 命令同版本 exe 发布，不走 bundle 灰度 | `WebAppBundle::kHostApi`（现 5）与 `package.json` 的 `prettytextApi` 不 bump，页面随内置 bundle 一起发 |

## 1. 形态与参考实现

`webapp` 不是 Tauri 应用，而是仿 Tauri 的 WebView2 页面：页面在主窗口里以 `EditorAppType_Setting` 打开成一个标签页
（`projects/PrettyText/PrettyTextContainer.cpp:1489`），通过 `TauriBridge` 收发 invoke/event。

`fileunlock` 是最接近的模板（同样是"扫描 + 列表 + 破坏性操作"）：

| 文件 | 作用 |
| --- | --- |
| `webapp/src/pages/fileunlock/App.tsx` | 主组件：扫描、结果表、确认弹窗、toast |
| `webapp/src/pages/fileunlock/lang.ts` | 中英文案（`L` / `fmt`） |
| `webapp/hybrid-sdk/src/apps/fileunlock.ts` | 命令封装与返回类型 |
| `projects/PrettyUtils/ui/webview/messageroute/FileUnlock.cpp` | `RunInWorkerAndReply` + 三个命令 |

## 2. 新增页面的改动清单

| 位置 | 内容 |
| --- | --- |
| `webapp/diskcleanup/index.html` | 入口 HTML |
| `webapp/src/pages/diskcleanup/` | `main.tsx` / `App.tsx` / `App.css` / `lang.ts` / 图标 svg |
| `webapp/vite.config.ts` | `rollupOptions.input` 增加 `diskcleanup` 入口 |
| `webapp/hybrid-sdk/src/apps/diskcleanup.ts` | 页面 API；在 `apps/index.ts` 导出 |
| `projects/PrettyUtils/ui/webview/messageroute/DiskCleanup.{h,cpp}` | native 命令；在 `AppHandlers.cpp` 的 `RegisterAppHandlers` 内注册（参考 `:605`） |
| `projects/PrettyText/PrettyTextDefine.h` | 命令 id（参考 `PrettyText_CmdFileUnlock`，`:51`） |
| `projects/PrettyText/PrettyTextContainer.cpp` | 菜单项（`:294` 的 `menuApps`）与打开 URL 的 handler（`:1489`） |
| `projects/editor/EditorApp/editor/app/home/HomeApp.cpp` | 首页磁贴（`:305` 附近，含 id/名称/分类/关键词/图标/accent） |
| `include/PrettyUtils/PrettyResStringId.def` + `projects/PrettyRes/src/LangStringList.h` | 中英文菜单串 |
| `webapp && npm run build` | 生成 `webapps.zip` 与 `webapp_version.json`，再重编 C++ |

文案分两套：菜单名走 `PR_STR_*`（`LangStringList.h` 中英成对），页面内部走自己的 `lang.ts`，
语言来自宿主的 `get_system_language`（见 `docs/webapp-i18n.md`，不要用 `navigator.language`）。

开发回路：设置 `PRETTYTEXT_WEBAPP_DEV=http://localhost:5173` 后，`PrettyTextContainer.cpp` 的 `WebAppPageUrl()` 会把本页指向 Vite dev server（`cd webapp && npm run dev`），不必每次重打包 `webapps.zip`；未设置时仍走 `https://prettytext.localhost/diskcleanup`。目前只有本页使用该覆盖，其他页面保持原样。

版本规则：`WebAppBundle::ResolveActiveLocked` 会比较内嵌 bundle 与已下载 bundle 的版本，内嵌包**严格更新**时忽略已下载的包；`EnsureLatest` 也不会下载不比当前版本新的 bundle。本地开发时用 `WEBAPP_VERSION=9999.0.0 npm run build` 给本地包一个高版本（当前已按此生成），即可让内嵌包稳定压过线上包；发布构建必须显式传真实的 `WEBAPP_VERSION`，否则会把客户端钉在本地包上。仍保留 `PRETTYTEXT_WEBAPP_NO_DOWNLOAD=1` 用于完全跳过更新检查。

> 进展（2026-12-15 Phase 3）：`cleanup_large_files` 与 `cleanup_dir_sizes` 已实现，数据来自后台服务维护的 USN 索引代（`projects/PrettyTextSrv/src/mmf` 的 `Store` 只读映射，新模块 `PrettyUtils/base/io/UsnIndexReader`），不做任何目录遍历；页面新增 Analyze 分区：大文件表（阈值 100MB/500MB/1GB，路径+体积）与目录大小（深度 1–4，横向条）；目录大小目前仅支持卷根（`X:\`）。大文件与目录大小的结果都会过滤 NTFS 元数据（`$MFT`、`$Extend` 等）；大文件条目另带 `protection` 原因码（pagefile / hibernation / windows_old / winre / winsxs / installer / update_cache / recycle_bin / system_volume / protected），页面以徽标标注由 Windows 管理的项目。bundle 版本已升到 2026.12.14.2 并发布到 api5。

> 进展（2026-12-15 续）：页面不再启动时探测服务也不弹 UAC——requiresAdmin 行始终可勾选（按 defaultSelected 参与默认勾选），提交清理时若选中的分类含 requiresAdmin 且本进程未提权，就整单走 elevated 交给服务，native 在该作业连接管道失败时按需 runas 启动 prettytext_srv（每进程一次提示，等待管道最长 10s）；拒绝 UAC 或账号不一致时由错误横幅提示；recycle 模式与服务路由仍互斥。

> 进展（2026-12-15）：`CleanupSrvClient` 在管道不可达时按需以 runas 启动 `prettytext_srv.exe`（与 editor 侧相同的 db 目录参数、进程内只弹一次 UAC），页面启动后轮询 `cleanup_service_caps` 最多 8 次/3s；页头的 Not elevated 徽标与警告条已移除，仅在服务最终不可用时保留行内“Run as administrator to clean this category”提示。

> 进展（2026-12-14 续二）：`cleanup_retry_failed` 已实现——本地作业结束时把可重试失败路径存入内存表（按 jobId，10 分钟 TTL、上限 5000 条、保留最近 8 个作业），重试请求只带新 `jobId` 与 `sourceJobId`，native 按分类/模式找回路径并走永久删除或回收站引擎；结果结构相同，新失败会存到新 jobId 下可继续重试；服务侧失败（wire 增加 `categoryId`）暂不生成重试表，页面在服务执行的作业上隐藏重试按钮。

> 进展（2026-12-14 续）：回收站模式（`IFileOperation` + `IFileOperationProgressSink`，每分类专用 STA 线程、512 条一批、固定磁盘校验、取消快速失败）与 `cleanup_list_items`（分页/排序的只读条目清单）已实现；页面支持模式选择（永久删除/移入回收站）、对应确认与结果文案、行内「查看条目」分页预览。提权服务路径仍只支持 permanent（请求里含 recycle 会返回 `recycle_unsupported`）。未做：`cleanup_retry_failed`、`cleanup_recycle_info`/`cleanup_empty_recycle`、§9 用例。

> 进展（2026-12-14）：Phase 1 页面已接入（SDK + 分类列表 + 扫描/取消）。Phase 2 已实现 native 永久删除引擎（`cleanup_execute` 仅 `permanent`、`cleanup_execute_cancel`），并把执行交互接到页面：勾选汇总、确认弹窗、执行进度（`cleanupExecuteProgress` / `cleanupExecuteCategoryDone`）、结果卡片（约释放/删除/失败）、失败明细、取消与终态门禁。未做：回收站引擎与 `cleanup_list_items` / `cleanup_retry_failed` / `cleanup_recycle_info` / `cleanup_empty_recycle`，以及 §9 用例。

## 3. 线程模型

`TauriBridge::HanderJsCall` 在 WebView2 消息回调（UI 线程）里同步执行，因此：

- 任何遍历磁盘的命令都必须 `RegisterAsyncHandler`，内部 `TaskManager::PostWorkerTask`，完成后 `PostUITask` 回包
  （照 `FileUnlock.cpp` 的 `RunInWorkerAndReply` 写）。
- 进度通过 `TauriEventBridge::EmitTo(inst, event, payload)` 推给发起页，页面用 hybrid-sdk 的 `onNativeEvent` 订阅，**推送需节流**（约 200ms 一次）。
- 同步 handler 只用来处理纯内存/轻量查询（如读缓存的分类定义）。

## 4. 现有能力与缺口

可直接复用：

| 能力 | 位置 |
| --- | --- |
| 逐盘 total/free/used | `get_disk_usage`（`AppHandlers.cpp:186`） |
| 列目录（含 size/mtime，非递归） | `dir_list` |
| 单文件 stat | `file_stat` |
| 在资源管理器中定位 | `selectFileInExplorer` / `task_manager_open_file_location` |
| 选目录 | `pickFolder` / `dir_select` |
| 回收站式删除范例 | `ZwFileClipboard.cpp:48`（`IFileOperation` + `FOF_ALLOWUNDO`） |
| worker 池 / 事件桥 / `LOG` | TaskManager / TauriEventBridge / chromium logging |

缺口（本功能的主要成本）：

1. **没有递归体积统计接口**。`dir_list` 同步、非递归、跑在 UI 线程，JS 侧递归扫描会卡死窗口，必须新增 native 遍历。
2. **没有"删除到回收站"**。`file_delete` 是 `std::filesystem::remove` 的永久删除（`FileMessageHander.cpp:547`）。
3. **没有回收站查询/清空**（全仓库无 `SHQueryRecycleBin` / `SHEmptyRecycleBin`）。
4. **没有扫描进度事件**，机制（`EmitTo`）已有，命令没有。
5. **进程是 asInvoker**（`PrettyText.manifest` 只设了 DPI），系统目录大概率 ACCESS_DENIED。提权路径复用已以管理员身份常驻的 `PrettyTextSrv`（D2），前置条件与协议见 §7.11；服务不可用或 profile 不一致时，提权清理整体降级为不可用。
6. 全盘快速统计没有现成封装。仓库里有提权 USN 索引服务（`projects/PrettyTextSrv`、`docs/explorer-vs-everything.md`，
   索引记录含 size / mtime），**若索引已覆盖目标卷**，大文件与目录体积可直接查索引，比遍历快一个数量级；使用前需验证索引可用性与覆盖范围。

## 5. 功能规划

### 5.1 第一梯队：分类清理（MVP）

- 磁盘总览：每个卷的占用条与剩余空间，点入查看可清理量。
- 分类扫描，每类给出体积、文件数、默认勾选状态、风险标签：
  - 用户临时目录 `%TEMP%`、系统 `C:\Windows\Temp`
  - 浏览器缓存：Edge/Chrome 的 `Cache` / `Code Cache` / `GPUCache` / `Service Worker`，Firefox `cache2`
  - 回收站（只查大小 / 清空）
  - 崩溃转储 `%LOCALAPPDATA%\CrashDumps`、WER 报告队列
  - 缩略图与图标缓存 `thumbcache_*.db` / `iconcache_*.db`
  - 开发者缓存：npm / pnpm / yarn、pip、NuGet、cargo registry、Electron 下载缓存
  - 下载目录中 N 天未修改的大文件（默认不勾选）
  - 系统级（标"需管理员"）：`SoftwareDistribution\Download`、Delivery Optimization、`Windows.old`、组件存储清理
- 执行：勾选 → 确认 → 进度 → 报告（释放总量、成功/跳过明细与原因）。
- 三种模式：仅报告 / 回收站 / 永久删除。

### 5.2 第二梯队：空间分析

- 大文件查找：选目录或整卷，阈值可调，按体积排序，定位 / 打开 / 删除。
- 目录体积分析：Top-N 大目录 + 逐层下钻（treemap 用 canvas 或纯 div，不引入新依赖），结果流式回填。
- 筛选：扩展名、修改时间、"N 天未访问"（NTFS last access 可能被关闭，需提示"可能不准"）。

### 5.3 第三梯队：进阶

- 重复文件：大小分桶 → 头部哈希 → 全量哈希（BCrypt / CryptoAPI 足够，不引入库）。
- 已安装程序列表 + 卸载入口（读注册表 Uninstall 键）。
- 定时 / 阈值提醒（剩余空间低于 X%）。
- 清理历史与"上次释放"。
- 规则化白名单与排除路径，分类做成数据驱动。
- 系统级操作以"跳转"为主（cleanmgr / 存储感知），不自行实现 DISM 流程。

## 6. Phase 1 接口细化（只读扫描）

Phase 1 只回答"每类垃圾有多大"，不提供删除入口。接口先把数据形状定死，Phase 2 的清理命令复用同一套分类 id 与统计结构。

### 6.1 约定

- 命令名 snake_case，参数与返回字段 camelCase（与 `file_*` / `dir_list` 一致）。
- 字节数为 uint64 序列化的 JSON number（`double`，2^53 内精确）；时间为 UTC epoch ms。
- `scanId` 由页面生成（`crypto.randomUUID()`）并回传，用于取消和事件过滤；native 不自己造 id。
- 一个 webview 实例同一时刻只允许一个扫描任务（按 `IWebViewInst*` 记录），重复启动返回 `busy`。
- 用户可见文案归页面（id → `lang.ts` 映射）；native 只返回机器数据，但**风险等级、默认勾选、是否需管理员由 native 决定**，页面不自行猜测。
- Phase 1 的所有命令都不接受绝对路径，页面也拿不到任何删除能力。

### 6.2 命令

| 命令 | 同步/异步 | 入参 | 返回 |
| --- | --- | --- | --- |
| `cleanup_categories` | 同步 | 无 | `CleanupCategoriesResult` |
| `cleanup_scan` | 异步 | `CleanupScanRequest` | `CleanupScanResult`（扫描结束或取消后 resolve） |
| `cleanup_scan_cancel` | 同步 | `{ scanId }` | `CleanupCancelResult` |

- `cleanup_categories` 只做路径展开与存在性判断，不遍历，打开页面即可调用；分类表是常量，会话内缓存一次。
- `cleanup_scan` 逐分类串行遍历，边跑边 emit 事件；最终结果仍通过 invoke resolve，页面不靠事件判定结束。
- `cleanup_scan_cancel` 只置取消标志，立即返回，不阻塞。

### 6.3 数据类型

```ts
// webapp/hybrid-sdk/src/apps/diskcleanup.ts

export type CleanupGroup = 'system' | 'browser' | 'developer' | 'user';
export type CleanupRisk = 'safe' | 'caution' | 'danger';
export type CleanupCategoryState = 'scanned' | 'skipped' | 'failed';

/** 分类目录项：静态信息，不含体积。 */
export interface CleanupCategory {
  id: string;                    // 稳定 id，如 "system.temp.user"
  group: CleanupGroup;
  risk: CleanupRisk;
  requiresAdmin: boolean;
  defaultSelected: boolean;
  available: boolean;            // 至少一个根路径存在
  unavailableReason?: 'notFound' | 'notSupported';
  paths: string[];               // 展开后的根路径：显示、"打开位置"、排查
}

export interface CleanupCategoriesResult {
  ok: boolean;
  elevated: boolean;             // false 时 requiresAdmin 的分类会测偏小
  minAgeHoursDefault: number;    // 页面用作用户文件类的初始过滤值
  categories: CleanupCategory[];
}

export interface CleanupScanRequest {
  scanId: string;
  categories?: string[];         // 缺省或空数组 = 全部 available 分类
  minAgeHours?: number;          // 只统计 N 小时未修改的条目；0 = 不过滤
  budgetMs?: number;             // 单分类软预算，缺省 12000；超时置 complete=false 继续下一类
}

/** 单个分类的扫描结果。 */
export interface CleanupCategoryScan {
  id: string;
  state: CleanupCategoryState;
  bytes: number;                 // 命中条目的逻辑大小合计（已应用 minAgeHours）
  files: number;
  dirs: number;
  skipped: number;               // 权限/占用/超长路径/reparse 跳过的条目数
  complete: boolean;             // false = 被预算、取消或权限截断
  needsAdmin: boolean;           // 命中需要管理员的根且当前未提权
  error?: string;                // state === 'failed' 时的错误码
}

export interface CleanupScanResult {
  ok: boolean;
  scanId: string;
  canceled: boolean;
  elevated: boolean;
  startedAt: number;
  elapsedMs: number;
  totalBytes: number;            // 所有 scanned 分类之和
  totalFiles: number;
  categories: CleanupCategoryScan[];
  error?: string;                // 'busy' | 'no_categories' | 'io_error' | ...
}

export interface CleanupCancelResult {
  ok: boolean;
  found: boolean;                // 该 scanId 是否仍在跑
  canceled: boolean;
}
```

页面侧封装：

```ts
export function getCleanupCategories(): Promise<CleanupCategoriesResult>;
export function scanCleanup(req: CleanupScanRequest): Promise<CleanupScanResult>;
export function cancelCleanupScan(scanId: string): Promise<CleanupCancelResult>;
export function onCleanupScanProgress(h: (p: CleanupScanProgress) => void): Promise<UnlistenFn>;
export function onCleanupCategoryDone(h: (p: CleanupCategoryDone) => void): Promise<UnlistenFn>;
```

### 6.4 事件

两个页面私有事件，名字写死在 `apps/diskcleanup.ts`（同 `imageviewer.ts` 的 `printPreviewOpened`，不进 `common/event.ts` 的通用表）：

| 事件 | 载荷 | 时机 |
| --- | --- | --- |
| `cleanupScanProgress` | `CleanupScanProgress` | 扫描中节流推送（≥200ms 或每 4096 个条目） |
| `cleanupCategoryDone` | `CleanupCategoryDone` | 每个分类结束（含 skipped / failed） |

```ts
export interface CleanupScanProgress {
  scanId: string;
  categoryId: string;
  phase: 'enumerate' | 'measure';
  files: number;       // 本分类已完成条目
  bytes: number;
  currentPath: string; // 最近处理路径，页面截断显示
  elapsedMs: number;
}

export interface CleanupCategoryDone {
  scanId: string;
  category: CleanupCategoryScan;
}
```

页面用 `cleanupCategoryDone` 填行、用 `cleanupScanProgress` 走实时计数；两者都按 `scanId` 过滤，避免上一次扫描的迟到事件污染新结果。

### 6.5 Phase 1 分类目录

| id | group | 根路径（模板由 native 展开） | 默认勾选 | risk | admin |
| --- | --- | --- | --- | --- | --- |
| `system.temp.user` | system | `%TEMP%` | ✓ | safe | 否 |
| `system.temp.windows` | system | `%WINDIR%\Temp` | ✓ | safe | 部分 |
| `system.crash_dumps` | system | `%LOCALAPPDATA%\CrashDumps` | ✓ | safe | 否 |
| `system.wer` | system | `%PROGRAMDATA%\Microsoft\Windows\WER`、`%LOCALAPPDATA%\Microsoft\Windows\WER` | ✗ | caution | 部分 |
| `system.thumbnails` | system | `%LOCALAPPDATA%\Microsoft\Windows\Explorer\thumbcache_*.db`、`iconcache_*.db` | ✗ | caution | 否 |
| `system.recycle_bin` | system | 回收站（`SHQueryRecycleBinW`，只报体积） | ✗ | caution | 否 |
| `system.update_cache` | system | `%WINDIR%\SoftwareDistribution\Download` | ✗ | danger | 是 |
| `browser.edge.cache` | browser | `%LOCALAPPDATA%\Microsoft\Edge\User Data\*\{Cache,Code Cache,GPUCache}` | ✓ | safe | 否 |
| `browser.chrome.cache` | browser | `%LOCALAPPDATA%\Google\Chrome\User Data\*\{同上}` | ✓ | safe | 否 |
| `browser.firefox.cache` | browser | `%LOCALAPPDATA%\Mozilla\Firefox\Profiles\*\cache2` | ✓ | safe | 否 |
| `developer.npm` | developer | `%LOCALAPPDATA%\npm-cache` | ✓ | safe | 否 |
| `developer.pnpm` | developer | `%LOCALAPPDATA%\pnpm\store`、`%LOCALAPPDATA%\pnpm-cache` | ✓ | safe | 否 |
| `developer.pip` | developer | `%LOCALAPPDATA%\pip\Cache` | ✓ | safe | 否 |
| `developer.nuget` | developer | `%USERPROFILE%\.nuget\packages` | ✓ | safe | 否 |
| `user.downloads` | user | `%USERPROFILE%\Downloads`（仅文件，默认 `minAgeHours=720`） | ✗ | caution | 否 |

`system.recycle_bin` 不走文件遍历，直接 `SHQueryRecycleBinW` 取字节数与条目数（`files` 有效，`dirs`/`skipped` 为 0）。Phase 1 只显示数字，清空在 Phase 2。

`Windows.old`、组件存储（WinSxS）、休眠文件不进 Phase 1：要么无法可靠测量，要么给出的是无法执行的承诺。

### 6.6 字段语义

- `bytes`：文件逻辑大小（`nFileSizeHigh/Low`）之和，不含目录项本身开销。硬链接按每条路径各计一次（高估）；NTFS 压缩/稀疏文件也按逻辑大小（会比真实可释放簇大）。页面需标注"估算值"。
- `files` / `dirs`：计入统计的条目数，均已应用 `minAgeHours`。
- `minAgeHours`：按 `LastWriteTime` 判定，只过滤文件；目录不过滤，避免整棵子树被误跳。`0` / 缺省表示不过滤。
- `skipped`：打不开的目录与文件（`ACCESS_DENIED`、共享冲突、超长路径）以及主动跳过的 reparse point 计数；扫描不中断，只累加。
- `complete`：`false` 表示数字化不完整——预算超时、取消，或出现读取失败（`skipped` 中的权限/IO 项）；只跳过 reparse point 不影响 `complete`。页面据此显示"≈"。
- `needsAdmin`：命中 `requiresAdmin` 的根且当前未提权。此时 `available` 仍为 true（可能读到一部分），页面提示"以管理员身份重扫更准确"。
- `state`：`skipped` = 未执行（不可用、被取消）；`failed` = 根路径打开即失败，`error` 给错误码。
- 路径：UTF-8 宽松编码，无法映射的码位替换为 U+FFFD，仅用于显示；Phase 2 删除按 id 重扫，不回用页面传回的路径。
- 计时：`startedAt` / `elapsedMs` 用 `QueryPerformanceCounter`，避免系统时间跳变。

### 6.7 错误码与取消

| `error` | 场景 | 页面处理 |
| --- | --- | --- |
| `busy` | 该 webview 已有扫描在跑 | 忽略新请求，回到"扫描中" |
| `no_categories` | 请求的分类全部不可用 | 提示无可扫描内容 |
| `invalid_scan_id` | 取消时 scanId 为空 | 内部错误，不提示用户 |
| `io_error` | 打开根路径等整体失败 | 行内错误 + 重试 |

取消语义：置位后当前分类尽快收尾（`complete=false`），剩余分类 `state='skipped'`、体积为 0，`result.canceled=true`，invoke 正常 resolve（不 reject）。页面保留已完成数字，未跑的显示"未扫描"。

### 6.8 页面状态映射

| 分类状态 | UI |
| --- | --- |
| 扫描前 | 体积显示 `—`，勾选框取 `defaultSelected` |
| 收到 `cleanupScanProgress` | 该行实时字节数 + 当前路径（单行省略） |
| `scanned` 且 `bytes > 0` | 显示体积，保持勾选 |
| `scanned` 且 `bytes = 0` | 显示 0，勾选框禁用 |
| `needsAdmin` | 体积后加"?"，行内提示需要管理员 |
| `skipped` / `failed` | 灰行 + 原因，勾选框禁用 |
| `complete = false` | 体积前加"≈"，tooltip 说明原因 |

### 6.9 native 实现要点

- 分类表是 `DiskCleanup.cpp` 里的常量表（id / group / risk / admin / 根路径模板）；路径用 `SHGetKnownFolderPath` + `ExpandEnvironmentStringsW` 展开，浏览器 profile 的 `*` 用一次 `FindFirstFileW` 展开。
- 遍历用 `FindFirstFileExW(..., FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH)` + 显式栈（不用递归），路径加 `\\?\` 前缀；命中 `FILE_ATTRIBUTE_REPARSE_POINT` 时计一次 `skipped` 并跳过，不跟随。
- 每个 job 一个 `std::atomic_bool` 取消标志和 `scanId → job` 表（加锁，按 `IWebViewInst*` 归属）；emit 一律 `PostUITask` 回 UI 线程并校验 `inst` 仍有效。
- 分类串行、单 job 单线程：机械盘上不会因并发把系统拖死；页面的"渐进感"来自逐分类事件。
- Phase 1 不缓存体积，每次现算；分类目录缓存一次即可。

### 6.10 后续阶段预留

Phase 2 的动作类命令见 §7（分类 id 与统计结构不变）。

Phase 3 的空间分析另起命令（`cleanup_large_files` / `cleanup_dir_sizes`），不复用 `cleanup_scan`：它们的输出是条目列表与树，不是分类体积。

## 7. Phase 2 接口细化（执行）

Phase 2 在 Phase 1 的扫描结果上增加"删"。核心不变式：**页面只提交分类 id 与过滤条件，待删的绝对路径始终由 native 重新枚举得到**，页面回传的路径不参与删除。

### 7.1 命令

| 命令 | 同步/异步 | 入参 | 返回 |
| --- | --- | --- | --- |
| `cleanup_execute` | 异步 | `CleanupExecuteRequest` | `CleanupExecuteResult` |
| `cleanup_execute_cancel` | 同步 | `{ jobId }` | `CleanupCancelResult`（复用 §6.3 结构） |
| `cleanup_retry_failed` | 异步 | `{ jobId, sourceJobId }` | `CleanupExecuteResult` |
| `cleanup_list_items` | 异步 | `CleanupItemsRequest` | `CleanupItemPage` |
| `cleanup_recycle_info` | 异步 | 无 | `CleanupRecycleInfo` |
| `cleanup_empty_recycle` | 异步 | 无 | `CleanupEmptyRecycleResult` |

- 扫描与执行共用一个"每实例单任务槽"：扫描进行中启动 execute、或反之，都返回 `busy`。
- `cleanup_execute` 内部先 measure 再 delete，两阶段各发进度事件；最终结果仍由 invoke resolve，事件只用于界面。
- `cleanup_list_items` 是"查看内容/确认清单"，只读、分页（默认 100 条/页），不参与删除。
- `cleanup_recycle_info` / `cleanup_empty_recycle` 独立于分类流程：回收站不是按路径删，只能整体清空。

### 7.2 数据类型

```ts
export type CleanupDeleteMode = 'permanent' | 'recycle';

export interface CleanupExecuteItem {
  id: string;                    // 分类 id，必须来自上一轮扫描的 categories
  mode?: CleanupDeleteMode;      // 覆写请求级 mode，缺省沿用
}

export interface CleanupExecuteRequest {
  jobId: string;                 // 页面生成，用于取消与事件过滤
  mode: CleanupDeleteMode;       // 请求级缺省模式
  items: CleanupExecuteItem[];
  minAgeHours?: number;          // 与扫描同一口径，缺省 0
  protectRecentMinutes?: number; // 执行期保护：跳过 N 分钟内改过的条目，缺省 15
}

export interface CleanupCategoryResult {
  id: string;
  mode: CleanupDeleteMode;
  state: 'done' | 'partial' | 'failed' | 'skipped';
  measuredBytes: number;         // 执行前重新统计的"本可删"体积
  deletedBytes: number;          // 实际删掉的逻辑大小
  deletedFiles: number;
  deletedDirs: number;
  failedFiles: number;
  failedBytes: number;
  errors: {                      // 与 §7.8 的原因一一对应，只计数不存路径
    accessDenied: number;
    inUse: number;
    pathTooLong: number;
    recent: number;
    other: number;
  };
  error?: string;                // state === 'failed' 时的错误码
}

export type CleanupFailureReason =
  | 'access_denied' | 'in_use' | 'read_only' | 'path_too_long'
  | 'io_error' | 'recent' | 'policy_skip' | 'recycle_unsupported';

export interface CleanupFailure {
  path: string;                  // 仅用于显示与"打开位置"
  reason: CleanupFailureReason;
  retryable: boolean;
}

export interface CleanupExecuteResult {
  ok: boolean;
  jobId: string;
  canceled: boolean;
  mode: CleanupDeleteMode;       // 请求级模式，分类可能已覆写
  startedAt: number;
  elapsedMs: number;
  freedBytes: number;            // 永久删除释放的字节（永久模式才非 0）
  recycledBytes: number;         // 移入回收站的字节（未释放空间）
  deletedFiles: number;
  deletedDirs: number;
  failedFiles: number;
  failures: CleanupFailure[];    // 上限 200 条
  failuresTruncated: boolean;
  categories: CleanupCategoryResult[];
  error?: string;                // 'busy' | 'no_items' | 'invalid_category' | ...
}

export interface CleanupItemsRequest {
  categoryId: string;
  offset: number;
  limit: number;                 // 上限 500
  sort?: 'size' | 'mtime' | 'path';  // 缺省 size 降序
  minAgeHours?: number;
}

export interface CleanupItemPage {
  ok: boolean;
  total: number;                 // 当前过滤条件下的条目总数
  offset: number;
  items: { path: string; size: number; mtime: number; isDir: boolean }[];
}

export interface CleanupRecycleInfo {
  ok: boolean;
  bytes: number;
  items: number;
  drives: { root: string; bytes: number; items: number }[];
}

export interface CleanupEmptyRecycleResult {
  ok: boolean;
  freedBytes: number;
  items: number;
  error?: string;                // 'busy' | 'shell_error'
}
```

### 7.3 事件

| 事件 | 载荷 | 时机 |
| --- | --- | --- |
| `cleanupExecuteProgress` | `CleanupExecuteProgress` | 节流推送（≥200ms 或每 256 个条目） |
| `cleanupExecuteCategoryDone` | `{ jobId, category: CleanupCategoryResult }` | 每个分类结束 |

```ts
export interface CleanupExecuteProgress {
  jobId: string;
  categoryId: string;
  phase: 'measure' | 'delete';
  filesDone: number;
  filesTotal: number;   // measure 阶段结束后才可信
  bytesDone: number;
  bytesTotal: number;
  currentPath: string;
  elapsedMs: number;
}
```

与 Phase 1 相同，事件按 `jobId` 过滤；`measure` 阶段用来给进度条定总量，`delete` 阶段推进。

### 7.4 执行语义

1. 校验 `jobId` 非空、`items` 非空、分类 id 存在且 `available`、模式合法（`system.recycle_bin` 不接受 execute，只能清空）。
2. 逐分类：重新枚举根路径 → 应用 `minAgeHours` 与 `protectRecentMinutes` → 得到本轮真正要删的文件集合（`measuredBytes`）。
3. 先文件后目录、目录自底向上删除；**分类根目录本身永不删除**，只删其内容。
4. 单个条目失败只记录，不中断；整类根路径打不开才是 `state='failed'`。
5. 结束后回包，页面展示"预计 X → 实际 Y"，失败项可重试。

模式默认建议（页面初始值）：缓存/临时/开发者缓存 → `permanent`；回收站、下载目录等用户文件 → `recycle`。回收站模式不释放空间，UI 必须显示"已移入回收站"而不是"已释放"。

### 7.5 两种删除引擎

| 模式 | 实现 | 说明 |
| --- | --- | --- |
| `permanent` | Win32 `DeleteFileW` / `RemoveDirectoryW` | 无 COM、无 shell 开销，适合成千上万个小文件；不弹任何 UI |
| `recycle` | `IFileOperation` + `FOF_ALLOWUNDO`（参考 `ZwFileClipboard.cpp:48`） | 专用 STA 线程上创建（细节见 §7.5.1）；`FOF_NO_UI` 避免进度框；分批 `QueueDeleteItem` + `PerformOperations`（每批 512 条），保证取消延迟有界 |

- 回收站模式只在固定磁盘可靠：根路径全部为 `DRIVE_FIXED` 时才报 `recycleSupported`，否则该分类的回收入口需禁用或明确降级为永久删除（失败原因 `recycle_unsupported`）。
- 永久删除不尝试"重启后删除"（`MoveFileEx` 延迟删除），也不强行清只读属性：失败就如实报告。

### 7.5.1 回收站模式：COM 初始化与消息泵

**线程选择**

- 现有 worker 池线程在 `BackendTaskPool::InitWorkerThread`（`projects/PrettyUtils/base/algorithm/BackendTask.cpp:35`）里一次性执行 `CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)`，线程不退出也不 `CoUninitialize`；但它们**不泵消息**，一次删除又可能连续几分钟。
- 因此 `recycle` 模式不进共享池：每个 job 起一个 `std::thread`，函数体内 `CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)`（与 `PrettyScreenShot/main.cpp:2631`、`PrettyColorPicker/main.cpp:28` 一致），任务结束时 `CoUninitialize()` 配对。**只有自己新建的线程能这样配对**；池线程的任务体里绝不能 `CoInitializeEx`/`CoUninitialize`，否则会把该线程上后续任务置于未初始化状态。
- 返回值：`S_OK` 与 `S_FALSE` 都可用；`RPC_E_CHANGED_MODE` 表示该线程已有 MTA 套间，新线程不该出现，按 `com_init_failed` 失败并 `LOG(ERROR)`，不要硬走 MTA。
- 该线程只做文件操作；回包与进度事件一律 `PostUITask`，不碰 HWND 或 UI 对象。

**对象与批次**

- `CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op))`，然后 `SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR)`。`FOF_NO_UI` 就是这四项的组合，显式写便于排查。**不设 owner window**：`SetOwnerWindow` 会把 shell 的进度或错误 UI 投到主窗口，与"全静默"冲突，还会引入跨线程窗口消息。
- 一个 `IFileOperation` 只用一批：`QueueDeleteItem` 攒到 512 条 → `PerformOperations()` → `Release()` → 下一批重新 `CoCreateInstance`。同一对象跨多次 `PerformOperations` 复用没有文档保证。
- 每批挂一个 `IFileOperationProgressSink`（`Advise` / `Unadvise`），逻辑集中在两个回调（其余返回 `S_OK`，批次计数与兜底见 §7.5.2）：
  - `PostDeleteItem`：`hrDelete` 就是单项结果，成功计数，失败按 HRESULT 映射原因（见下表）；
  - `PreDeleteItem`：检查取消标志，返回 `HRESULT_FROM_WIN32(ERROR_CANCELLED)` 让 shell 放弃该项。
  - 其余回调一律返回 `S_OK`，不实现逻辑。
- 释放顺序：`Unadvise` 先于 `Release`，sink 的生命周期要覆盖整批；接口用裸指针 + 手动 `Release()`（同 `ZwFileClipboard.cpp` 的写法，仓库没有 com_ptr 封装）。

**路径与条目**

- `SHCreateItemFromParsingName` 只接受 Win32 路径：入队前去掉 `\\?\` 前缀；超过 `MAX_PATH` 的条目在回收站模式直接记 `path_too_long` 跳过（shell 对超长路径支持不稳定，跳过比半途失败干净）。
- 只排队文件，不排队目录：目录逐个进回收站会让统计与取消都变复杂；Phase 2 统一"只删文件、保留空目录"，与永久模式一致。
- 同一路径重复入队会返回"找不到"类结果，按 `gone` 处理（不计失败、不计释放）。

**消息泵**

- 每批 `PerformOperations` 返回后、以及每次进度节流，调用一次：

```cpp
while (::PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
  ::TranslateMessage(&msg);
  ::DispatchMessage(&msg);
}
```

- 目的：STA 上 shell 仍可能向本线程投递消息（即使 UI 被 `FOF_NO_UI` 抑制，也可能有隐藏窗口与回调），不泵就会压住它们。本线程没有窗口，`PeekMessage(nullptr)` 只取线程消息，够用。
- `PerformOperations` 自身是同步阻塞、批内无法泵消息，这正是批大小取 512 的原因：单次阻塞有界，取消与消息处理延迟也就有界。

**HRESULT → 失败原因**

| HRESULT | 含义 | 映射 |
| --- | --- | --- |
| `0x80070005` | E_ACCESSDENIED | `access_denied` |
| `0x80070020` | ERROR_SHARING_VIOLATION | `in_use` |
| `0x80070002` / `0x80070003` | 找不到文件 / 路径 | `gone`（不计失败） |
| `0x800700CE` | ERROR_FILENAME_EXCED_RANGE | `path_too_long` |
| `0x80070015` / `0x8007001F` | 设备未就绪 / 一般故障 | `io_error` |
| `0x80070490` | shell 项解析失败 | `policy_skip` |
| `COPYENGINE_E_*` | 回收站或引擎拒绝（配额、卷不支持） | `recycle_unsupported` |

**回收站的前提条件**

- `FOF_ALLOWUNDO` 只在固定磁盘、回收站未被禁用、条目未超回收站配额时生效，否则 shell **静默永久删除**。所以执行前按 `GetDriveTypeW` 校验根路径（全部 `DRIVE_FIXED` 才允许回收站模式），UI 也要明说"若系统设置为不送入回收站，此模式等同永久删除"。
- "存储感知"或资源管理器可能同时在清空回收站，`SHQueryRecycleBinW` 的数字会抖动，报告里只作参考。

**结束与异常**

- 正常路径：`Unadvise` → `Release` → `CoUninitialize()` → `PostUITask` 回包。
- 异常路径（`_com_error`、内存分配失败）：捕获后仍要释放对象并 `CoUninitialize`，结果回 `com_error`，已删除部分照常计数。
- 页面在删除中被销毁：置取消标志，任务在下一批边界结束后自行退出，回包丢弃（`inst` 失效判断同 §6.9）。
- 依赖：`ole32.lib` / `shell32.lib`，头文件 `shobjidl_core.h`（`shlobj.h` 已在 `ZwFileClipboard.cpp` 引入）。

### 7.5.2 回收站模式的进度回调（IFileOperationProgressSink）

仓库目前没有任何 `IFileOperationProgressSink` 实现（`ZwFileClipboard.cpp` 只用了 `GetAnyOperationsAborted`），这套回调要从头写。

**回调线程与时机**

- sink 的所有方法都在 `PerformOperations()` 内部、**调用它的那个 STA 线程**上同步回调，因此计数器可以是普通成员变量、不需要锁；跨线程共享的只有取消标志（`std::atomic_bool`）。
- 回调期间 shell 阻塞等待返回，任何耗时操作都会直接拖慢删除（尤其 `PostDeleteItem` 是逐条调用）。回调里只做：查预存大小、计数、更新 `currentPath`、按节流发事件。
- 不要在回调里调用 shell（`SHCreateItemFromParsingName`、`IFileOperation`、`SHGetFileInfo` 等）——有重入风险；也不要逐条 `LOG`。

**要实现的方法**

| 方法 | 何时调用 | 我们的处理 |
| --- | --- | --- |
| `StartOperations` | 一批开始 | 清零批次计数，返回 `S_OK` |
| `PreDeleteItem(dwFlags, psiItem)` | 每个条目删除前 | 检查取消标志；已取消则返回 `HRESULT_FROM_WIN32(ERROR_CANCELLED)` |
| `PostDeleteItem(dwFlags, psiItem, hrDelete, psiNewlyCreated)` | 每个条目处理完 | 按 `hrDelete` 判成败、累加字节与计数；`psiNewlyCreated` 对删除恒为 `nullptr` |
| `FinishOperations(hrResult)` | 一批结束 | 记录批次级 HRESULT，用于"没有任何单项回调"的兜底 |
| `UpdateProgress(iWorkTotal, iWorkSoFar)` | 引擎进度 | 只当心跳（条目数），不驱动 UI；总字节来自 measure 阶段 |
| `Pre/PostRenameItem`、`Pre/PostMoveItem`、`Pre/PostCopyItem`、`Pre/PostNewItem`、`Reset/Pause/ResumeTimer` | 不适用 | 一律 `S_OK`，不实现逻辑 |

**字节数从哪来**

sink 只给条目（`IShellItem`），不给大小，也不该在回调里 stat（额外 I/O + 阻塞引擎）。做法：

- 入队时把每个路径的 `GetFileAttributesExW` 大小记进批次表 `std::unordered_map<std::wstring, uint64_t>`，键是 `GetFullPathNameW` 规范化后的大小写不敏感字符串。
- `PostDeleteItem` 里用 `psiItem->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING)` 取回路径 → 规范化 → 查表；命中累加字节，未命中只计条目数并记一条 `LOG(WARNING)`（不要逐项打）。
- `GetDisplayName` 的形态可能与入队时不同（盘符 / UNC / 尾斜杠），两端都要规范化后再比较，否则会大面积漏计。

**取消**

- `IFileOperation` 没有 `Abort()`。唯一手段是让 `PreDeleteItem` 返回失败 HRESULT：该项被跳过（对目录是整棵子树），引擎继续处理队列里的下一个条目。
- 所以取消必须"快速失败"：置位后每个后续 `PreDeleteItem` 立即返回 `HRESULT_FROM_WIN32(ERROR_CANCELLED)`，代价只是一次空回调；响应粒度是"当前条目处理完"，不是整批（批大小 512 只是给 `PerformOperations` 的阻塞时长兜底）。
- `GetAnyOperationsAborted` 只在有 UI 且用户点了取消时为 TRUE，静默模式永远拿不到，不要依赖。
- 取消后 `PerformOperations` 仍可能返回 `S_OK`，结果里的 `canceled` 只信我们自己的标志位。

**事件节流与回包**

- 计数在 sink 内更新，事件在 `PostDeleteItem` 里按时间节流：距上次 emit ≥200ms 或累计 256 条才发一次；载荷是值拷贝（`filesDone` / `bytesDone` / `currentPath` / `elapsedMs`），不捕获 sink 的 `this`。
- `filesTotal` / `bytesTotal` 取 measure 阶段结果；执行期间文件可能增减，`bytesDone` 允许超过 `bytesTotal`，页面按 `max` 夹紧显示。
- 每批 `FinishOperations` 之后强制发一次，保证批次边界上的数字准确。

**计数一致性**

- 删除目录时引擎会递归回调子项：目录本身一项 + 每个子项各一项，`psiItem` 分别是它们；目录项自身大小不入表，因此不会重复计字节。
- 同一路径重复入队会得到"找不到"类结果，记 `gone`（不计失败、不计释放）。

**引用计数与生命周期**

- 仓库没有 ATL 的 `CComPtr`，sink 手写一个轻量 COM 对象：`QueryInterface` 支持 `IUnknown` 与 `IFileOperationProgressSink`，`AddRef`/`Release` 用 `InterlockedIncrement/Decrement`，归零 `delete this`。
- `Advise` 会 `AddRef`，`Unadvise` 之后由我们 `Release`；sink 必须覆盖整批生命周期（不能放栈上，shell 可能延长引用）。
- sink 只在创建它的 STA 线程被调用，不做跨套间 marshal，也不需要 `CoMarshalInterThreadInterfaceInStream`。

**代码骨架**

```cpp
struct RecycleSink : IFileOperationProgressSink {
  std::atomic_bool& cancel;     // 页面取消标志
  RecycleProgress&  progress;   // 计数、节流状态、批次 path -> size 表

  HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem*) override {
    return cancel.load() ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;
  }

  HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem* item,
                                           HRESULT hrDelete, IShellItem*) override {
    const std::wstring path = NormalizedDisplayPath(item);  // 失败时返回空
    if (SUCCEEDED(hrDelete)) progress.OnDeleted(path);
    else if (hrDelete == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
             hrDelete == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) progress.OnGone(path);
    else progress.OnFailed(path, hrDelete);
    progress.MaybeEmit();
    return S_OK;
  }

  // 其余回调：return S_OK;
};
```

- 其余失败按 §7.5.1 的 HRESULT 表映射；映射不出来的一律记 `io_error`，并把原始 HRESULT 写进日志。
- `OnGone` 不进入 `failures`，但仍要推进 `filesDone`，否则进度条会停在 99%。

**常见陷阱**

- `PostDeleteItem` 里不能因为 `hrDelete == S_OK` 就推断父目录也删掉了：目录项与子项是独立回调。
- `psiNewlyCreated` 只用于复制/移动，删除时为 `nullptr`；任何回调里都不要 `Release` 传入的 `IShellItem`，所有权在调用方。
- `UpdateProgress` 的 `iWorkTotal` 在不同 Windows 版本上语义不一致（有时按条目、有时含字节权重），只能当心跳。
- `FinishOperations` 的 `hrResult` 失败、却没有任何单项失败时，整批补记一条 `io_error`，避免"显示成功但什么都没删"。

### 7.6 过滤与保护规则

- 与扫描同一套 `minAgeHours`（按 `LastWriteTime`、只过滤文件）；页面把扫描时的值原样带入，避免"看到的"和"删掉的"不一致。
- `protectRecentMinutes`（默认 15）：执行期额外跳过刚被写入的条目，防止把正在运行的程序刚创建的临时文件删掉；被跳过的计入 `errors.recent`。
- 不跟随 reparse point / junction；命中记 `policy_skip`。
- 授权根（allowlist）：目标必须落在该分类当前展开的根之下，且不等于根自身；分类表是唯一授权来源，页面不能扩大范围。
- 禁止根（denylist）：即使落在分类根内也拒绝删除——卷根、`%WINDIR%`（仅放行 `%WINDIR%\Temp`、`%WINDIR%\SoftwareDistribution\Download` 这类被分类显式授权的子目录）、`%WINDIR%\System32`、`%ProgramFiles%`、`%ProgramData%` 根、用户目录根本身、`System Volume Information`、`$Recycle.Bin`、本程序所在目录。
- 目标路径必须落在该分类当前展开的根之下（规范化 + `PathIsPrefix` 式比较，不区分大小写）；命名空间路径（`\\?\`、UNC）先归一化再校验。
- 空目录不删（体积为 0，删了只会让用户困惑）。

### 7.7 结果口径

- `freedBytes` 只统计永久删除，等于被删文件的逻辑大小之和，**不等于磁盘可用空间增量**（簇对齐、硬链接、被占用文件的延迟回收都会让真实增量偏小）；UI 用"约释放"。
- `recycledBytes` 是移入回收站的部分，只有 `cleanup_empty_recycle` 之后才变成可用空间，结果里单独统计。
- 一个 job 内可以混用两种模式（按分类覆写 `mode`），因此两个字节字段都要展示。
- `measuredBytes` 与 Phase 1 扫描值允许有偏差（两次枚举之间文件会变），页面以 `measuredBytes` 为基准做"预计 / 实际"对比。

### 7.8 失败原因与重试

| `reason` | 含义 | `retryable` |
| --- | --- | --- |
| `access_denied` | 权限不足（系统目录、其他用户） | 否（需提权后另起任务） |
| `in_use` | 被进程占用 | 是（关闭程序后可重试） |
| `read_only` | 只读属性 | 否 |
| `path_too_long` | 超出长度限制 | 否 |
| `io_error` | 其他 I/O 错误 | 是 |
| `recent` | 命中 `protectRecentMinutes` | 是（稍后重试） |
| `policy_skip` | 保护路径 / reparse / 越界 | 否 |
| `recycle_unsupported` | 非固定磁盘，回收站不可用 | 否（改用永久删除） |

`cleanup_retry_failed` 让 native 保留上一个 job 的可重试失败路径（内存表，按 `sourceJobId` 索引，10 分钟 TTL，上限 5000 条），页面传入新 `jobId` 即可重试，**仍不接受页面传路径**。重试结果结构完全相同。

### 7.9 取消

`cleanup_execute_cancel` 置位后：

- `permanent` 模式在下一个条目边界停止；`recycle` 模式在当前批次结束（≤512 条）后停止，不再排新批次。
- 已删除的保持已删除，结果 `canceled=true`，正在处理的分类 `state='partial'`，未开始的 `state='skipped'`。
- 正常 resolve，不 reject；页面保留已统计的数字并提示"已取消，剩余未处理"。
- 任务槽在取消完成后才释放，期间新的 execute / scan 返回 `busy`。

### 7.10 native 实现要点

- 执行入口与扫描共用 job 表与取消标志（§6.9），但删除必须严格串行：同一时刻只允许一个删除任务，避免两条路径同时操作同一目录树。
- `recycle` 模式：按 §7.5.1 起专用 STA 线程，逐批创建 `IFileOperation` 并用 `IFileOperationProgressSink` 收集单项结果；不要把这段逻辑塞进 `PostWorkerTask`（池线程无消息泵，且长任务会占用并行槽）。
- `permanent` 模式：`FindFirstFileExW` 枚举 + 自底向上删除；遇到 `ERROR_SHARING_VIOLATION` 记 `in_use`，`ERROR_ACCESS_DENIED` 记 `access_denied`，其余归 `io_error`。
- 日志：每个分类一行 `LOG(WARNING)` 汇总（删除数/失败数/字节数），逐条失败只记前 20 条，避免刷日志。
- 执行前不做整盘可用空间预检；结束后由页面刷新 `get_disk_usage` 对比。

### 7.11 提权删除：复用 PrettyTextSrv

D2 指定提权走常驻的 `prettytext_srv.exe`。它确实是管理员权限（GUI 用 `ShellExecuteExW(runas)` 拉起，见 `PrettyTextSrvClient.cpp:515`），但**它是一个索引服务，不是删除服务**，直接拿来执行删除需要先补四个前置条件，否则等于开了一个本地提权口子。

**现状事实**

- 传输：命名管道 `\\.\pipe\PrettyTextSrv.<sid><suffix>`，DACL 限定同一用户；协议是 16 字节头 + 定长载荷的二进制帧（`PrettyTextSrv/src/ipc/protocol.h`）。
- 鉴权：服务端用 `GetNamedPipeClientProcessId` + 映像路径校验"只允许旁边的 PrettyText.exe"，并且只服务一个客户端 PID。
- **但 GUI 现在传的是 `--allow-any-client`**（`PrettyTextSrvClient.cpp:523`），该参数把映像路径与单 PID 两道校验全关掉。今天无害（只读索引），加上删除后就变成"任何本地进程都能让提权进程删文件"。
- 协议目前没有通用请求/应答：GUI→服务只有 `MSG_SUBSCRIBE` / `MSG_SHUTDOWN`，服务→GUI 是状态与 USN 广播；没有 payload 任意、带进度、可取消的作业模型。

**前置条件（全部满足才允许开启删除能力）**

1. **P1 关掉 any-client**：✅ 已改（2026-12-14）——`PrettyTextSrvClient::StartService` 不再传 `--allow-any-client`，仅保留 `PRETTYTEXT_SRV_ALLOW_ANY_CLIENT=1` 这个调试开关（由服务端自己读环境变量）。服务端 `allowAnyClient_ == true` 时**直接拒绝**清理类消息的硬约束随清理协议一起加（P2.5 协议落地时生效）。
2. **P2 策略下沉到服务端**：✅ 共享模块已建（2026-12-14）——`projects/CleanupShared/CleanupPolicy.{h,cpp}`，包含分类表、根展开、通配过滤/年龄判定、保护路径、失败原因映射、文件枚举，不依赖项目内头文件；已编入 `PrettyUtils`（`DiskCleanup.cpp` 改为引用它）和 `prettytext_srv`（CMake 源文件列表）。服务端作业实现时直接调用同一模块复核，GUI 传来的 id 只是索引。
3. **P3 同用户校验**：✅ 服务端已实现（2026-12-14）——`MSG_CLEANUP_HELLO` 交换 SID 与 profile（服务端取自身 token SID + `%USERPROFILE%`），两者都一致才把该连接标记为允许提交清理作业；客户端侧在同一轮接线时补上。
4. **P4 生命周期归属连接**：✅ 服务端已实现（2026-12-14）——作业记录提交连接 id，`dropClient` 发出取消，`stop()` 先取消并 join 工作线程再关连接；`MSG_MAINTENANCE` 期间的取消可后续补。

**协议扩展**（新增 MsgType，现有编号不动）

| 消息 | 方向 | 载荷 |
| --- | --- | --- |
| `MSG_CLEANUP_CAPS` | 服务→GUI | `[u32 supported]`；旧服务不回应即视为不支持，页面把提权入口置灰 |
| `MSG_CLEANUP_HELLO` | 双向 | `[sid][profile]`，校验同用户 |
| `MSG_CLEANUP_JOB` | GUI→服务 | `jobId`、`mode`、分类 id 列表、展开后的绝对根、`minAgeHours`、`protectRecentMinutes` |
| `MSG_CLEANUP_PROGRESS` | 服务→GUI | 节流后的进度（§7.3 字段子集） |
| `MSG_CLEANUP_DONE` | 服务→GUI | 完整结果，字段同 §7.2（失败清单上限 200） |
| `MSG_CLEANUP_CANCEL` | GUI→服务 | `jobId` |

结果以服务端计数为准：GUI 只做展示，不重复统计字节。

> 进展（2026-12-14 追加）：`PrettyUtils/base/io/CleanupSrvClient` 已接入——阻塞式 IPC 客户端（CAPS/HELLO/JOB/PROGRESS/DONE/CANCEL，取消走同进程辅助连接，服务端按 PID 匹配），`cleanup_execute` 支持 `"elevated": true` 将整个作业路由到服务（进度/分类事件/结果结构对页面保持不变），并新增异步命令 `cleanup_service_caps` 返回 `{ok, available, sameUser}`；页面已接线（2026-12-14）：启动时调 `cleanup_service_caps`，`ok && sameUser` 时放开 `requiresAdmin` 行的勾选/默认勾选、隐藏 Not elevated 徽标与警告，选中的分类里只要有一个需要管理员就整单以 `elevated: true` 交给服务执行；服务不可用时保持禁用并提示 Run as administrator，并新增 service_unavailable / service_lost / hello_required / rejected 错误文案。

> 进展（2026-12-14）：服务端已实现 6 条清理消息（`pipe_server.cpp` 的 `dispatch`：CAPS/HELLO/JOB/PROGRESS/DONE/CANCEL）、同用户校验、一次一个作业的清理工作线程（复用 `CleanupPolicy` 的枚举/保护/时间规则，仅 `permanent`）、断连取消；`allowAnyClient_` 为真时 JOB 直接回 `rejected`。未做：`PrettyUtils` 侧客户端、页面接线、回收站模式。

**分层问题（必须先解决）**

现有服务客户端 `editor_app::PrettyTextSrvClient` 在 editor 层，而 webapp 的 handler（`messageroute/DiskCleanup.cpp`）在 `PrettyUtils` 层，拿不到它。需要在 `PrettyUtils/base/io/` 放一个最小客户端（连接 + 可选的 runas 启动 + 两三条消息的编解码），editor 的富客户端保持不动。工作量约 0.5–1 天。

**与本地引擎的关系**

- 未提权的分类走本文 §7.5 的本地引擎；`requiresAdmin` 的分类走服务。同一个 job 里两者可以混用，但同一分类只能由一个执行者处理，避免重复删除与字节重复计数。
- 服务不可用（未运行、用户拒绝 UAC、caps 为 0、profile 不一致）时：该分类在 UI 上标"需要管理员"，点击给出原因，不阻塞普通分类的清理。

**测试要点**

- `allowAnyClient` 为真时，删除消息被拒（返回 `rejected`，不是静默丢弃）。
- 两个不同 profile 的连接被 `HELLO` 拒绝。
- 删除中客户端断开 → 服务侧作业取消、无残留线程、无半删目录继续推进。
- 服务重启后 GUI 重连，旧 `jobId` 不再被接受；页面显示 `service_lost` 并要求重扫。

## 8. 页面设计草案

- 顶部：标题、卷选择、醒目的"扫描"按钮、管理员状态徽标。
- 左上：各卷占用条（复用 `get_disk_usage` 的画法，参考 dashboard 的 `DiskUsageCard`）。
- 主体：分类行，按"系统 / 浏览器 / 开发者 / 用户文件"分组；每行 = 图标 + 名称 + 说明 + 体积 + 勾选框 + 风险标签 +
  可展开的条目预览（`cleanup_list_items` 分页）。
- 底部固定条：已选总量、"立即清理"、默认模式（永久删除 / 回收站，可按行覆写）、时间过滤（1 天 / 7 天 / 全部）。
- 扫描中：逐分类骨架 + 实时字节数（来自 `cleanup_scan_progress`）+ 取消。
- 结果页：永久删除显示"约释放 X"，回收站显示"已移入回收站 Y"；逐分类明细、失败列表（原因 + "打开位置" + 重试）。
- 分析视图：大文件表格 / 目录 treemap 两个子标签。
- 样式沿用现有页面：纯 CSS + `lucide-react`，`prefers-color-scheme` 适配明暗（不要用 dashboard 的 Tailwind/DaisyUI）。

### 8.1 任务状态机

页面只有一个"清理任务"状态（扫描与执行共用同一个槽位），取消只是把任务送到两个终态之一：

| 状态 | 进入条件 | 允许的操作 |
| --- | --- | --- |
| `idle` | 初始、或任务终态后 | 扫描、改勾选、改模式 |
| `scanning` | `cleanup_scan` 已发出 | 取消 |
| `scanDone` | scan resolve，`canceled=false` | 清理、重扫、查看条目 |
| `scanCanceled` | scan resolve，`canceled=true` | 重扫、对已测分类执行清理 |
| `executing` | `cleanup_execute` 已发出 | 取消 |
| `executed` | execute resolve，`canceled=false` | 重扫、重试失败项 |
| `executeCanceled` | execute resolve，`canceled=true` | 重扫、重试失败项 |

`scanCanceled` / `executeCanceled` 是**终态**，不是中间态：进入之后任何迟到的 `cleanupScanProgress` / `cleanupCategoryDone` / `cleanupExecuteProgress` 一律丢弃，判定条件是 `jobId` 匹配 **且** 状态仍处于对应的 `scanning` / `executing`。

### 8.2 取消后逐行恢复

| 该分类在结果中的状态 | 体积列 | 勾选框 | 行内操作 |
| --- | --- | --- | --- |
| 删除前取消（顶层未进入 delete 阶段） | 保留扫描值 | 保留取消前的勾选 | 查看条目、打开位置 |
| `done` | "已删除 X"，剩余 0 | 禁用 | 打开位置 |
| `partial` | "已删除 X / 计划 Y（约）" | 禁用 | 有可重试失败项时显示"重试"，否则仅查看 |
| `skipped`（本次未处理） | 沿用最近一次扫描值 | 恢复为取消前的勾选 | 查看条目 |
| `failed` | 沿用扫描值 + 错误徽标 | 禁用 | 重试 |

注：这里的 `skipped` 指执行结果里的"本轮未处理"，仍持有上一次扫描的体积；与 §6.8 扫描结果里的 `skipped`（未扫描、没有数字）不是同一含义——扫描阶段被取消的分类没有体积，勾选保持禁用。

规则：**只有 `skipped` 行保留可勾选**。`partial` 行的剩余量是推算值（`measuredBytes - deletedBytes`），允许再次勾选会导致体积重复计算，必须重扫后才有准确数字。

### 8.3 汇总条与总字节

- 已选总量 = Σ（勾选行的剩余字节）；`partial` 行不计入、`done` 行计 0，取消 resolve 后立即重算，不保留取消前的总数。
- 顶部数字改为"本次删除 X（其中移入回收站 Y）"，并在取消提示里给出"剩余未处理：N 个分类 / M 项"。
- 回收站模式下的 X 要写成"已移入回收站"，不能写成"已释放"（§7.7）。

### 8.4 交互与控件恢复

- 取消按钮点击后保持可用但置 loading（允许重复点，重复请求返回 `found=false` 直接忽略）；直到 invoke resolve 才切回主按钮。
- resolve 后主按钮由"取消"切回"清理"，只要还有可勾选行就可用；所有行都 `done` / `failed` 时置灰并提示重扫。
- 执行期间禁用的控件（模式切换、时间过滤、行展开、二次确认）全部恢复，但**模式与过滤值保持用户取消前的选择**，不回落到默认值。
- 确认弹窗在任务启动时就已关闭，取消不重建、不回滚它。
- 保留滚动位置与键盘焦点；行内容变化不要触发滚动复位或焦点跳回顶部。
- 只在 resolve 后提示一次（"已取消，剩余未处理"），点取消的瞬间不提示——从点击到真正停下之间可能还有数百毫秒。
- 切到别的标签页再回来不改变任何状态；事件仍按 `jobId` 过滤，不重放。

### 8.5 竞态与边界

- **取消晚于完成**：`cleanup_execute_cancel` 返回 `found=false`，页面不得自行进入 `executeCanceled`；以 invoke 返回的 `CleanupExecuteResult.canceled` 为准（通常是 `false`）。取消请求本身不产生 UI 副作用。
- **重复取消**：第二次之后一律 `found=false`，忽略。
- **measure 阶段取消**：删除从未开始，`freedBytes=0`、所有分类 `state='skipped'`，页面等价回到 `scanDone`，勾选与模式完整保留。
- **取消后仍有迟到事件**：按 §8.1 的双条件丢弃；但 `cleanupCategoryDone` 带来的 `partial` 是真值，要落地——它与后续重扫不冲突，因为重扫换了新的 `scanId`。
- **invoke 长时间不 resolve**（native 卡在 shell 里）：不要伪造完成；进度停更 60s 后显示"仍在处理…"，只允许再次取消或关闭页面，**不放开"清理"按钮**。
- **返回 `busy`**：说明槽位还没释放（另一个任务未收尾），页面保持 `executing` / loading，不切回可操作态。

### 8.6 取消后立即重扫

- 允许且推荐；`scanId` 自增，旧事件因 `scanId` 不匹配被丢弃（§6.4）。
- 重扫会重建行体积与勾选状态：按新的 `available` / `defaultSelected` 重算，**不沿用取消前的勾选**，避免把"已经删空的分类"继续勾着。
- 重扫期间"清理"按钮禁用；若重扫再次被取消，页面回到 `scanCanceled`，此时不可执行清理。

## 9. 取消与恢复的测试用例

### 9.1 可测性前提

- native 侧把要测的逻辑从 handler 里抽出来，落在无窗口依赖的小模块（建议 `messageroute/cleanup/`）：`MapHresult`、`PathPolicy`（规范化 / 授权根 / 禁止根）、`AgeFilter`（含 `protectRecentMinutes`）、`BatchPlanner`（512 条分批）、`ProgressThrottle`、`CategoryAggregator`、`JobSlot`（每实例单任务）。handler 只做参数搬运与线程调度。
- 页面侧把状态机与汇总计算抽成不依赖 React 的 `cleanupSession.ts`（纯 reducer + 选择器），组件只负责渲染，这样 §8 的规则可以单测。
- `projects/gtest_cases/test.cpp:6` 的主函数用 `COINIT_MULTITHREADED` 初始化；任何真正触碰 `IFileOperation` 的测试必须**自建 STA 线程**（与生产一致），否则要么 `RPC_E_CHANGED_MODE`，要么测到的是另一套语义。
- 新测试文件要加进 `projects/gtest_cases/gtest_cases.vcxproj` 的 `<ClCompile>`（与 `test_explorer.cpp` 同处）才会被编译。

### 9.2 native 单元测试

| 用例 | 被测单元 | 输入 | 期望 |
| --- | --- | --- | --- |
| NAT-01 | `MapHresult` | `0x80070020` / `0x80070002` / `0x80070005` / 未知码 | `in_use`（可重试）、`gone`（不计失败）、`access_denied`、`io_error` |
| NAT-02 | `PathPolicy` | 目标等于根、根下子目录、含 `..` 的穿越路径、大小写不同的同一路径、带 `\\?\` 前缀 | 依次：拒绝、允许、拒绝、允许、允许（先归一化再比较） |
| NAT-03 | `PathPolicy` 禁止根 | `%WINDIR%\System32\x.dll`、`%WINDIR%\Temp\a.tmp`（分类为 `system.temp.windows`） | 拒绝、允许；证明 denylist 放行分类显式授权的子目录 |
| NAT-04 | `AgeFilter` | mtime 恰好等于 `now - minAgeHours`、早 1 秒、晚 1 秒（注入假时钟） | 命中、命中、不命中（边界含等号，语义在文档里写死） |
| NAT-05 | `AgeFilter` + `protectRecentMinutes` | 文件 mtime 为 5 分钟前、30 分钟前（保护值 15） | 前者 `recent` 且 `retryable=true`，后者正常命中 |
| NAT-06 | `BatchPlanner` | 1000 条；第 1 批结束后置取消 | 两批 512 + 488；取消后排 0 批，剩余项不进入下一批 |
| NAT-07 | `CategoryAggregator` | `OnDeleted × 3`、`OnGone × 1`、`OnFailed × 1`、失败超过 200 条 | 字节与条目数正确；`gone` 不进 `failures`；`failuresTruncated=true` |
| NAT-08 | `ProgressThrottle` | 连续 5 次回调，间隔 0/100/199/200/201ms；以及每 256 条触发 | 只在 ≥200ms 与 256 条边界发出；批次结束强制发一次 |
| NAT-09 | 结果聚合 | `canceled=true` + `done/partial/skipped` 组合 | `state` 正确、`freedBytes` 与 `recycledBytes` 分离、`canceled=true` |
| NAT-10 | 请求校验 | 空 `items`、未知分类 id、对 `system.recycle_bin` 调 `cleanup_execute` | `no_items` / `invalid_category` / 拒绝 |
| NAT-11 | `JobSlot` | 扫描中启动 execute、execute 中启动 scan、cancel resolve 后再启动 | `busy`、`busy`、成功（证明槽位在 resolve 后才释放） |
| NAT-12 | 入参白名单 | 请求里夹带未定义的 `path` / `paths` 字段 | 被忽略，删除集合只由分类决定 |

### 9.3 native 集成测试（临时目录夹具）

| 用例 | 步骤 | 期望 |
| --- | --- | --- |
| INT-01 | `measure` 阶段置取消再执行 | 无文件被删、`freedBytes=0`、所有分类 `state='skipped'` |
| INT-02 | 600 个文件，第 1 批（512）结束置取消 | 第一批删除、第二批保留；结果 `partial`、`canceled=true` |
| INT-03 | 一个文件用 `CreateFile` 独占打开（无共享位） | 该条 `in_use`、其余全部删除成功（单项失败不中断） |
| INT-04 | 目录 + 3 个文件 | 4 次 `PostDeleteItem`；字节数等于 3 个文件之和（目录计 0） |
| INT-05 | INT-03 后关闭句柄，调 `cleanup_retry_failed` | 仅重试失败项并成功；已删除文件不再出现（用目录快照比对） |
| INT-06 | 回收站模式删除 3 个文件 | `freedBytes=0`、`recycledBytes>0`；`cleanup_recycle_info` 增加；清空后可用空间上升 |
| INT-07 | 非固定卷（无 U 盘时用 `GetDriveTypeW` 包装的桩） | 回收站模式返回 `recycle_unsupported`，永久模式仍可用 |
| INT-08 | 旧文件 + 刚写入的文件，`minAgeHours=0`、保护 15 分钟 | 旧文件删除、新文件记 `recent` 跳过 |
| INT-09 | 删除中销毁 webview 实例 | 任务在批边界收尾、回包被丢弃、无崩溃、COM 对象全部释放 |
| INT-10 | 服务以 `--allow-any-client` 启动后发送删除消息 | 被显式拒绝（返回 `rejected`），不开始任何删除 |
| INT-11 | 两个不同 profile 的客户端连接 | 第二次 `HELLO` 被拒；作业不启动 |

### 9.4 页面状态机单测（需引入 vitest）

webapp 目前没有 JS 测试框架。建议加 `vitest`（Vite 原生，零额外配置）+ `@testing-library/react`，先只覆盖 reducer 与三四个组件行为。

| 用例 | 输入 | 期望 |
| --- | --- | --- |
| UI-01 | 进入 `executeCanceled` 后投递旧 `jobId` 的 progress | 状态与数字都不变（终态门禁） |
| UI-02 | `categoryDone(partial)` 在 resolve 前 / 后到达 | 前：落地并标记为取消任务；后：丢弃 |
| UI-03 | `cancel` 返回 `found=false`，随后 result `canceled=false` | 不进入 `executeCanceled`，最终 `executed` |
| UI-04 | 勾选 `done` / `partial` / `skipped` 三行 | 已选总量只计 `skipped` 行剩余量 |
| UI-05 | 行状态为 `done` / `partial` / `failed` / `skipped` | 前三个勾选框禁用，`skipped` 保留；重扫后按 `defaultSelected` 重置 |
| UI-06 | 任务 `executing`、全部 `done` | 主按钮分别为"取消"、置灰"清理" |
| UI-07 | `measure` 阶段取消 | 体积列保留扫描值、勾选保留、总计为 0 释放 |
| UI-08 | 60s 无进度事件 | 显示"仍在处理…"，"清理"仍禁用 |
| UI-09 | native 返回 `busy` | 保持 `executing`，不回到可操作态 |

### 9.5 端到端手工矩阵

| 用例 | 前置 / 操作 | 期望（对应条款） |
| --- | --- | --- |
| ST-01 | 扫描一个大目录时点取消 | 已完成分类保留数字，未测分类显示"未扫描"且勾选禁用（§6.7、§6.8） |
| ST-02 | 清理进行中点取消 | 提示一次"已取消，剩余未处理"；行按 `done/partial/skipped` 分别呈现（§8.2） |
| ST-03 | 清理完成后立刻点取消 | 不出现取消提示，状态为 `executed`（§8.5） |
| ST-04 | 连点取消 3 次 | 只有第一次生效，不产生重复请求或重复提示（§8.4） |
| ST-05 | 取消后立即重扫 | 勾选按新扫描重置，旧数字不残留（§8.6） |
| ST-06 | 取消后点"重试" | 只重试失败项，已删的不再出现（§7.8） |
| ST-07 | 回收站模式取消 | 头部写"已移入回收站 Y"，不写"已释放"（§7.7、§8.3） |
| ST-08 | 删除中切到别的标签页再回来 | 状态与进度连续，无重放事件（§8.4） |
| ST-09 | 删除中关闭整个应用窗口 | 无崩溃、无残留临时文件；下次启动可正常扫描 |
| ST-10 | 未提权清理系统缓存分类 | 失败项以 `access_denied` 汇总，其余正常，取消行为一致 |
| ST-11 | 服务未运行 / 用户拒绝 UAC，点"以管理员清理" | 该分类标"需要管理员"并给出原因，普通分类清理不受影响（§7.11） |
| ST-12 | 服务以另一个管理员账号提权（profile 不一致） | `HELLO` 被拒，提权入口置灰并说明原因 |
| ST-13 | 删除中服务崩溃或重启 | 该分类 `failed`/`service_lost`，页面提示重扫，不伪造完成 |

### 9.6 门禁

- 单测不得依赖真实 `%TEMP%` 内容：统一用临时目录夹具，用例结束删除。
- 时间相关用例注入假时钟，不用 `Sleep`；只有 INT-08 的"最近文件保护"允许真实短等待。
- 涉及 `IFileOperation` 的用例一律在自建 STA 线程里跑，避免受 gtest 主线程的 MTA 影响。
- UI 单测接入 CI 之前，取消恢复以 §9.5 手工矩阵为准，PR 描述里附执行记录。

## 10. 已知坑

1. **回收站不释放空间**。删进回收站占用的还是同一块盘，缓存/临时类默认永久删除 + 二次确认；用户文件默认回收站。
2. 被占用的文件会共享冲突，属正常现象，逐条记为"in use, skipped"，不要弹错误链。
3. 遍历必须跳过 reparse point / junction（如 `C:\Users\All Users` 会绕回自身），并用 `\\?\` 前缀处理长路径。
4. 扫描要可取消、有限并发（顺序遍历 + 少量 I/O 并行），否则机械盘会被拖死。
5. 浏览器运行时删缓存会部分失败或立即重建，UI 要提示"关闭浏览器后更彻底"。
6. 不默认提权。用"需管理员"徽标，危险操作留在显式动作里；提权走常驻的 `PrettyTextSrv`（§7.11）。**在 `--allow-any-client` 模式下绝不允许删除**——那等于给任何本地进程一个提权删除接口。
7. 删除路径必须做白名单与规范化校验，防止误删与路径穿越。
8. 大目录统计禁止在 UI 线程做，也不要在 JS 侧递归调用 `dir_list`。

## 11. 推进顺序

1. Phase 1：驱动器总览 + 分类扫描（只读、只报告），验证遍历性能与权限表现；配套用例见 §9.2 的 NAT-02/NAT-04 与 §9.5 的 ST-01。
2. Phase 2：永久删除 + 回收站删除 + 进度/取消/失败报告，MVP 闭环；配套用例见 §9.2 的 NAT-06~NAT-09、§9.3 的 INT-01~INT-05、§9.5 的 ST-02~ST-04。
3. Phase 2.5：提权删除（复用 `PrettyTextSrv`）。开工门槛是 §7.11 的 P1–P4 全部落地；配套用例见 §9.3 的 INT-10/INT-11、§9.5 的 ST-11~ST-13。
4. Phase 3：大文件与目录体积分析（此处决定用遍历还是复用 USN 索引）。
5. Phase 4：重复文件、已安装程序、阈值提醒。
