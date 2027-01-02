# Explorer / prettytext_srv 代码导读（当前实现）

> 本文描述当前工作区的实现，不是历史方案。
> 服务端工程：`projects/PrettyTextSrv/PrettyTextSrv.vcxproj`，产物：`prettytext_srv.exe`。
> 命名空间：`pti`；索引格式：EVCM1；GUI/服务协议：`kProtoVer = 8`。

---

## 1. 一句话架构

```
                 ┌────────────────────── PrettyText.exe（GUI，单实例）──────────────────────┐
                 │                                                                         │
  UAC 提权启动    │  PrettyTextSrvClient ──▶ LocalIndexProvider ──▶ ExplorerModel ◀─ 两个视图 │
 ────────────────┼─▶（请求/响应 + 变更流）    （进程内映射/查询）      （UI 线程状态机）   App/SideBar│
                 │                                                                         │
                 └───────────┬───────────────────────────▲─────────────────────────────────┘
                             │ 命名管道                   │ 只读映射
                             │ SUBSCRIBE / 状态广播…      │ prettytext_srv.<serial>.db
                             ▼                            │
        ┌──────────────────────── prettytext_srv.exe（提权、常驻、单客户端）────────────────────────┐
        │  PipeServer ── MFT 扫描/加载 ── USN journal ── mmf::Applier ── 每卷一个 generation 文件   │
        └──────────────────────────────────────────────────────────────────────────────────────────┘
```

**核心分工**

| 谁 | 负责 | 不负责 |
|---|---|---|
| `prettytext_srv.exe` | 读 MFT、加载/构建 EVCM1 文件、维护 USN 日志、把变更推给 GUI | 不响应搜索查询 |
| GUI `LocalIndexProvider` | 映射 `prettytext_srv.<serial>.db`，在进程内查询/排序/取行 | 不做特权 IO |
| `PrettyTextSrvClient` | 启动/连接服务、消息通道（接收 `MSG_INDEX_STATE_ACK` 广播） | 不实现查询 |
| `PrettyTextSrvChangeStream` | 数据通道：`SUBSCRIBE`，之后接收 `MSG_USN_BATCH` / `MSG_MAINTENANCE` | 不查询 |
| `ExplorerModel` | UI 线程状态机：搜索、排序、浏览/结果模式、收藏夹、reveal | 不进 worker 碰 UI 对象 |

结果列表**没有 IPC 取行**：查询和 `RowAt()` 都在 GUI 进程内完成。

---

## 2. 代码地图

### 2.1 服务端（`projects/PrettyTextSrv/src/`）

| 文件 | 职责 |
|---|---|
| `main.cpp` / `svc_main.cpp` | 入口；`svc_main` 是无窗口启动、日志重定向和 terminate 处理 |
| `service.cpp/.h` | 服务生命周期、卷枚举、generation 加载/构建、writer 端（应用批次 + checkpoint）、推送 |
| `ipc/pipe_server.cpp/.h` | 命名管道、DACL、镜像路径校验、单客户端限制、广播/发布 |
| `ipc/protocol.h` | **线协议唯一定义处**（消息号、帧、编解码） |
| `mft.cpp/.h` | 读取 NTFS MFT |
| `usn.cpp/.h` | 查询/读取 USN journal（内核结构、解析、replay 用的同步读） |
| `usn_reader.cpp/.h` | 单线程多卷重叠读 journal（`WaitForMultipleObjects`）+ 有界变更队列 |
| `mmf/mmf_format.h` | EVCM1 Header/Record 布局、magic/version/layoutHash |
| `mmf/mmf_store.cpp/.h` | generation 文件创建/打开/追加/发布/flush |
| `mmf/mmf_apply.cpp/.h` | `frn -> RecId`，把 create/rename/delete/write 应用到 Store |
| `mmf/mmf_build.cpp/.h` | 从 MFT 扫描直接构建一代文件 |
| `mmf/mmf_client_index.cpp/.h` | GUI 只读映射 + ordered index |
| `tests/` | `PrettyTextSrvEnableTests=true` 时编译的回归/基准 |

### 2.2 GUI（`projects/editor/EditorApp/editor/app/explorer/`）

| 文件 | 职责 |
|---|---|
| `PrettyTextSrvClient.h/.cpp` | 管道/UAC 启动/消息通道（IOCP 收广播）/数据通道（变更流） |
| `PrettyTextSrvProtocol.h` | 客户端协议 shim，只 re-export 服务端 `protocol.h` |
| `FileSource.h/.cpp` | `PrettyTextSrvProvider`、本地目录枚举 |
| `LocalIndex.h/.cpp` | 映射索引、查询、排序、结果缓存、增量应用 |
| `ExplorerModel.h/.cpp` | 单例状态中心：搜索调度、树/列表数据、服务生命周期、变更流 |
| `ExplorerApp.h/.cpp` | 主体视图：搜索框、ListView（浏览/结果双模式） |
| `ExplorerSideBarApp.h/.cpp` | 侧边栏 TreeView 与本地过滤框 |
| `FileIconCache.h/.cpp` | Shell 图标缓存（工作线程栅格化；只发布变更计数，UI 侧在 `OnIdle` 里轮询重绘，绝不回调视图） |
| `ShellContextMenu.h/.cpp` | 系统右键菜单 |
| `SearchHighlight.h` | 搜索词高亮 |

---

## 3. 服务端

### 3.1 启动与卷

```
prettytext_srv.exe "%APPDATA%\prettytext\file_index"
```

- 位置参数只有一个：数据库目录（可省略，见 3.6）；目录不存在时自动创建。
- 可选开关：`--allow-any-client`（调试放开连接）、`--console` / `--log-changes`（诊断日志，见 3.6）。
  GUI 拉起服务时固定带 `--allow-any-client`（见 3.5）。
- 索引**所有 NTFS 固定/可移动卷**，每卷一个 generation 文件。
- 启动顺序：
  1. 先起 `PipeServer`（GUI 可以在建库期间连接，接受连接时会立刻推一条 `MSG_INDEX_STATE_ACK`，`ready=false` 即 `State_Indexing`）；
  2. worker 逐卷加载已有 generation，缺失/损坏时从 MFT 重建；
  3. 所有卷构建完成后一起 publish（`<path>.building` → `<path>` 一次 rename），再 attach；
  4. 进入 `ready`，fan-out `MSG_INDEX_READY`。
- **发布（rename）与 GUI 映射互斥**：`publishGeneration()` 是 `MoveFileExW(.building → .db,
  MOVEFILE_REPLACE_EXISTING)`，Windows 不允许替换**任何进程映射中**的文件
  （`ERROR_ACCESS_DENIED` / Win32 5）。因此：
  - 服务在 `MSG_INDEX_STATE_ACK`（payload `[u64 generation][u32 ready]`）里报告
    `ready` = “至少一个卷可服务，且**没有任何卷在等待替换自己的 generation 文件**”
    （`refreshState()` 根据每卷的 `pendingReplace` 计算）；
  - GUI 只在 `ready` 时才 map（`ExplorerModel::EnsureIndexLoaded` 的闸门）；服务说 not ready
    或连不上时，GUI 立刻 `Unload()` 映射并短暂（3 s）断开两条连接 —— 服务的重建路径用
    “没有任何 client 连接”作为“没人映射”的判据；
  - 启动时发布失败的卷会被标记 `failedBatch` 交给 `rebuildFailedVolume()`（带
    `MSG_MAINTENANCE` 握手）立即重试，而不是让该卷永久不 ready；设备已拔掉的卷会清掉
    `pendingReplace`，不阻塞其它卷。

### 3.2 持久化文件

数据库目录（默认）：

```
%APPDATA%\prettytext\file_index\
  prettytext_srv.<serial>.db     ← 每卷一代（EVCM1）
  prettytext_srv.<serial>.usn    ← 该卷已应用到哪条 USN
  prettytext_srv.stop            ← 优雅停止标记
  prettytext_srv.log             ← 服务日志
```

`PRETTYTEXT_MMF_DB` 可覆盖数据库位置（取该文件路径的目录部分，GUI 与服务端一致）。

### 3.3 USN 增量

`usn::kIndexReasons` 是读 journal 时交给内核的 reason mask（`REASON_FILE_CREATE`、
`REASON_FILE_DELETE`、`REASON_RENAME_OLD_NAME`、`REASON_RENAME_NEW_NAME`、`REASON_HARD_LINK`、
写入类、`REASON_CLOSE`）：不匹配的记录由内核直接跳过，繁忙卷的噪音不进入缓冲区。

**这一层是“journal 优先”的**：`applyBatch()` 逐条应用记录，`name` / `parentFrn` /
`attributes` 以及“这个目录项还在不在”全部来自 USN 记录；**MFT 只用来补 `size`/`mtime`**
（USN 不带），读不到就先留空，不再用 MFT 的存在性去决定增/删行。原因是裸卷读到的 `$MFT`
可能滞后于已提交的 journal 记录（新建/改名后几秒内仍可能是旧记录或 in-use=0）。

每批变更：

1. `mmf::Applier` 按记录类型应用：
   - `create` / `hard-link` → `addLink`（同名同父已存在则只补元数据，幂等）；
   - `rename-new` → 与本批的 `rename-old` 配对，用 `renameLink` 版本化**那一条**目录项
     （硬链接文件不会误动其它链接）；没有配对时单链接文件退化为“版本化当前行”；
   - `delete` → 删除记录点名的那条链接（名字精确匹配；单链接文件名字对不上时视为整文件删除）；
   - `basic-info` / 写入 / `close` → 用 USN 的 attrs + MFT 的 size/mtime 就地更新；
   - `rename-old` → 只用于配对，不单独建行；
2. `Store` 追加记录/名字，删除写 tombstone，重命名走 `nextVersion` 链；
3. `publishBatch` 递增 `updateVersion`；
4. 广播 `MSG_USN_BATCH`（带每条 change 的新/旧 RecId）；**只发给已订阅的连接**：`subscribed`
   是每连接标志，只由 `MSG_SUBSCRIBE` 置位（`pipe_server.cpp` 的 `dispatch`），GUI 的
   请求/响应连接永远不订阅，只有变更流连接会订阅；订阅前发布的批次不会补发，客户端靠
   自身映射的 generation 和 `MSG_SUBSCRIBE_ACK` 的 resync mask 对齐；
5. 持久化 `.usn` 位置：先写 `dirty`，应用并 flush 之后再提交新位置（见 §3.4）。

启动时如果 `.usn` 在新 journal 窗口内，会 replay 掉线期间的变更；窗口丢失或没有 mark 时重新扫描该卷。

### 3.4 读取与写入：单 Reader 线程 + 有界队列 + 单 Writer 线程

这一层按 `usn_design.md` 实现，两个线程职责分开：

| 线程 | 职责 |
|---|---|
| Reader（`usn::Reader`） | 独占每个卷的卷句柄、一个 `OVERLAPPED`、一个 event、1 MiB 读缓冲；用 `WaitForMultipleObjects` 等待“控制 event + 队列空间 event + 每个卷的完成 event” |
| Writer（`service.cpp` 的 worker 线程） | 从 `usn::ChangeQueue` 取批次，按 USN 记录应用（MFT 只补 size/mtime）、写 generation、flush，然后提交 `.usn`（checkpoint）；卷重建（需要请客户端释放 generation）也在这里做 |

关键约束（也是实现时最容易写错的地方）：

1. **每个卷同一时刻只有一个未完成的 `FSCTL_READ_USN_JOURNAL`**，请求、`OVERLAPPED`、event、缓冲
   按卷固定复用；只有 `CancelIoEx` + `GetOverlappedResult` 回收之后才释放（实在取消不掉就故意泄漏，
   不释放内核可能还在写的内存）。
2. **同步完成的请求立即在 Reader 线程处理**，绝不等一个不会再 signal 的 event。
3. **一次唤醒可能同时有多个 event 被 signal**，`WaitForMultipleObjects` 只返回索引最小的那个，
   所以唤醒后扫全部 pending event，不按数组顺序饿死其他卷。
4. **Reader 游标和已提交 checkpoint 分开**：Reader 的 `readUsn` 在本批进入队列后才推进；
   Writer 应用 + flush 成功后才提交 `.usn`。`.usn` 先写 `dirty`，应用失败/中途退出就丢掉它，
   下次启动重新扫描该卷。
5. **队列有界**（默认 128 批 / 32 MiB）：队列满就暂停提交新请求（背压），**不丢变更**。

完成事件的语义：请求用 `BytesToWaitFor = 1` + `Timeout = 5 s` 提交——journal 出现**任何**记录内核
立即完成请求（所以一条小改动也是立即返回），否则最多 5 s 后返回只带 continuation USN 的空响应，
因此挂起请求不可能永远不完成。空闲卷因此是每 5 s 一次空完成，不是 250 ms 一次的取消/重提。

| 情况 | 行为 |
|---|---|
| 有 USN 记录 | 内核**立即** signal 完成 event → 解析 → 入队 → Writer 应用（延迟 ≈ 0，与客户端前台/后台无关） |
| 空闲（5 s 超时） | 空完成，推进/保持游标，立即重新挂起 |
| 服务停止 / 卷需要重建 | `CancelIoEx` + `GetOverlappedResult` 回收后再关句柄，不把仍在等待数组里的句柄关掉 |
| journal 身份变化 / 窗口丢失 / 记录格式异常 | Reader 上报 `Stalled`，Writer 删掉 `.usn` 并按 30 s 退避重建该卷 |
| 卷打不开、读失败（拔盘等） | Reader 上报 `Failed` 并释放该卷，Writer 定期重试（重建前先探测卷是否可读） |

所以旧的 `tailJournals()` 轮询（`kJournalWaitMs` / `kPollNoJournalMs` 和“每轮取消一次挂起请求”）**已经删掉**：

启动和卷重建时的 replay 仍用 `usn::readJournal()`（非阻塞同步读）在一段有界区间内追平，
因为那一步发生在该卷加入 Reader **之前**，不会出现两个线程同时读同一个卷。

`queryJournal()` 在 Reader 打开卷时调用（自带 OVERLAPPED + 等待完成），
把持久化的 journalId / usn 和实际 journal 对一遍，不一致就报 `Stalled`，不会默默跳到别的游标。

Windows 的用户态 USN 接口**没有回调/事件注册**（`ReadDirectoryChangesW` 只能监视单个目录句柄），
所以这是最接近“注册回调”的写法：

| 需要的语义 | 可用手段 |
|---|---|
| 卷级变更通知 | 重叠 `FSCTL_READ_USN_JOURNAL` + `BytesToWaitFor` + `WaitForMultipleObjects`（本项目） |
| 目录级通知 | `ReadDirectoryChangesW`（只对一个句柄，不适合全卷索引） |
| 内存热更新 | 已经是：`Applier`（frn→RecId 平表 + `extras_`）`Store::appendRecord/linkVersion/tombstone`，GUI 通过 `MSG_USN_BATCH` 增量 patch |

### 3.5 管道与安全

- 管道名：`\\.\pipe\PrettyTextSrv.<current user SID>[.<instance suffix>]`。
- 单例互斥体：`Local\PrettyTextSrv.<current user SID>[.<instance suffix>]`。
- **两个构建并行运行（side-by-side）**：`ipc::instanceSuffix()` 由**可执行文件所在目录**算出
  （FNV-1a 取 `%LOCALAPPDATA%\PrettyText` 之外目录的哈希，形如 `.px1a2b3c4d`；安装版该目录保持空后缀），
  管道名、单例互斥体、默认数据库目录（`%APPDATA%\prettytext\file_index<suffix>`）都用它，
  所以安装版和编译版互不影响，也不会共用同一套 generation 文件（两个 writer 会写坏）。
  `PRETTYTEXT_MMF_DB` 仍然直接指定目录（不加后缀）。python 工具用 `--pipe`
  指向编译实例（服务启动日志里有 `pipe=\\.\pipe\...` 的完整名字）。
- DACL：当前用户 + LocalSystem，带 `S:(ML;;NW;;;ME)` 以便 Medium IL GUI 连接。
- **没有 HELLO 握手**：身份完全由下面的 OS 级镜像路径检查决定。
- **默认只允许一个客户端进程**：
  - PID 通过 `GetNamedPipeClientProcessId` 从 OS 取得；
  - 镜像路径通过 `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` + `QueryFullProcessImageNameW` 取得；
  - 默认只接受 `<prettytext_srv 目录>\PrettyText.exe`；
  - 同一 PID 的多条连接（消息通道 + 数据通道）都允许；
  - 不同 PID 一律关闭连接并记录日志。
- **GUI 拉起服务时带 `--allow-any-client`**（`PrettyTextSrvClient::StartService`），
  所以通常运行中的服务就是“放开连接”模式：不做镜像路径检查，也不限制客户端进程数；
  只有手工/脚本启动而不带该开关时才回到上面的严格模式。
- 被拒绝的连接直接关闭，不发送错误帧，避免阻塞 accept 循环。

### 3.6 调试：独立启动、放开连接与终端日志

- `prettytext_srv.exe --allow-any-client`（等价于环境变量 `PRETTYTEXT_SRV_ALLOW_ANY_CLIENT=1`）：
  关掉镜像路径检查和“单客户端进程”限制，任意进程（可多个）都能连上；
  DACL 不变，所以客户端仍需是同一用户。启动日志会打印
  `[svc] DEBUG: any client may connect ...` 和每个被接受的 `[serve] client pid ... accepted`。
  **GUI 自动拉起服务时总是带这个开关**，所以只有手工启动的服务需要显式指定。
- `--console`：日志同时输出到**终端**和日志文件，并打开逐条变更日志（`--log-changes` 的超集）：

  ```
  [svc] --console: log mirrored to the terminal
  [svc] C: create file "aaa.txt"  path=D:\work\out\aaa.txt  size=1234 mtime=2024-05-01 12:00:00.123 usn=51234 reason=0x100
  [svc] C: update file "aaa.txt"  path=D:\work\out\aaa.txt  size=4096 mtime=2024-05-01 12:00:05.900 usn=51240 reason=0x1
  [svc] C: rename dir  "aaa-dir" -> "aaa-dir2"  path=D:\work\out\aaa-dir2  size=0 mtime=2024-05-01 12:00:07.010 usn=51241 reason=0x2000
  [svc] C: delete file "aaa.txt"  path=D:\work\out\aaa.txt  size=4096 mtime=2024-05-01 12:00:09.500 usn=51250 reason=0x200
  [svc] C 12 batch(es), 640 event(s): appended=1 versioned=0 tombstoned=1 updated=2 ignored=0 skipped_link=0 unreadable=0 unresolved=0 -> upd=50 change_log=1/6
  ```

  每行：卷标、动作（`create` / `update`（含元数据原地更新）/ `rename` / `delete`）、
  类型（`file` / `dir`）、名字（重命名时是 `"旧" -> "新"`）、完整路径、记录里的大小与
  本地时间 mtime、产生它的 USN 记录的 `usn` 和 `reason`。目录的 `size` 是 0，类型看 `dir`/`file`。

  > **测试用过滤器**：`service.cpp` 里的 `kNameFilter = "aaa"` 让逐条日志只输出名字（或重命名的
  > 旧名/新名）包含 `aaa` 的条目，方便做小范围验证；设环境变量
  > `PRETTYTEXT_SRV_LOG_ALL_CHANGES=1` 可在运行时不重建地关掉这个过滤器（启动日志会打印
  > `, name filter off`），删掉 `kNameFilter` 常量和 `logBatchChanges()` 里的 `nameMatches()`
  > 判断则彻底恢复全量输出。

  > **“我的文件没打印”怎么查**：先看批次摘要里的数字——`appended`（新建行数）、
  > `skipped_link`/`ignored`（被跳过的原因）、`change_log=打印/事件`（过滤器拦下了多少）。
  > 启动 replay / 全量重建期间，**已存在的文件**只会进索引，不会产生变更行。

  每批最多打印 200 行匹配项（`kMaxChangeLines`），其余折叠成
  `[svc] C: ... N more change(s) in this batch not shown`，启动 replay 的积压不会刷爆终端。
- 批次摘要是**聚合 + 节流**的（`kBatchSummaryMs = 30 s`）：计数一直累加，满 30 s 才打一行；
  出现新异常（`ignored` / `skipped_link` / `unreadable` / `unresolved` 从 0 变非 0）时立刻打一行，
  之后的重复异常也回到 30 s 心跳；卷关闭时会把剩余计数补打一行。所以忙碌的卷不会满屏，
  而且被节流的批次里的计数不会丢。
- `--log-changes`：只打开逐条变更日志（只进日志文件，不建终端）。
- 终端实现的几个关键点（`src/svc_main.cpp`）：进程是 GUI 子系统、本来没有控制台，所以
  `--console` 先 `AttachConsole(ATTACH_PARENT_PROCESS)`（从 cmd/PowerShell 启动时复用其控制台，
  已附加时返回 `ERROR_ACCESS_DENIED` 也算成功），失败再 `AllocConsole()`（双击/GUI 启动时新建窗口）；
  然后 `SetConsoleOutputCP(CP_UTF8)`，并按**建控制台之前**的状态决定是否把 stdout/stderr 重绑到
  `CONOUT$`（CRT 在启动早期就把 stdout/stderr 绑到了句柄表，"现在句柄有效"不代表流有效，
  必须先采样；已经指向重定向/管道的不动，`--console > out.txt` 仍可重定向）。退出时恢复原控制台代码页。
  日志的字节仍由原来的 sink 写文件、由 stdio 写终端，所以一行不会重复也不会丢。
- 注意：GUI 子系统进程被 cmd 启动时 cmd 不等它，终端里会和提示符交错，用
  `start /wait prettytext_srv.exe --console` 更整齐；关掉新建的控制台窗口会直接杀掉服务，
  优雅退出仍然用 `prettytext_srv.stop`；GUI 的 Help → Exit Index Service 则直接发一条 IPC 消息
  `MSG_SHUTDOWN`（见 4.1），服务走同一条优雅退出路径。
- 不带参数启动时 db 目录默认与 GUI 一致（`%APPDATA%\prettytext\file_index`，或
  `PRETTYTEXT_MMF_DB` 的目录部分），因此可以先以管理员身份单独启动服务，GUI 后启动也能连上：
  GUI 只认管道名，身份由服务端用镜像路径校验。
- 服务进程用的 APPDATA 是启动它的账号的，所以要以 GUI 所在的同一个用户身份提权。

### 3.7 自动重建与维护窗口（MSG_MAINTENANCE）

一个卷的 USN 批次无法应用时（对账失败、journal 窗口丢失等）会进入 `failedBatch`，
由 `rebuildFailedVolume()` 重建 generation。Reader 报上来 `Stalled` / `Failed` 时它已经放开了该卷；
如果是 Writer 自己应用失败，会先 `detachVolume()` 请求 Reader 关掉该卷（等它的 `Detached` 事件），
重建并 replay 完成后再 `attachReader()` 把卷交还给 Reader。generation 文件只有在没人映射时才能被替换，
而服务端能观察到的“没人映射”信号就是“**没有数据订阅连接**”（消息连接不订阅，所以可以常开）：

1. 服务 `beginMaintenance()`：从此拒绝新连接（accept 后直接关闭）；
2. 向现有客户端广播 `MSG_MAINTENANCE`（payload `[u32 seconds]` = 建议的重建窗口）；
3. GUI 收到后只做 `ReleaseIndex()`：**先 `Unload()` 解除映射，再停变更流**（顺序很重要：
   服务端可能在订阅消失后立刻去 rename），**消息连接保持不断**；
4. 服务最多等 15 s 直到 `hasSubscribedClient()` 为假；超时就 `dropSubscribedClients()`
   踢掉订阅连接继续重建（不让一个卡死的 GUI 拖死索引）；然后重建、发布，`endMaintenance()`
   后广播 `MSG_INDEX_STATE_ACK(ready=true)` 与 `MSG_INDEX_READY`；
5. GUI 在**消息连接**上收到 `MSG_INDEX_READY`（事件驱动，`SrvIocpMessageChannel::SetEventHandler`）
   → `EnsureIndexLoaded()` 重新映射，成功后再 `StartChangeStream()` 重新订阅。
   5 s 的 `PollServiceStatus` 仍然作为兜底（
   `!IndexReady() && _indexRequested → EnsureIndexLoaded()`）。

`_maintenanceEpoch`（GUI）保证并行构建中的映射会被丢弃，不会阻止文件替换；
`PrettyTextSrvClient::suspended()` 只用来在该窗口内抑制**新**连接，不再关掉现有消息连接。

---

## 4. GUI

### 4.1 PrettyTextSrvClient

- `EnsureConnected(timeoutMs)`：
  - 先尝试连接已有服务；
  - 没有服务且允许启动时，`ShellExecuteEx(runas)` 启动同目录的 `prettytext_srv.exe`，命令行是
    `"<db dir>" --console`（服务因此新建一个控制台窗口，日志与逐条文件改动同时写到那里和
    `prettytext_srv.log`；该窗口属于提权后的服务进程，**关掉窗口等于杀掉索引服务**）；
  - 一次进程生命周期内只尝试启动一次（避免重复 UAC）。
- **映射闸门**：`ServiceReady()` 是服务最近一次广播的 `ready`（`MSG_INDEX_STATE_ACK` 的第二个字段），
  `Close()` 时清零。`EnsureIndexLoaded()` 只在它为真时 map；`PollServiceStatus()` 每 5 s 探一次，
  发现 not ready（服务在建库/换 generation）就 `ReleaseIndex()`：**先 `Unload()` 映射、再停变更流**
  （服务端用"没有数据订阅连接"作为"没人 map 着 generation"的判据，顺序必须如此）。
  这就是“GUI 不提前打开 map 文件，等终端说 ready 才打开”。
- **维护窗口（MSG_MAINTENANCE）**：服务要重建某个卷，只能先把 generation 文件 rename 掉，所以它广播
  `MSG_MAINTENANCE` 并等待 `hasSubscribedClient()` 变假（15 s 超时后踢掉订阅连接）。
  GUI 收到后只做 `ReleaseIndex()`（unmap + 停数据流），**消息连接保持不断**，
  之后靠 `MSG_INDEX_READY`（在消息连接上收到，事件驱动）触发 `EnsureIndexLoaded()` 重新映射，
  5 s 状态轮询作为兜底。
- 两条连接，职责分离（协议 v10 起）：
  - **消息通道**：只承载 server→GUI 的状态广播（`MSG_INDEX_STATE_ACK`，payload `[u64 generation][u32 ready]`）。
    GUI 不在这个通道上发任何东西；服务端在接受连接时立刻推一次，之后状态变化时再广播。
    由**进程级完成端口**驱动（`SrvIocpMessageChannel`，端口在 `AppImpl::Init` 里
    `ZwCompletionPort::SingleInstance().RunAsyn()` 启动）：管道以 `GR|GW` + 独占 + `FILE_FLAG_OVERLAPPED` 打开，
    回调只做“搬字节 + 按帧长续读 + 唤醒等待者”。`IndexState()` 仍阻塞调用者但只是**有上限的条件变量等待**
    （5 s），服务不答时最多 5 s 返回 false 并断开重连，不再可能卡在 `ReadFile`。
    关闭/暂停走 `CancelIoEx` + 等完成排空（毫秒级），不再有跨线程 `CloseHandle` 竞争。
  - **数据通道**：`MSG_SUBSCRIBE` / `MSG_SUBSCRIBE_ACK` / `MSG_USN_BATCH` / `MSG_MAINTENANCE`。
  - **退出请求**：GUI 的 Help → Exit Index Service 另开一条**一次性的连接**（`SrvIocpMessageChannel::Send`）：
    先等接受时推送的 `MSG_INDEX_STATE_ACK`（证明连接真的被接受），再发 `MSG_SHUTDOWN` 并关闭；
    服务端 dispatch 先把这个连接标为 closing（后续状态广播不会再写它），然后走与
    `prettytext_srv.stop` 相同的优雅退出（`PipeServer::setShutdownRequestHandler` →
    `Service::requestShutdown` → idle 循环退出）。
- **不再有 `HELLO` 握手，也没有 token 文件、不再上报前台状态**：服务端用
  `GetNamedPipeClientProcessId` + 进程映像路径识别客户端；前台/后台不再影响服务端刷新节奏。
- `PrettyTextSrvChangeStream` 使用**第二条连接（数据通道）**：它在自己的线程里发 `SUBSCRIBE`，之后接收 `MSG_USN_BATCH` / `MSG_INDEX_READY` / `MSG_MAINTENANCE`。
  这条数据通道**仍然是专属线程 + 阻塞读**（未进完成端口迁移）。
- 帧头 magic/协议版本不匹配时会关闭连接（协议版本已在 v10 改成双通道）；错误会记录到 GUI 日志。

### 4.2 索引加载

**按需加载**：启动时只 `LoadFavorites` + `LoadDrives`（本地目录枚举，供侧边栏树用），**不碰索引**；
首次切到结果视图（搜索框左侧切换按钮 / 首次搜索）时 `RunSearchNow()` 才触发 `EnsureIndexLoaded()`，
避免启动即映射几百 MB 并从全量记录重建 name 序索引。加载在后台线程，加载期间发起的查询会报
`index not loaded`，状态栏信息位显示 `Loading index...`（`PR_STR_EXPLORER_INDEX_LOADING`），
加载完成后再自动重跑（`ExplorerModel.cpp` 中 `query before the index is ready` 分支）。

`LocalIndexProvider`：

- `Open/Reload(dir)` 扫描 `prettytext_srv.*.db`（等服务发布齐全，最多 40 轮 × 500 ms 重试）；
- 只接受文件名与 header serial 一致的 per-volume generation；
- `openReadOnly` 映射文件，构建 name 序 id 数组；
- 查询在 worker 线程执行，`RowAt()` 在 UI 线程按需拼路径（父链 + name arena）；
- `CancelQuery()` 让新按键快速顶替旧查询；
- `ApplyDelta()` 应用变更流：新增/删除 RecId、更新缓存结果集；
- `SortCurrent()` 复用结果集排序，不重新扫描全库。

`ExplorerModel::PollServiceStatus()` 每 5 s 做一次轻量 `INDEX_STATE` 探测；索引已请求但加载失败、
partial、generation 变化时触发重载/重订阅（未请求加载时不会因为探测而提前映射）。

### 4.3 搜索流程

```
搜索框 text change
  → Browse 模式：ExplorerModel::SetListFilter()（按名称过滤当前文件夹列表）
  → Results 模式：ExplorerModel::RunSearch()
  → 空文本：回到 Browse（或结果模式下匹配全部）
  → 否则：Mode_Results，EnsureServiceAsync()，首次进入时 EnsureIndexLoaded()，StartQuery()
  → worker：LocalIndexProvider::Query(text, folder, sort, …)
  → UI：交换结果集，必要时 ScheduleAfterChanges() 刷新
```

- 同一时间只跑一个查询；运行中收到新输入只保留最新请求（pending）。
- 查询取消粒度约 1 ms（扫描检查取消标记）。
- 结果行是虚拟行，`RowAt()` 现拼路径；滚动/绘制不在 worker 里碰 UI。
- 浏览模式用本地目录枚举（`LocalProvider`），不走索引查询；此时搜索框只做名称过滤。
- 模式切换只由搜索框左侧的切换按钮触发；聚焦或输入都不会自动切到 Results。
- 文本以 `/` 开头是内容搜索（见 4.5）：不参与名称过滤，只等回车。

查询语法（`LocalIndex.h` 的 `NameMatcher`/`QueryMatcher`）：

- 空格分隔多个词，全部命中（AND）；`!` 前缀取反；双引号包住的空格属于名字。
- 不含 `\` 的词匹配**文件名**：纯文本是子串，带 `*`/`?` 时是整名 glob（`*.xml`、`a?b.xml`）。
- 含 `\` 的词匹配**路径**：各段依次对应祖先，`c:` 或开头 `\` 表示从卷根开始；
  `d:\src` = 该文件夹及其下所有内容。
- 路径词里只要有一段带通配符，整个词就按**整条路径的 glob** 匹配（和 Everything 一致）：
  `*` 可以跨越分隔符，所以 `d:\*.txt` 是 D: 下所有层级的 .txt（不是只有根目录），
  `d:\*\*.txt` 排除根目录、只留至少一层文件夹下的 .txt；`?` 只匹配一个非分隔符字节。
  路径 glob 超过 63 字节时退回按段匹配（仍按上面的分段规则）。


### 4.4 两种模式与排序

- **Browse**：侧边栏树 + 当前文件夹列表（含 `..` 行）；搜索框文字对第一列名称做不区分大小写的子串过滤，`..` 行始终保留。
  搜索框不显示当前路径（路径由搜索框下方的只读地址栏显示）：切换文件夹、点击侧边栏收藏或按 Esc 时清空，只保留用户输入的文字。
- **Results**：查询命中集；空查询在结果模式下表示全索引。
- 排序键：`0/5` name、`1/2` size、`3/4` mtime、`6/7` folder；方向由同一数组反向读或标记实现。
- 表头排序、搜索框、视图切换按钮都在 `ExplorerApp`；树/过滤框在 `ExplorerSideBarApp`。

### 4.5 内容搜索（`/` 前缀）

- 搜索框文本以 `/` 开头即进入内容搜索模式：`ExplorerApp::ApplySearchText()` 清空名称过滤（列表继续显示整个文件夹），状态栏提示 `Content search: <folder> (Enter to search)`。
- 回车：`ExplorerApp::StartContentSearch()` 把当前文件夹（`ExplorerModel::CurrentFolder()`）交给共享的 `FileContentSearchApp`：
  - `SetSearchParas()`：`contentFilter` = `/` 之后的文本，`isStartContentSearchThread = false`；
  - 本视图在 worker 线程用 `ZwFileFind` 递归枚举，逐个调用 `OnFindFile()`（与“文件搜索”页签同一模式）；
  - 命中由 `FileContentSearchApp::OnIdle()` 写进它自己的文档，`EditorAppNotify_SetBottomTabViewSelectItem(0)` 切到底部面板显示。
- 同一时间只跑一个内容搜索（`g_contentSearchBusy`，跨页签共享）；搜索中再按回车表示停止，Esc 也会停止。
- 双击底部面板里的命中行会带上命中序号打开文件并高亮（`EditorAppCmd_GotoSearchOccurPos`）。

### 4.6 收藏夹 / reveal / 状态栏

- 收藏夹：`%APPDATA%\prettytext\explorer.favorites`，每行 `D<TAB>path` 或 `F<TAB>path`。
- reveal：沿路径逐级加载树节点，再选中/滚动。
- 状态栏：服务可达性 + index generation；由 `PollServiceStatus()` 维护。
- 变更流断开后，状态轮询会重新订阅。

---

## 5. 协议（`kProtoVer = 8`）

帧：16 字节 `FrameHeader`（magic/version/type/requestId/payloadLen）+ payload。
`kMaxPayload = 64 MiB`。所有整数 little-endian，字符串长度前缀（UTF-8 / UTF-16LE）。

| 消息 | 方向 | payload |
|---|---|---|
| `MSG_INDEX_READY = 4` | 服务→GUI | totalRecords / elapsedMs |
| `MSG_ERROR = 16` | 双向 | code / message |
| `MSG_INDEX_STATE_ACK = 21` | 服务→GUI | `[u64 generation][u32 ready]`（接受连接时推送，状态变化时广播；编码器只有 `ipc::encodeIndexState` 一份） |
| `MSG_SUBSCRIBE = 23` | GUI→服务 | 每卷 {serial, journalId, lastUsn} |
| `MSG_SUBSCRIBE_ACK = 24` | 服务→GUI | resyncMask |
| `MSG_USN_BATCH = 25` | 服务→GUI | updateVersion / volume / changes[] |

协议改动规则：**只改 `projects/PrettyTextSrv/src/ipc/protocol.h`**，客户端
`PrettyTextSrvProtocol.h` 自动看到；改线格式时递增 `kProtoVer`，两端一起构建。

---

## 6. 索引格式（EVCM1）

`mmf_format.h` 定义：

- magic `"EVCM1"`，`kVersion = 1`；
- `Header` 192 B，放在第一页（4096 B）内；
- `Record` 44 B，`[4096, …)` 追加；
- names arena 在 records 之后追加；
- 关键发布字段：`count`、`arenaSize`、`epoch`、`updateVersion`、`committedLength`；
- 删除置 `ATTR_TOMBSTONE`；重命名/写入通过 `nextVersion` 链保留旧版本；
- reader 只看 `count/committedLength`，无需锁。

构建/换代：

```
buildGeneration(device, outPath, publish=false)
  → outPath + ".building"
publishGeneration(outPath)
  → 一次 rename，读者看不到半成品
```

---

## 7. 路径、日志

| 内容 | 路径 |
|---|---|
| 数据库目录 | `%APPDATA%\prettytext\file_index`（可用 `PRETTYTEXT_MMF_DB` 覆盖） |
| 索引文件 | `prettytext_srv.<serial>.db` / `.usn` |
| 服务 stop 标记 | `prettytext_srv.stop`（也可由 GUI 菜单发 `MSG_SHUTDOWN` 触发） |
| 服务日志 | `%APPDATA%\prettytext\file_index\prettytext_srv.log` |
| GUI 日志 | `%APPDATA%\prettytext\log\PrettyText_<日期>_<PID>.log` |
| 收藏夹 | `%APPDATA%\prettytext\explorer.favorites` |

服务日志常见前缀：`[svc]`、`[serve]`、`[stream]`。GUI 侧常见：
`[Explorer/index]`、`[Explorer/timing]`。

---

## 8. 构建与测试

- 解决方案：`build/PrettyText_New.slnx`（或 `.sln`）。
- 服务工程：`projects/PrettyTextSrv/PrettyTextSrv.vcxproj`。
- 产物：`prettytext_srv.exe`（与 `PrettyText.exe` 同目录，GUI 自动查找并提权启动）。
- 平台：x64（解决方案中 ARM/ARM64 映射到 x64）。
- 服务端测试：

```
msbuild projects\PrettyTextSrv\PrettyTextSrv.vcxproj ^
  /p:Configuration=Release /p:Platform=x64 /p:PrettyTextSrvEnableTests=true

prettytext_srv --tests [--test-records N]
prettytext_srv --test-db <prettytext_srv.<serial>.db>
prettytext_srv --test-sort <prettytext_srv.<serial>.db>
```

正常构建不包含测试入口。

---

## 9. 扩展点

| 需求 | 改动位置 |
|---|---|
| 新增协议消息 | `PrettyTextSrv/src/ipc/protocol.h` + `pipe_server.cpp::dispatch` + GUI `PrettyTextSrvClient`；递增 `kProtoVer` |
| 新增排序键/列 | `ExplorerApp::SortKeyOfColumn` + `LocalIndexProvider` 排序 + 表头定义 |
| 改索引布局 | `mmf_format.h`（magic/version/layoutHash/sizeof）+ build/store/apply + Python checker |
| 改服务轮询策略 | `Service::pollIntervalMs()` / `tailJournals()` |
| 改客户端资格策略 | `PipeServer::verifyClientProcess()` + `setExpectedClientPath()` |
| 改数据库目录 | `PrettyTextSrvClient.cpp::DefaultDbDir()`（GUI/服务共用同一参数） |

---

## 10. 已知约束

- 服务端**只服务一个客户端进程**；同一 `PrettyText.exe` 的请求连接和变更流连接共享该名额。
- 客户端镜像路径必须等于 `<prettytext_srv 目录>\PrettyText.exe`；替换/改名后的 GUI 会被拒绝（需要时改用签名/白名单方案）。
- 索引文件按卷分代；旧目录/旧文件名不会被识别，首次运行会重建。
- 数据库目录在 `%APPDATA%`（Roaming）。索引较大时，域漫游配置可能带来同步体积/速度影响；部署环境如有 Roaming 限制，建议改为可配置到 Local 目录。
- GUI 查询完全在进程内执行；服务端不提供查询/分页/结果页 IPC。

---

## 11. 相关文档

- `docs/explorer-vs-everything.md`：与 `everything/` 的数据层/进程模型对比。
- `docs/scheme_b_p8_index_choice.md`：本地 ordered index 选型（分块有序数组）的历史决策记录。
- 索引布局以 `projects/PrettyTextSrv/src/mmf/mmf_format.h` 为准；协议以
  `projects/PrettyTextSrv/src/ipc/protocol.h` 为准。
