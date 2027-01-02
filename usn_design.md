import pypandoc

md = r"""# Multi-Volume USN 增量索引设计

**版本：** 1.0  
**平台：** Windows / NTFS  
**技术方案：** Overlapped I/O + `WaitForMultipleObjects`  
**适用场景：** Everything 类文件名索引器，支持多个磁盘分区并行增量采集

---

## 1. 目标与范围

设计一个低线程开销、可扩展、可恢复的多分区 USN Journal 增量采集模块。

核心目标：

- 同时监控多个 NTFS Volume。
- 每个 Volume 使用独立的 Overlapped I/O 请求。
- 使用一个 Reader Thread 等待多个 IO Event。
- 有新记录时连续读取，追赶 Journal 尾部；无新记录时进入低开销等待。
- 每个 Volume 独立维护 Journal ID、读取游标和持久化 Checkpoint。
- 支持分区动态加入、移除、掉线和重新连接。
- Reader 与索引数据库写入解耦，避免数据库速度影响 USN 采集。

本方案只负责 USN 变更采集和投递。文件索引更新、路径解析、目录递归影响处理由下游 Index/DB Writer 负责。

## 2. 总体架构

```text
              Volume Discovery / Device Notifications
                              |
                              v
                    Multi-Volume Manager
                              |
                     Control Command Queue
                              |
                              v
+-------------------------------------------------------------+
|                       USN Reader Thread                     |
|                                                             |
|  WaitForMultipleObjects                                    |
|       |              |              |                       |
|       v              v              v                       |
|   Volume C        Volume D        Volume E                  |
|   OVERLAPPED      OVERLAPPED      OVERLAPPED                |
|   Event C         Event D         Event E                   |
|   Buffer C        Buffer D        Buffer E                  |
|       |              |              |                       |
|       +--------------+--------------+                       |
|                      |                                      |
|                USN Record Parser                             |
|                      |                                      |
|              Per-Volume Read Cursor                          |
+----------------------+--------------------------------------+
                       |
                       v
               Bounded Change Queue
                       |
                       v
                 Index / DB Writer
                       |
                       v
             Index DB + Per-Volume Checkpoint
```

### 2.1 线程模型

| 线程 | 职责 |
|---|---|
| Volume Manager / 主线程 | 发现分区、接收设备变化、向 Reader 发送控制命令 |
| USN Reader Thread | 独占 Volume Handle、OVERLAPPED、Event 和读取 Buffer；等待并处理 IO |
| Index / DB Writer | 消费变更事件、更新索引、事务提交 Checkpoint |

推荐 Reader Thread 独占所有 Volume IO 资源。其他线程不得直接关闭 Volume Handle、Event 或释放正在使用的 Buffer。

### 2.2 核心原则

1. 每个 Volume 同一时刻最多有一个未完成的 `FSCTL_READ_USN_JOURNAL` 请求。
2. 每个 Volume 使用独立 `OVERLAPPED`、Event、输入结构和输出 Buffer。
3. 所有 Volume 的 IO 由一个 Reader Thread 管理。
4. Reader 的读取游标与 DB 已提交游标必须分离。
5. 不允许在 IO 尚未完成时复用或释放 `OVERLAPPED`、输入/输出 Buffer。
6. 不允许在其他线程关闭仍在等待数组中的 Handle。

## 3. Volume 状态结构

建议使用稳定地址的对象，例如 `std::vector<std::unique_ptr<VolumeContext>>`，避免对象移动导致 `OVERLAPPED` 地址变化。

```cpp
enum class VolumeState
{
    Initializing,
    Active,          // 正常监控
    Idle,            // 当前没有新记录，等待下一次读取
    ResyncRequired,  // Journal 不连续或 Checkpoint 失效
    Offline,         // 设备不可用
    Stopping,
    Failed
};

struct VolumeContext
{
    // Identity
    std::wstring volumeGuidPath; // e.g. \\?\Volume{...}\
    std::wstring mountPath;     // e.g. C:\

    HANDLE volumeHandle = INVALID_HANDLE_VALUE;
    HANDLE ioEvent = nullptr;

    // One outstanding read per volume
    OVERLAPPED overlapped{};

    READ_USN_JOURNAL_DATA_V0 readRequest{};
    std::vector<std::byte> readBuffer;

    // Journal identity/state
    USN_JOURNAL_DATA_V0 journal{};
    DWORDLONG journalId = 0;

    // Volatile reader cursor: next USN to request
    USN readUsn = 0;

    // Durable DB checkpoint: last successfully committed position
    USN committedUsn = 0;

    VolumeState state = VolumeState::Initializing;
    bool ioPending = false;

    // Optional diagnostics
    DWORD lastError = ERROR_SUCCESS;
};
```

建议每个 Volume 初始分配 1 MiB Buffer，根据实际吞吐和内存预算调整到 1–4 MiB。不要为所有分区盲目分配过大的 Buffer。

## 4. 打开 Volume 与初始化 Journal

### 4.1 打开 Volume

使用 Volume GUID 路径或 `\\.\C:` 形式打开卷设备，指定 `FILE_FLAG_OVERLAPPED`。

```cpp
HANDLE OpenNtfsVolume(const wchar_t* volumePath)
{
    return CreateFileW(
        volumePath,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
}
```

生产实现还应检查：

- 文件系统是否为 NTFS。
- 当前用户/进程是否具有访问 Volume 和 Journal 的权限。
- Volume 是否处于可用状态。
- `CreateFileW` 失败时保存 `GetLastError()`，区分权限、设备离线和不支持的文件系统。

### 4.2 查询 Journal

`FSCTL_QUERY_USN_JOURNAL` 用于初始化和状态校验，读取记录使用 `FSCTL_READ_USN_JOURNAL`。

查询结果重点字段：

- `UsnJournalID`
- `FirstUsn`
- `NextUsn`
- `LowestValidUsn`
- `MaxUsn`

初始化时从 DB 读取该 Volume 的持久化信息：

```text
VolumeIdentity
JournalID
CommittedUsn
```

恢复规则：

| 条件 | 处理 |
|---|---|
| 没有历史 Checkpoint | 执行首次全量索引，再建立增量基线 |
| Journal ID 不一致 | 旧 Journal 状态失效，执行重新校准 |
| `CommittedUsn < FirstUsn` | 所需记录已被回收，执行重新校准 |
| `CommittedUsn > NextUsn` | Checkpoint 异常或 Journal 状态变化，执行重新校准 |
| Journal ID 一致且游标处于有效范围 | 从 `CommittedUsn` 恢复增量读取 |

注意：重新校准不能简单地把游标设置为 `FirstUsn` 后就认为索引完整。需要安排全量扫描/一致性校准，并处理扫描期间发生的变化。

## 5. Overlapped Read 设计

### 5.1 提交请求

每个 Volume 只允许一个 outstanding read。提交前：

1. 确认 `ioPending == false`。
2. `ResetEvent(ioEvent)`。
3. 清零 `OVERLAPPED`，重新设置 `hEvent`。
4. 填写 `READ_USN_JOURNAL_DATA_V0`。
5. 调用 `DeviceIoControl(FSCTL_READ_USN_JOURNAL)`。

请求参数：

```cpp
readRequest.StartUsn = readUsn;
readRequest.ReasonMask = 0xFFFFFFFF;
readRequest.ReturnOnlyOnClose = FALSE;
readRequest.Timeout = 0;
readRequest.BytesToWaitFor = 0;
readRequest.UsnJournalID = journalId;
```

`ReasonMask` 可先使用全量原因掩码，再由下游按需过滤。不要过早过滤，否则可能遗漏索引维护所需的原因类型。

### 5.2 返回值处理

`DeviceIoControl` 的结果有两种：

- 返回 `TRUE`：请求同步完成，仍应通过 `GetOverlappedResult(..., FALSE)` 统一取得完成字节数。
- 返回 `FALSE` 且 `GetLastError() == ERROR_IO_PENDING`：请求已提交，等待 Event。
- 其他错误：请求没有正常提交，进入错误分类和恢复流程。

只有请求确实提交成功或已同步完成，才将 `ioPending` 置为 `true`。同步完成的请求应在 Reader 当前线程直接处理，不能等待一个可能不会再触发的 Event。

推荐封装成三态结果：

```cpp
enum class SubmitResult
{
    Completed,  // synchronous completion; process immediately
    Pending,    // wait for Event
    Failed
};
```

### 5.3 为什么每个 Volume 只提交一个请求

- 避免同一 Volume 的读取游标乱序。
- 简化 Buffer 和 `OVERLAPPED` 生命周期。
- 避免同一 Journal 上多个读取请求相互竞争。
- 便于保证每个 Volume 的事件投递顺序。

## 6. WaitForMultipleObjects 等待模型

等待数组只包含：

- 一个控制 Event。
- 当前处于 Pending 状态的 Volume IO Event。

```text
handles[0] = controlEvent
handles[1] = pendingVolume[0].ioEvent
handles[2] = pendingVolume[1].ioEvent
...
```

使用：

```cpp
DWORD result = WaitForMultipleObjects(
    static_cast<DWORD>(handles.size()),
    handles.data(),
    FALSE,
    waitTimeout);
```

`bWaitAll` 必须为 `FALSE`，因为只需要任意一个 IO 完成就唤醒 Reader。

### 6.1 重要限制

`WaitForMultipleObjects` 一次最多等待 `MAXIMUM_WAIT_OBJECTS` 个 Handle，通常为 64。控制 Event 占用一个位置，因此单个 Reader Thread 最多直接等待 63 个 Volume IO Event。

如果未来管理的 Volume 数量可能超过该限制，应采用多个 Reader Thread 分组，或升级为 IOCP。

### 6.2 多个 Event 同时 Signaled

当 `bWaitAll == FALSE` 且多个对象同时 Signaled 时，API 返回数组中索引最小的已 Signaled 对象。因此，不能只处理返回的一个 Event 后长期忽略其他已完成请求。

推荐每次唤醒后：

1. 如果控制 Event Signaled，处理控制命令。
2. 扫描所有 Pending Volume Event。
3. 对所有已 Signaled 的 Event 调用 `GetOverlappedResult` 并处理完成结果。
4. 重新构建等待数组。

这可以避免数组顺序造成的处理饥饿。

### 6.3 等待数组重建

等待数组和 Volume 指针映射必须在 Reader Thread 内构建和使用。不要在等待期间由其他线程增删数组元素或关闭其中的 Handle。

## 7. Reader 主循环伪代码

```cpp
void ReaderLoop()
{
    while (!stopRequested)
    {
        ProcessControlCommands();

        // Submit reads for Active/Idle volumes.
        for (auto& volume : volumes)
        {
            if (volume->state != VolumeState::Active &&
                volume->state != VolumeState::Idle)
                continue;

            if (!volume->ioPending)
                SubmitOrProcessRead(*volume);
        }

        BuildWaitArray(); // control event + pending IO events

        DWORD result = WaitForMultipleObjects(
            static_cast<DWORD>(waitHandles.size()),
            waitHandles.data(),
            FALSE,
            kIdlePollIntervalMs);

        if (result == WAIT_TIMEOUT)
            continue;

        if (result == WAIT_FAILED)
        {
            HandleWaitFailure(GetLastError());
            continue;
        }

        // Do not process only the lowest-index signaled event.
        if (WaitForSingleObject(controlEvent, 0) == WAIT_OBJECT_0)
        {
            ResetEvent(controlEvent);
            ProcessControlCommands();
        }

        for (auto& volume : volumes)
        {
            if (volume->ioPending &&
                WaitForSingleObject(volume->ioEvent, 0) == WAIT_OBJECT_0)
            {
                CompleteRead(*volume);
            }
        }
    }

    StopAllVolumesAndDrainIo();
}
```

这是结构性伪代码。实际实现需要确保同步完成的请求在 `SubmitOrProcessRead` 中立即处理，并在处理后继续推进该 Volume，而不是错误地等待 Event。

## 8. 读取完成与游标推进

`FSCTL_READ_USN_JOURNAL` 的输出缓冲区布局：

```text
+------------------------------+
| NextUsn (USN, 8 bytes)       |
+------------------------------+
| USN_RECORD_V2 / V3 / V4 ...  |
+------------------------------+
```

解析时：

1. 检查返回字节数至少包含 `sizeof(USN)`。
2. 读取缓冲区开头的 `NextUsn`。
3. 从偏移 `sizeof(USN)` 开始遍历记录。
4. 每条记录检查 `RecordLength`，防止越界。
5. 根据 `MajorVersion` 解析 V2/V3/V4；不要假设只有 V2。
6. 文件名使用 `FileNameLength`，不能假设 NUL 结尾。
7. 保留 Volume 身份和 Journal ID，避免跨 Volume 的 FRN 混淆。

### 8.1 连续读取与 Idle

- 如果本批次有记录，且 `NextUsn` 推进：投递成功后立即提交下一次 READ，持续追赶 Journal 尾部。
- 如果没有记录或 `NextUsn` 没有推进：进入 Idle，等待下一轮读取。
- Idle 轮询可以先使用 500–1000ms，后续根据延迟和 CPU 数据调整。

如果使用 `Timeout` / `BytesToWaitFor` 让文件系统等待新数据，应先验证目标 Windows 版本、Journal 行为和停止响应要求；不要在没有验证的情况下把长时间阻塞请求作为唯一唤醒机制。

### 8.2 游标推进的前提

不能仅因为 IO 完成就推进持久化 Checkpoint。只有当本批记录已被下游可靠接收，并且 DB Writer 已经提交对应变更时，才能推进 `committedUsn`。

## 9. Reader 与 DB Writer 解耦

建议维护两个不同游标：

| 游标 | 含义 | 所属模块 |
|---|---|---|
| `readUsn` | 已读取并成功投递的下一个 USN | Reader |
| `committedUsn` | 对应变更已在索引 DB 中事务提交的位置 | DB Writer |

推荐数据流：

```text
Volume Reader
    |
    | Parsed Change Batch
    v
Bounded Queue
    |
    v
DB Writer
    |
    | BEGIN TRANSACTION
    |   Apply index changes
    |   Persist JournalID + committedUsn
    | COMMIT
    v
Checkpoint
```

### 9.1 队列背压

队列必须有容量上限，避免 DB Writer 变慢时无限占用内存。

队列满时：

- 不得丢弃 USN 变更。
- 暂停该 Volume 的下一次 READ，保留其 `readUsn`。
- DB Writer 消费后通知 Reader 恢复读取。
- 其他 Volume 可继续采集，但也应受全局内存预算约束。

更简单的实现可以让 Reader 在队列达到高水位时暂缓提交新的 READ。已经完成的 Buffer 必须先被安全处理或复制到队列拥有的内存中。

### 9.2 Checkpoint 原子性

索引更新和 `committedUsn` 必须在同一数据库事务内提交：

```sql
BEGIN;

-- Apply this batch's file-index mutations.
-- Persist the matching Volume JournalID and committedUsn.

COMMIT;
```

崩溃恢复时从 `committedUsn` 重读，允许重复处理；索引变更操作应尽可能幂等。

## 10. 多 Volume 生命周期管理

Volume 的新增、移除和销毁统一由 Reader Thread 执行。

### 10.1 新增 Volume

1. Manager 发现新分区。
2. 向 Reader 投递 AddVolume 命令并 SetEvent(controlEvent)。
3. Reader 打开 Volume。
4. 检查 NTFS、访问权限和 Journal。
5. 恢复 Checkpoint 或触发全量校准。
6. 加入 Active 状态并提交第一次 READ。

### 10.2 移除或设备掉线

1. Manager 投递 RemoveVolume 命令。
2. Reader 停止为该 Volume 提交新请求。
3. 如果存在 Pending IO，调用 `CancelIoEx(volumeHandle, &overlapped)`。
4. 等待该请求完成/取消完成，并调用 `GetOverlappedResult` 回收最终状态。
5. 确认没有未完成 IO 后，关闭 Volume Handle 和 Event。
6. 从 Volume 列表及等待数组中移除对象。

**严禁**在 IO 尚未完成时释放 `OVERLAPPED`、Buffer、Event 或 VolumeContext。

### 10.3 程序停止

停止流程与移除 Volume 相同：

- 设置停止标志并唤醒控制 Event。
- 停止提交新请求。
- 对 Pending IO 调用 `CancelIoEx`。
- 等待所有请求完成并回收。
- 最后关闭所有 Handle 和释放对象。

不要在其他线程直接关闭正在被 `WaitForMultipleObjects` 使用的 Handle。

## 11. 错误处理与恢复

| 错误/条件 | 建议处理 |
|---|---|
| `ERROR_IO_PENDING` | 正常异步状态，等待 Event |
| `ERROR_OPERATION_ABORTED` | 预期取消结果，按停止/移除流程处理 |
| `ERROR_ACCESS_DENIED` | 标记权限问题，等待重试或提示 |
| `ERROR_INVALID_FUNCTION` / 不支持 FSCTL | 检查文件系统和 Journal 能力 |
| Volume 不存在/设备离线 | 标记 Offline，保留 Checkpoint，等待重新发现 |
| Journal ID 变化 | 旧增量链失效，触发全量校准 |
| `readUsn < FirstUsn` | Journal 记录已回收，触发全量校准 |
| `readUsn > NextUsn` | 状态异常，重新查询并校准 |
| 缓冲区/记录格式异常 | 不推进游标，记录诊断信息并安全恢复 |
| 等待函数失败 | 记录错误，检查 Handle 生命周期和等待数组 |

每次重新连接都必须重新查询 Journal，不能假定原来的 Journal ID 和游标仍有效。

## 12. USN Record 处理注意事项

### 12.1 记录版本

至少根据目标 Windows 版本和文件系统能力支持：

- `USN_RECORD_V2`：64-bit FRN。
- `USN_RECORD_V3`：128-bit FRN。
- `USN_RECORD_V4`：范围跟踪记录，结构和语义不同，不应按 V2/V3 的文件名记录方式处理。

FRN 应作为不透明标识保存；索引键还应包含 Volume 身份。

### 12.2 重命名

重命名通常涉及旧名称和新名称两类 Reason 记录。需要按 FRN 关联，并考虑记录可能跨批次到达。

### 12.3 目录变化

目录重命名可能影响大量子文件的路径。建议索引内部以 Parent FRN + Name 维护关系，路径在查询时构造或通过专门的路径缓存维护，避免对每个子文件立即执行昂贵的全路径更新。

### 12.4 USN 记录不等于完整文件元数据

USN 记录主要描述变更。必要时通过 FRN 打开文件或查询文件信息，补充大小、属性、时间等元数据。删除记录对应的文件可能已无法打开，需要依赖记录本身和已有索引数据处理。

## 13. 性能与资源预算

建议初始参数：

| 参数 | 初始建议 |
|---|---:|
| Reader Thread | 1 |
| 每 Volume Pending Read | 1 |
| 每 Volume Event | 1 |
| 每 Volume Buffer | 1 MiB |
| 空闲轮询间隔 | 500–1000 ms |
| 连续读取 | 有记录时立即继续 |
| DB Writer | 独立线程 |
| Change Queue | 有界队列 |
| 等待对象上限 | 64（含控制 Event） |

内存预算示例：

```text
N 个 Volume 的读取 Buffer
= N × 1 MiB

例如 8 个 Volume：
= 8 MiB（不含对象、队列和 DB 缓存）
```

应监控：

- 每 Volume 每秒读取记录数和字节数。
- Reader 到 DB Writer 的队列长度/高水位。
- `readUsn - committedUsn` 的积压。
- 单批 IO 延迟、空读比例、错误次数。
- Journal 剩余可读取范围及是否接近回收边界。
- 每 Volume 的 Offline、Resync 次数。

## 14. 扩展方案

当前方案适用于少量到几十个 Volume，且单个进程能够控制等待对象数量的场景。

当 Volume 数量超过单个 `WaitForMultipleObjects` 的对象上限，或需要管理大量并发 IO 时，可演进为：

**方案 A：多个 Reader Thread 分组**

- 每个 Reader 管理最多 63 个 Volume。
- 各 Reader 使用自己的控制 Event 和等待数组。
- 改造成本较低，保留当前 VolumeContext 设计。

**方案 B：IOCP**

- Volume Handle 绑定 IOCP。
- 使用 `GetQueuedCompletionStatus` 获取完成结果。
- 更适合大量并发 IO 和统一完成队列。
- 需要更严格的异步请求对象生命周期管理。

当前阶段推荐方案 A 作为扩展路径，不必提前引入 IOCP。

## 15. 实施阶段

### Phase 1：单 Volume 验证

- 打开 NTFS Volume。
- 查询 Journal。
- Overlapped 提交 READ。
- 正确处理同步完成、`ERROR_IO_PENDING` 和取消。
- 验证 V2/V3/V4 记录解析边界。

### Phase 2：多 Volume 等待

- 增加 VolumeContext。
- 单 Reader Thread 管理多个 Event。
- 使用 `WaitForMultipleObjects`。
- 验证多个 Event 同时 Signaled 时无饥饿。
- 验证连续读取和 Idle 轮询。

### Phase 3：可靠性

- 引入 JournalID + committedUsn 持久化。
- 引入有界 Change Queue 和背压。
- 实现设备移除、掉线、重连和取消回收。
- 验证崩溃恢复、Journal 回收和 Journal 重建。

### Phase 4：性能优化

- 调整 Buffer 大小和空闲等待间隔。
- 优化批量解析和队列投递。
- 增加监控指标。
- 根据真实 Volume 数量决定是否需要多个 Reader 或 IOCP。

## 16. 关键设计结论

最终采用：

**Single Reader Thread + Multi-Volume Overlapped I/O + WaitForMultipleObjects + Bounded Change Queue + Independent DB Writer**

最重要的正确性约束：

1. 每个 Volume 独立维护 JournalID 和 USN 游标。
2. 每个 Volume 同时最多一个 Pending Read。
3. IO 完成前绝不复用或释放异步 IO 相关内存。
4. 多个 Event 同时 Signaled 时扫描并处理全部完成请求。
5. Reader 游标与 DB 持久化 Checkpoint 分离。
6. DB 变更与 Checkpoint 在同一事务中提交。
7. Journal ID 变化或记录已回收时必须全量校准，不能静默跳过。
8. 所有 Volume Handle、Event 和等待数组的生命周期由 Reader Thread 统一管理。

这套设计优先保证正确性、可恢复性和实现简单度；在实测证明等待对象数量或完成调度成为瓶颈后，再演进到 IOCP。
"""

output_path = "/mnt/data/multi_volume_usn_incremental_index_design.md"
pypandoc.convert_text(md, "md", format="md", outputfile=output_path, extra_args=["--standalone"])
print(output_path)
