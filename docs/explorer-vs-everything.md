# Explorer / prettytext_srv vs. `everything/` 实现对比

> 对比对象：
> - **我们**：`projects/PrettyTextSrv/src/*`（提权索引服务）+ `projects/editor/EditorApp/editor/app/explorer/*`（GUI 侧本地索引）
> - **`everything/`**：独立的 Everything 复刻引擎（单进程，`src/{core,ntfs,index,volume,io,app}`）
>
> 结论：数据模型都沿用 Everything 的 FRN/父链/USN 思路；差异主要在**进程模型、持久化粒度和结果更新方式**。

---

## 1. 相同的部分

| 概念 | `everything/` | 我们 |
|---|---|---|
| 文件标识 | FRN（file reference number） | `Record.frn` + `parentFrn` |
| 层级表达 | 父节点 id，沿父链拼路径 | `Record.parent`（RecId），沿父链拼路径 |
| 名字 | 独立名字池 + 偏移 | `names` arena + `nameOff` |
| 元数据 | size / modifiedTime / flags | `size` / `mtime` / `attrs` |
| 增量来源 | NTFS USN journal | `usn::readJournal` |
| 查询 | 进程内扫描节点表 | 进程内扫描 `mmf::ClientIndex` 的 ordered index |

## 2. 结构差异

| 维度 | `everything/` | 我们 |
|---|---|---|
| 进程模型 | **单进程**：UI 与索引同进程 | **两进程**：提权 `prettytext_srv.exe` + 非提权 GUI |
| 索引位置 | 服务/UI 进程内内存表 | 服务端写 EVCM1 文件；GUI 只读映射 |
| 持久化 | 节点数组 + 名字池整体 dump | 每卷一个 generation：`prettytext_srv.<serial>.db` |
| 换代方式 | 覆盖/重写 | `.building` → 一次 rename 发布 |
| 记录布局 | `INDEX_NODE` 48 B | `mmf::Record` 44 B（`mmf_format.h`） |
| 头部 | 项目自定义 | `EVCM1` Header 192 B，含 layoutHash / generation / updateVersion / CRC |
| 增量应用 | 进程内直接改节点表 | 服务端 `mmf::Applier` 改映射并广播 `MSG_USN_BATCH`；GUI 应用到本地 ordered index |
| 查询 | 单进程直接扫 | GUI 进程内扫；服务端不回答查询 |
| 结果更新 | 单进程内刷新 | 变更流 + 本地增量；必要时重新查询 |

## 3. 当前实现要点

### 3.1 服务端

- 读 MFT 建库（`mmf_build`），或加载已有 generation（`mmf_store`）。
- `mmf::Applier` 把 create/rename/delete/write 应用到 44 B 记录：
  - 删除：tombstone（`ATTR_TOMBSTONE`）；
  - 重命名/写入：追加新版本，`nextVersion` 链指向旧版本；
  - `frn -> RecId` 映射由 Applier 维护。
- 每批 USN 变更递增 `updateVersion`，通过 `MSG_USN_BATCH` 推送。
- 卷序列号是线上 key（`MSG_USN_BATCH.volume` / SUBSCRIBE），与盘符无关。

### 3.2 GUI

- `LocalIndexProvider` 映射 `prettytext_srv.<serial>.db`（只读），构建 name 序数组。
- `Query()` 在 worker 线程执行；`RowAt()` 在 UI 线程按需拼路径。
- `PrettyTextSrvChangeStream` 接收 USN 批次，`ApplyDelta()` 更新本地有序索引；
  需要重载时服务端通过 `MSG_SUBSCRIBE_ACK` 的 `resyncMask` 通知。
- 服务端不提供 `MSG_QUERY*`、分页结果页或共享结果内存。

## 4. 为什么这样分工

- **提权隔离**：只有服务端接触原始卷/MFT/USN；GUI 不需要管理员权限。
- **查询零 IPC**：结果行由本地映射构造，滚动/排序不产生管道往返。
- **持久化粒度**：每卷一个文件，单卷变化不需要重写整库。
- **增量可控**：服务端只推送真实变更，GUI 自行合并；索引服务不承担查询负载。

## 5. 相关文件

| 内容 | 位置 |
|---|---|
| 记录/头部布局 | `projects/PrettyTextSrv/src/mmf/mmf_format.h` |
| 构建/发布 | `mmf_build.*`、`mmf_store.*` |
| USN 应用 | `mmf_apply.*`、`usn.*` |
| 服务生命周期 | `service.*`、`ipc/pipe_server.*` |
| 协议唯一定义 | `projects/PrettyTextSrv/src/ipc/protocol.h` |
| GUI 本地索引 | `Explorer/LocalIndex.*` |
| GUI 服务客户端 | `Explorer/PrettyTextSrvClient.*` |

> 本文只做结构对比；当前实现的完整说明见 `docs/explorer-code-guide.md`。
