# B′ 方案：Explorer 管道迁移到 IOCP（GUI-only，复用现有全局 IOCP）

> 状态：**设计稿，未落地、未编译、未验证**。所有 diff 都是提案。
> 本文件取代上一版（B：新增 `ZwIocpPort` + 每通道独立端口 + 改 `base::App::exitApp` 依赖那套），差异见 §0.2。
>
> 相关代码：
> - 客户端：`projects/editor/EditorApp/editor/app/explorer/PrettyTextSrvClient.{h,cpp}`
> - 端口持有者 / 启动点：`projects/editor/EditorApp/editor/global/AppImpl.cpp:220`
> - 协议层（已共享）：`projects/PrettyTextSrv/src/ipc/protocol.h`（**本次不改**）
> - 复用的 IOCP 层：`projects/PrettyUtils/base/io/ZwCompletionPort.cpp`、`ZwIocpPipe.{h,cpp}`、`ZwIocpPipeManager.{h,cpp}`

---

## 0. 决策记录

### 0.1 已定

| # | 决策 | 后果 |
|---|---|---|
| 1 | **本次只改 GUI 端** | `projects/PrettyTextSrv/**` 一行不动；管道类型/缓冲/帧格式/`kProtoVer` 全部保持不变 |
| 2 | **继续用 `PIPE_TYPE_BYTE`** | 帧边界靠"先读 16 B 头、再读 payloadLen"的状态机解决（§4.1）；不做消息模式（附录 A） |
| 3 | `ZwIocpPipe::Create` **新增**成员函数支持 byte 模式，不动原 `Create` | 新增 `CreateByte()`，本次只被单元测试用（§7 的进程内假服务端），产品路径不需要 |
| 4 | `ZwCompletionPort` **已在 GUI 启动**（`AppImpl::Init(view*)` → `AppImpl.cpp:220`） | 直接复用这个全局端口：**不新增 `ZwIocpPort`、不改启动/停止、不改 `base::App::exitApp` 依赖** |
| 5 | IOCP 回调只做"搬字节 + 投递任务"：GUI 通知类帧 → `PostUITask`；文件数据 → 线程池 | 变更流的专属线程、状态轮询的临时线程全部消失（§2.2 线程账本）；`ApplyDelta` 走 **serial lane**（不是并行池，理由见 §4.3） |

### 0.2 相对上一版**删掉**的东西

| 上一版 | 本版 |
|---|---|
| 新增 `ZwIocpPort`（端口 + N worker + 独立缓冲池，~120 行） | **删除**，复用 `ZwCompletionPort::SingleInstance()` |
| `ZwCompletionPort` 改造（`RunAsyn(threads)`、`Stop()`、去 `exitApp` 依赖） | **删除**，该文件本次不动 |
| `IocpRuntime` + `EditorApp_Deinit` + `main.cpp` 退出序列改造 | **删除**，生命周期保持现状（§5） |
| 每通道独立 port（隔离慢回调） | **删除**，改为"回调不许阻塞"的硬契约（§2.1），端口 1 个线程即可 |
| 客户端 `std::vector<u8> _in` 累积 + `Parse()` 切帧 | 换成**按帧长驱动的读状态机**（定长缓冲、无 memmove，~30 行） |

### 0.3 本轮实际落地范围（再收窄）

本轮的额外约束：**数据通道保持原样不变，ExplorerApp 的后台线程也保持原样**。所以只落地了下面这些：

| 已完成 | 说明 |
|---|---|
| `ZwIocpPipe` / `ZwIocpPipeManager`（PR1） | `Op`/`OnWrite`/`error`、读写信道分离、`OpenClient`、`WriteAsync`、`CreateByte`、`Close` 修复、pending 排空式 `DeletePipe` |
| `SrvIocpMessageChannel`（新） | **只服务消息通道**（server→GUI 广播）：`\.pipe` 独占打开、按帧长驱动的读状态机、每次完整帧和断连都 `PostUITask` 投递到 UI 线程（hook 副本 + 帧数据，不捕获通道本身）；不再有阻塞式 `WaitFrame` |
| `PrettyTextSrvClient` 内部换实现 | `EnsureConnected/TryOpen/SendHello/IndexState/SetForeground/Close` 签名不变，内部走 channel |

**未做（有意）**：

- `PrettyTextSrvChangeStream`（变更流）**一行未改**：仍是专属线程 + 阻塞 `ReadFrame`。§2.2 里"变更流线程 -1"不成立，
  `PostSerialWorkerTask` 那套分发也不需要——`onChanges` 继续在它自己的线程上跑。
- `ExplorerModel` / `ExplorerApp` 的后台线程**一行未改**：状态轮询仍每 5 s 起 `std::thread` 调
  `IndexState()`（`ExplorerModel.cpp:641`），只是它现在最多等 5 s 就返回（以前可以永久卡在 `ReadFile`）。
- §5 生命周期、`EditorApp_Deinit`、`IocpRuntime`：不做（端口仍由 `AppImpl.cpp:220` 启动，不新增停止点）。
- §7 的 gtest 假服务端（`CreateByte`）：能力已就绪，用例尚未添加。

因此 §2.2、§4.3（`SrvStreamChannel`）、§4.5（`ExplorerModel` 改动）、§6 的 PR2~PR4 只作为**后续参考**，
不属于本轮。本轮的线程账本只有一条变化：**请求/响应连接不再阻塞调用者的 `ReadFile`**（改等条件变量，有上限）。

---

## 1. 现状事实（已核对）

### 1.1 全局 IOCP：已经在跑

```cpp
// projects/editor/EditorApp/editor/global/AppImpl.cpp:220  （AppImpl::Init(view*)）
    // Syntax highlighting is single-process (PrettyUtils::syntax::SyntaxService);
    // the PrettyTextSrv syntax agent is no longer started.
    // editor_model::PrettyTextAgentClient::SingleInstance().Init();
    ZwCompletionPort::SingleInstance().RunAsyn();
```

- `RunAsyn()` → 1 个线程 `ThreadProc()`（`ZwCompletionPort.cpp:42-48, 50-77`），端口 `CreateIoCompletionPort(..., numberOfConcurrentThreads = 1)`（`:5`）。
- 退出条件 `while (!base::App::exitApp)`（`:57`），`Close()`/join 只发生在单例析构。
- **当前这个端口上没有 attach 任何 handle**（`ZwIocpFile` / `ZwIocpDirectoryChanges` 已无产品使用者，只有 `test/CommonTest/src/tests/test_filedir_change.cpp` 用）。所以它是空转的 1 个线程 —— 正好拿来用。

### 1.2 `ZwIocpPipe` / Manager 的可用性（决定 PR1 的改动量）

| 事实 | 位置 | 影响 |
|---|---|---|
| `OverlappedPipe` 只有 `bool isReadOp`；`ZwIocpPipeClient` 只有 `OnConnect/OnDisConnect/OnRead` | `ZwIocpPipe.h:11-24` | 缺写完成回调 |
| `Write()` 用 `WriteFile(..., lpOverlapped=NULL)` + `int*` 当 `DWORD*` | `ZwIocpPipe.cpp:107-118` | 重叠句柄上不可用，必须补 `WriteAsync` |
| `Connect()` / `Read()` 共用同一个 `_ov` | `ZwIocpPipe.cpp:66, 93` | 并发读+写必须拆成两个 OVERLAPPED |
| `Open()` 固定 `GENERIC_ALL` + `FILE_SHARE_READ\|WRITE`，名字 `_stprintf` 进 `TCHAR[256]` | `ZwIocpPipe.cpp:4-26` | 客户端要 `GR\|GW` + share 0 + 完整名字，新增 `OpenClient()` |
| `Close()` 只 `CloseHandle`，不复位 `_file`、不 `CancelIoEx` | `ZwIocpPipe.cpp:120-126` | 需要修（否则 `IsOpen()` 常真、挂起 IO 泄漏） |
| `DeletePipe()` 直接 `delete`，不等 in-flight 完成 | `ZwIocpPipeManager.cpp:121-131` | 与完成回调竞争；改成"等 pending 归零再删" |
| `Create()` 是 `PIPE_TYPE_MESSAGE` + 16 KB buffer + NULL DACL | `ZwIocpPipe.cpp:28-47` | 本次不动；新增 `CreateByte()` 给测试用 |

### 1.3 客户端的线程与阻塞点（改造对象）

| 连接 | 现状线程 | 现状 IO |
|---|---|---|
| 请求/响应 | 无；`ExplorerModel` 每次状态轮询起一个 `std::thread`（`ExplorerModel.cpp:641`）调用阻塞的 `IndexState()`（`PrettyTextSrvClient.cpp:526`），启动时另起一个（`:322`）调用 `EnsureConnected()` | 阻塞 `writeFrame` + `readFrame`，`mtx_` 串行化；`IndexState` 无超时 |
| 变更流 | 专属线程 `th_`（`:194-201`）+ `Loop()`（`:205-257`） | 阻塞 `readFrame` 循环；`Stop()` 用 `CancelSynchronousIo` + 200×5 ms 轮询（`:260-282`） |

服务端管道是 `PIPE_TYPE_BYTE`（`pipe_server.cpp:253`）；USN 批次 payload 常态可达数百 KB（服务端一次 journal 读 1 MiB，`usn_reader.cpp:24`）。

---

## 2. 目标架构

### 2.1 分层与回调路由（**这张表就是实现契约**）

```
                     ZwCompletionPort（AppImpl.cpp:220 已启动，1 worker）
                        │  OnIoComplete(OVERLAPPED*, bytes)
                        │  （两个 handle 都注册在 ZwIocpPipeManager::Singleton()，按 ov->pipe 派发）
              ┌─────────┴──────────┐
   SrvRequestChannel      SrvStreamChannel          ← 帧状态机（§4.1）
              │                    │
     MSG_INDEX_STATE_ACK     MSG_USN_BATCH / MSG_INDEX_READY /
     MSG_HELLO_ACK           MSG_SUBSCRIBE_ACK / MSG_MAINTENANCE / MSG_ERROR
              │                    │
   ┌──────────┴────────┐   ┌───────┴──────────────┐
   │ 完成回调（调用者给） │   │ PostUITask（通知类）   │
   └───────────────────┘   │ PostSerialWorkerTask │（数据类）
                           └──────────────────────┘
```

> manager 粒度：产品路径**只用 `ZwIocpPipeManager::Singleton()`**（两条连接两个 handle，`_pipeItems` 按 handle 索引）；
> §7 的进程内假服务端用 `new ZwIocpPipeManager()`（构造函数是 public）另开一个实例，互不干扰。

| 帧 | 目的地 | 谁执行 |
|---|---|---|
| `MSG_HELLO_ACK` / `MSG_INDEX_STATE_ACK` | 对应请求的完成回调 | IOCP 线程里只 `notify`；回调体在投递方约定处执行 |
| `MSG_INDEX_READY` / `MSG_SUBSCRIBE_ACK` / `MSG_MAINTENANCE` | `TaskManager::PostUITask` | UI 线程（现状 `onResync`/`onMaintenance` 已经是这个语义：`ExplorerModel.cpp:414-421, 463-470`） |
| `MSG_USN_BATCH` | `TaskManager::PostSerialWorkerTask` | serial lane（decode + `ApplyDelta` + 已有的 `PostUITask` 重绘） |
| `MSG_ERROR` | `TaskManager::PostUITask` | UI 线程（报错 + 断开） |

**硬契约**：IOCP 回调里只允许 `memcpy` / 头部校验 / `Read()` 续挂 / `Post*Task` / `cv.notify`。
禁止：`ApplyDelta`、`decodeUsnBatch`（大批次几百 KB，挪到 serial lane 做）、文件 IO、`Sleep`、等锁 > 1 ms、`MessageBox`。
违反的后果不再是"卡住整进程的 IPC"（端口只有我们两个通道），而是"两条通道互相拖慢 + 状态栏 ACK 变慢"。

### 2.2 线程账本（这就是"减少线程数量"的兑现）

| 线程 | 改造前 | 改造后 |
|---|---|---|
| 全局 IOCP worker | 1（空转，无 handle） | 1（服务两条连接） |
| 变更流专属线程 `th_` | 1 | **0** |
| 状态轮询临时线程（每 5 s 一个） | 1/5 s | **0**（`IndexStateAsync`，见 §4.2） |
| 启动/连接线程（UAC + 首次扫描，一次性） | 1 | 1（保留：`ShellExecuteEx(runas)` 天然阻塞，`:322` 的 `std::thread` 不动） |
| serial lane（`TaskManager`） | 1（已在跑，`ApplyDelta` 在这里） | 1（不变，语义与现在的 stream 线程一致） |
| 请求超时轮询 | 无（会永久阻塞） | 0 线程：用 UI 侧 deadline（§4.2） |

净效果：**-2 个线程**（1 个常驻 + 每 5 s 一个），且取消从"200×5 ms 轮询"变成 `CancelIoEx` + 等 pending 归零。

---

## 3. PrettyUtils 的 diff（3 个文件，`ZwCompletionPort` 不动）

### 3.1 `ZwIocpPipe.h`：加了 op 类型 / 写回调 / 错误码

```diff
--- a/projects/PrettyUtils/base/io/ZwIocpPipe.h
+++ b/projects/PrettyUtils/base/io/ZwIocpPipe.h
 struct OverlappedPipe {
-  OVERLAPPED ov;
-  HANDLE pipe;
-  bool isReadOp;
-  char buffer[1];
+  OVERLAPPED    ov{};
+  HANDLE        pipe = INVALID_HANDLE_VALUE;
+  enum class Op { None, Connect, Read, Write } op = Op::None;
+  DWORD         error = 0;       // filled by the manager from GetOverlappedResult
+  uint32_t      capacity = 0;    // bytes available behind `buffer`
+  char          buffer[1];
 };
 
 class PRETTYTEXT_CLASS ZwIocpPipeClient
 {
 public:
-  virtual void OnConnect(OverlappedPipe *ov, bool success)       = 0;
-  virtual void OnDisConnect(OverlappedPipe *ov)                  = 0;
-  virtual void OnRead(OverlappedPipe *ov, void *buffer, intptr_t len) = 0;
+  virtual void OnConnect(OverlappedPipe *ov, bool success) {}
+  virtual void OnDisConnect(OverlappedPipe *ov, DWORD error) = 0;
+  virtual void OnRead(OverlappedPipe *ov, void *buffer, intptr_t len) = 0;
+  // Fired when a WriteAsync posted with this pipe completed. `len` is the number of
+  // bytes transferred; a non-zero `error` means the connection is gone.
+  virtual void OnWrite(OverlappedPipe *ov, intptr_t len, DWORD error) {}
 };
```

```diff
 class PRETTYTEXT_CLASS ZwIocpPipe
 {
 public:
   ZwIocpPipe(ZwIocpPipeClient *sink) : _sink(sink) {}
   ~ZwIocpPipe() { Close(); }
 
   BOOL Open(const TCHAR *szPipName, BOOL isFullName, int flags);   // legacy, keeps GENERIC_ALL
+  // Client-side open: least privilege (GR|GW), exclusive (share 0), overlapped,
+  // and the caller supplies the full L"\\\\.\\pipe\\<name>".
+  bool OpenClient(const std::wstring &fullName, DWORD *error);
   BOOL Create(const TCHAR *szPipName);
+  // Byte-mode instance for tests / future byte-mode subsystems. `overlapped` keeps the
+  // instance usable from the shared IOCP port (accept + read + write all async).
+  bool CreateByte(const std::wstring &fullName, int inBuf, int outBuf, bool overlapped);
   BOOL Disconnect();
   DWORD PeekNamedPipe();
   bool Connect();
-  bool Read();
-  int  Write(void *pBuf, int nSize);
+  // Posts one overlapped read of at most `want` bytes (clamped to the read buffer).
+  bool Read(int want = PIPE_BUFSIZE);
+  // Copies `len` bytes into the write overlapped buffer and posts WriteFile. One write
+  // may be in flight per pipe; the caller queues while WriteBusy().
+  bool WriteAsync(const void *data, int len);
+  bool WriteBusy() const { return _writeBusy.load(); }
+  DWORD LastError() const { return _lastError; }
   void Close();
@@
 private:
-  HANDLE _file = INVALID_HANDLE_VALUE;
+  HANDLE        _file = INVALID_HANDLE_VALUE;
   ZwIocpPipeClient *_sink = nullptr;
-  OverlappedPipe* _ov = nullptr;
-  std::future<int> _future;
+  OverlappedPipe   *_readOv = nullptr;    // was: one _ov shared with Connect()
+  OverlappedPipe   *_writeOv = nullptr;
+  std::atomic<bool> _writeBusy{ false };
+  DWORD            _lastError = 0;        // last Read()/WriteAsync() post failure
+  friend class ZwIocpPipeManager;        // clears _writeBusy on completion
 };
```

关键实现（`ZwIocpPipe.cpp`）：

```cpp
bool ZwIocpPipe::OpenClient(const std::wstring &fullName, DWORD *error)
{
  _file = ::CreateFileW(fullName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                        OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
  if (_file == INVALID_HANDLE_VALUE) { if (error) *error = ::GetLastError(); return false; }
  return true;    // 由 manager 负责 AddHandleObject
}

bool ZwIocpPipe::Read(int want)
{
  if (!IsOpen()) return false;
  if (_readOv == nullptr) {
    _readOv = (OverlappedPipe *)ZwCompletionPort::SingleInstance().MallocOverlappedObject(
        PIPE_BUFSIZE + (int)sizeof(OverlappedPipe));
    if (_readOv == nullptr) return false;
    _readOv->capacity = PIPE_BUFSIZE;
  }
  if (want <= 0 || want > (int)_readOv->capacity) want = (int)_readOv->capacity;

  _readOv->pipe = _file;
  _readOv->op   = OverlappedPipe::Op::Read;
  _readOv->ov.Offset = _readOv->ov.OffsetHigh = 0;
  if (::ReadFile(_file, _readOv->buffer, (DWORD)want, nullptr, &_readOv->ov)) return true;
  const DWORD e = ::GetLastError();
  if (e == ERROR_IO_PENDING) return true;
  _readOv->error = _lastError = e;
  return false;                 // 调用方（channel）按 OnDisConnect(e) 处理
}

bool ZwIocpPipe::WriteAsync(const void *data, int len)
{
  if (!IsOpen() || data == nullptr || len <= 0) return false;
  if (_writeBusy.exchange(true)) return false;               // caller queues
  if (_writeOv == nullptr || _writeOv->capacity < (uint32_t)len) {
    if (_writeOv) ZwCompletionPort::SingleInstance().FreeOverlappedObject(&_writeOv->ov);
    _writeOv = (OverlappedPipe *)ZwCompletionPort::SingleInstance().MallocOverlappedObject(
        (int)(sizeof(OverlappedPipe) + (size_t)len));
    if (_writeOv == nullptr) { _writeBusy.store(false); return false; }
    _writeOv->capacity = (uint32_t)len;
  }
  memcpy(_writeOv->buffer, data, (size_t)len);
  _writeOv->pipe = _file;
  _writeOv->op   = OverlappedPipe::Op::Write;
  _writeOv->ov.Offset = _writeOv->ov.OffsetHigh = 0;
  if (!::WriteFile(_file, _writeOv->buffer, (DWORD)len, nullptr, &_writeOv->ov) &&
      ::GetLastError() != ERROR_IO_PENDING) {
    _writeOv->error = _lastError = ::GetLastError();
    _writeBusy.store(false);
    return false;
  }
  return true;
}

void ZwIocpPipe::Close()      // was: only CloseHandle, _file never reset
{
  if (_file == INVALID_HANDLE_VALUE) return;
  ::CancelIoEx(_file, nullptr);         // 挂起的读/写以 ERROR_OPERATION_ABORTED 完成
  ::CloseHandle(_file);
  _file = INVALID_HANDLE_VALUE;
  _writeBusy.store(false);
  if (_readOv)  { ZwCompletionPort::SingleInstance().FreeOverlappedObject(&_readOv->ov);  _readOv = nullptr; }
  if (_writeOv) { ZwCompletionPort::SingleInstance().FreeOverlappedObject(&_writeOv->ov); _writeOv = nullptr; }
}
```

`CreateByte`（只给测试/将来用，属性与 `prettytext_srv` 一致，便于进程内假服务端）：

```cpp
bool ZwIocpPipe::CreateByte(const std::wstring &fullName, int inBuf, int outBuf, bool overlapped)
{
  const DWORD access = PIPE_ACCESS_DUPLEX | (overlapped ? FILE_FLAG_OVERLAPPED : 0);
  const DWORD mode   = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT;
  _file = ::CreateNamedPipeW(fullName.c_str(), access, mode, PIPE_UNLIMITED_INSTANCES,
                             (DWORD)inBuf, (DWORD)outBuf, 0, nullptr);
  return _file != INVALID_HANDLE_VALUE;
}
```

### 3.2 `ZwIocpPipeManager.h`：`OpenClient` + pending 计数

```diff
 class PRETTYTEXT_CLASS ZwIocpPipeManager : public CompletionObject
 {
 public:
     IMPL_SINGLE_INSTANCE(ZwIocpPipeManager);

 public:
   void OnIoComplete(OVERLAPPED *, intptr_t) override;
 
 public:
   ZwIocpPipe *Open(ZwIocpPipeClient *sink, const ZwStringW &pipeName);
   ZwIocpPipe *AsyncOpen(ZwIocpPipeClient *sink, const ZwStringW &pipeName, int timeout = 5000);
   ZwIocpPipe *Create(ZwIocpPipeClient *sink, const ZwStringW &pipeName);
+  // Client connection: GR|GW + share 0, overlapped, full pipe name, and a GetLastError
+  // out-parameter so the caller can log "pipe open failed (N)" like it does today.
+  ZwIocpPipe *OpenClient(ZwIocpPipeClient *sink, const std::wstring &fullName, DWORD *error);
+  // Server-side byte instance (tests only): lets an in-process fake service speak the real
+  // protocol without prettytext_srv.exe (§7). Uses its own manager instance (the constructor
+  // is public), not Singleton().
+  ZwIocpPipe *CreateByte(ZwIocpPipeClient *sink, const std::wstring &fullName, int inBuf, int outBuf);
+  // Cancels pending IO, waits until every in-flight completion was delivered, then
+  // closes the handle and frees the overlapped buffers. Must not be called from a sink
+  // callback.
   void DeletePipe(ZwIocpPipe *pipe);
 
 private:
   std::recursive_mutex  _pipiItemMutex;
   ZwCompletionPort *_iocpPort = nullptr;
   std::map<HANDLE, ZwIocpPipe *> _pipeItems;
+  std::map<HANDLE, int> _pending;              // in-flight ops per handle
+  std::condition_variable_any _idle;
 };
```

### 3.3 `ZwIocpPipeManager.cpp`：分发 + 顺序

```cpp
void ZwIocpPipeManager::OnIoComplete(OVERLAPPED *loverlapped, intptr_t size)
{
  if (loverlapped == nullptr) return;
  OverlappedPipe *ov = reinterpret_cast<OverlappedPipe *>(loverlapped);

  std::unique_lock<std::recursive_mutex> guard(_pipiItemMutex);
  auto it = _pipeItems.find(ov->pipe);
  if (it == _pipeItems.end()) {
    // 迟到的完成（与 DeletePipe 竞争）：缓冲由 pipe 对象拥有、在它的析构里归还，
    // 这里不能 Free，否则会与 dtor 双释放。
    return;
  }
  ZwIocpPipe       *pipe = it->second;
  ZwIocpPipeClient *sink = pipe->GetSink();

  DWORD got = 0;
  if (!::GetOverlappedResult(ov->pipe, &loverlapped->ov, &got, FALSE)) ov->error = ::GetLastError();
  else                                                                ov->error = 0;
  if (auto p = _pending.find(ov->pipe); p != _pending.end() && p->second > 0) --p->second;

  switch (ov->op) {
    case OverlappedPipe::Op::Connect: sink->OnConnect(ov, ov->error == 0); break;
    case OverlappedPipe::Op::Read:
      if (size > 0 && ov->error == 0) sink->OnRead(ov, ov->buffer, size);
      else                            sink->OnDisConnect(ov, ov->error ? ov->error : ERROR_BROKEN_PIPE);
      break;
    case OverlappedPipe::Op::Write:
      pipe->_writeBusy.store(false);
      sink->OnWrite(ov, size, ov->error);
      break;
    default: break;
  }
  _idle.notify_all();
}
```

```cpp
ZwIocpPipe *ZwIocpPipeManager::OpenClient(ZwIocpPipeClient *sink, const std::wstring &fullName,
                                          DWORD *error)
{
  ZwIocpPipe *pipe = new ZwIocpPipe(sink);
  if (!pipe->OpenClient(fullName, error)) { delete pipe; return nullptr; }
  if (!_iocpPort->AddHandleObject(pipe->GetHandle(), this)) {
    if (error) *error = ::GetLastError();
    delete pipe;
    return nullptr;
  }
  std::lock_guard<std::recursive_mutex> guard(_pipiItemMutex);
  _pipeItems[pipe->GetHandle()] = pipe;
  return pipe;
}

void ZwIocpPipeManager::DeletePipe(ZwIocpPipe *pipe)
{
  if (pipe == nullptr) return;
  HANDLE h = pipe->GetHandle();
  {
    std::unique_lock<std::recursive_mutex> guard(_pipiItemMutex);
    if (_pipeItems.find(h) == _pipeItems.end()) {
      // 句柄已被 ZwIocpPipe::Close() 关闭（或从未注册）：按对象指针找到它，仍然释放内存
      h = INVALID_HANDLE_VALUE;
      for (auto it = _pipeItems.begin(); it != _pipeItems.end(); ++it) {
        if (it->second == pipe) { h = it->first; break; }
      }
      if (h == INVALID_HANDLE_VALUE) { delete pipe; return; }
    }
  }
  ::CancelIoEx(h, nullptr);
  // 正在 listen 的实例（挂起的 ConnectNamedPipe）取消后不会出完成包（npfs 要等实例状态变化），
  // 所以它不等，直接放弃缓冲；其他操作分片轮询（worker 可能等中途退出）。
  const bool pendingConnect = pipe->_readOv != nullptr &&
                              OverlappedPipe::Op::Connect == pipe->_readOv->op;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(pendingConnect ? 0 : 250);
  bool drained = pipe->_inFlight.load() == 0;
  {
    std::unique_lock<std::recursive_mutex> guard(_pipiItemMutex);
    while (!drained) {
      if (!_iocpPort->IsWorkerRunning()) break;          // 完成不会再来了，直接放弃缓冲
      const auto left = deadline - std::chrono::steady_clock::now();
      if (left <= 0ms) break;                            // 完成包迟迟不来：上限 250 ms
      _idle.wait_for(guard, std::min(left, 10ms), [&] { return pipe->_inFlight.load() == 0; });
      drained = pipe->_inFlight.load() == 0;
    }
    if (!drained) {
      LOG(INFO) << "iocp pipe: in-flight operation did not complete; abandoning buffers";
      pipe->AbandonOverlaps();
    }
    _pipeItems.erase(h);
  }
  delete pipe;                    // dtor: CloseHandle + 归还读/写 overlapped 缓冲
}
```

> `_pending` 实际实现为 **`ZwIocpPipe::_inFlight`**（原子计数，manager 是它的 friend）：`Read()`/`WriteAsync()`/
> `Connect()` post 成功后自增，`OnIoComplete` 里自减；`DeletePipe` 等它归零。不需要额外的记账回调。

---

## 4. 客户端改造（GUI-only）

新增 `explorer/SrvIocpChannel.{h,cpp}`（约 320 行）；`PrettyTextSrvClient.{h,cpp}` 换内部实现。

### 4.1 `SrvIocpChannel`：按帧长驱动读（替代"累积字节流 + 切帧"）

```cpp
class SrvIocpChannel : public std::enable_shared_from_this<SrvIocpChannel>,
                       public ZwIocpPipeClient
{
public:
  using FrameFn = std::function<void(const FrameHeader &, std::vector<u8> payload)>;

  ~SrvIocpChannel() override { Close(); }

  bool Open(ZwIocpPipeManager &mgr, const std::wstring &pipeName, DWORD *err);
  void Close();                                   // CancelIoEx + DeletePipe（ms 级，幂等）
  bool active() const { return _active.load(); }
  bool Send(u16 type, u32 reqId, const void *payload, u32 len);   // 入写队列，非阻塞
  DWORD lastError() const { return _error.load(); }

protected:
  void SetFrameHandler(FrameFn fn) { _onFrame = std::move(fn); }
  virtual void OnOpened() {}                      // 首帧入队（HELLO / SUBSCRIBE）
  virtual void OnClosed(DWORD error) {}

  void OnDisConnect(OverlappedPipe *, DWORD error) override;
  void OnRead(OverlappedPipe *, void *buffer, intptr_t len) override;
  void OnWrite(OverlappedPipe *, intptr_t len, DWORD error) override;

private:
  void Fail(DWORD error);                         // 记错 + CancelIoEx + DeletePipe（异步收尾）
  void PumpWrites();                              // 一次一帧 in-flight；完成后发下一帧
  void StartRead();

  ZwIocpPipeManager *_mgr = nullptr;
  ZwIocpPipe        *_pipe = nullptr;

  enum class Phase { Header, Payload } _phase = Phase::Header;
  FrameHeader     _hdr{};
  std::vector<u8> _buf = std::vector<u8>(sizeof(FrameHeader));   // 定长；载荷帧一次 resize
  size_t          _have = 0;

  std::vector<u8> _out;                            // 已拼好的待发帧（小，几十~几百字节）
  size_t          _outSent = 0;
  std::mutex      _outMutex;                       // Send() 来自任意线程
  std::atomic<bool>  _active{ false };
  std::atomic<DWORD> _error{ 0 };
  FrameFn         _onFrame;
};
```

读状态机（**没有累积缓冲、没有 memmove、无 64K 假设**）：

```cpp
void SrvIocpChannel::OnRead(OverlappedPipe *, void *p, intptr_t n)
{
  memcpy(_buf.data() + _have, p, (size_t)n);
  _have += (size_t)n;

  if (_phase == Phase::Header) {
    if (_have < sizeof(FrameHeader)) { StartRead(); return; }        // 头还没凑齐
    memcpy(&_hdr, _buf.data(), sizeof(_hdr));
    if (_hdr.magic != kMagic || _hdr.version != kProtoVer || _hdr.payloadLen > kMaxPayload) {
      Fail(ERROR_INVALID_DATA);
      return;
    }
    _buf.resize(sizeof(FrameHeader) + _hdr.payloadLen);
    _have  = sizeof(FrameHeader);
    _phase = Phase::Payload;
  }
  if (_have < _buf.size()) { StartRead(); return; }                  // byte 管道短读：续读剩余
  _onFrame(_hdr, std::move(_buf));                                   // 迁移缓冲区
  _buf.assign(sizeof(FrameHeader), 0);
  _have = 0;
  _phase = Phase::Header;
  StartRead();
}

void SrvIocpChannel::StartRead()
{
  if (!_active.load()) return;
  const int want = (int)(_buf.size() - _have);           // 只读"还差的那部分"
  if (!_pipe->Read(want)) Fail(_pipe->LastError());      // 由 OnDisConnect 统一处理
}
```

`PumpWrites`（叠加 `MSG_CLIENT_FOREGROUND` 合并）：

```cpp
void SrvIocpChannel::OnWrite(OverlappedPipe *, intptr_t len, DWORD error)
{
  if (error) { Fail(error); return; }
  { std::lock_guard<std::mutex> lk(_outMutex); _outSent += (size_t)len; }
  PumpWrites();
}

void SrvIocpChannel::PumpWrites()
{
  std::lock_guard<std::mutex> lk(_outMutex);
  while (_outSent < _out.size()) {
    const size_t remain = _out.size() - _outSent;
    if (!_pipe->WriteAsync(_out.data() + _outSent, (int)remain)) return;  // 一个 in-flight
    return;                                                              // 等 OnWrite 再续
  }
  _out.clear();
  _outSent = 0;
}
```

> 注意 byte 管道下 `WriteFile` 的**整帧一次提交**仍然成立：帧都很小（HELLO ~300 B、SUBSCRIBE、`INDEX_STATE` 0 B、
> `FOREGROUND` 4 B），不会像服务端那样需要拆分；`WriteAsync` 内部已把整帧放到一个 buffer 里。

### 4.2 `SrvRequestChannel`：改成**异步**（这是"少一个线程"的关键）

```cpp
class SrvRequestChannel : public SrvIocpChannel
{
public:
  using ReplyFn = std::function<void(bool ok, uint64_t gen, bool ready, std::string err)>;

  // Blocking on purpose: called from the one-shot launch thread only (UAC + first scan).
  bool Connect(int timeoutMs, std::string &err);

  // Non-blocking probe: the reply is delivered on the calling thread's task queue
  // (ExplorerModel passes a UI post). Only one probe may be in flight.
  bool IndexStateAsync(ReplyFn onReply);
  bool ProbeInFlight() const { return _probeInFlight.load(); }
  void AbandonProbe(const char *reason);          // UI-side deadline / teardown

  void SetForeground(bool fg);                    // 入写队列；同类型帧合并
  void SetReadyCallback(std::function<void(bool)> cb) { _onReady = std::move(cb); }

private:
  void OnFrame(const FrameHeader &, std::vector<u8>) override;

  std::mutex              _m;
  std::condition_variable _cv;                    // Connect() 的 ACK 等待
  u32                     _nextReq = 1;
  u32                     _helloReq = 0;
  bool                    _helloDone = false;
  ReplyFn                 _probe;
  std::atomic<bool>       _probeInFlight{ false };
  std::atomic<bool>       _pendingForeground{ false };
  std::function<void(bool)> _onReady;
};
```

```cpp
bool SrvRequestChannel::IndexStateAsync(ReplyFn onReply)
{
  if (!active()) return false;
  if (_probeInFlight.exchange(true)) return false;      // 已有一个在飞
  u32 req;
  {
    std::lock_guard<std::mutex> lk(_m);
    req    = _nextReq++;
    _probe = std::move(onReply);
  }
  if (!Send(MSG_INDEX_STATE, req, nullptr, 0)) {
    _probeInFlight.store(false);
    return false;
  }
  return true;
}

void SrvRequestChannel::OnFrame(const FrameHeader &h, std::vector<u8> payload)
{
  if (h.type == MSG_HELLO_ACK || h.type == MSG_INDEX_STATE_ACK || h.type == MSG_ERROR) {
    Reader r(payload.data(), payload.size());
    if (h.type == MSG_HELLO_ACK) {
      r.u32_();                                   // server version
      const bool ready = r.u32_() == State_Ready;
      { std::lock_guard<std::mutex> lk(_m); _helloDone = true; }
      _cv.notify_all();
      if (_onReady) _onReady(ready);
      return;
    }
    ReplyFn cb;
    { std::lock_guard<std::mutex> lk(_m); cb = std::move(_probe); }
    _probeInFlight.store(false);
    if (!cb) return;                              // abandoned (timeout)
    if (h.type == MSG_ERROR) { cb(false, 0, false, "server error"); return; }
    const uint64_t gen   = r.u64_();
    const bool     ready = r.remain() >= 4 && r.u32_() != 0;   // 兼容老服务端
    cb(true, gen, ready, {});                     // ← 调用方在这里 PostUITask（若需要）
    return;
  }
  /* 其它类型忽略 */
}
```

超时由 **UI 侧 deadline** 兜底（不新增定时线程）：`PollServiceStatus` 发探测时记 `_probeTick`，下一次轮询
（5 s 后）若 `ProbeInFlight()` 且已超过 `kProbeTimeoutMs`，就 `AbandonProbe()` + `Close()` 自愈。
现状的 `ReadFrame` 是**无限等待**，这里变成"最多 5~10 s 后连接被重建"。

### 4.3 `SrvStreamChannel`：帧分发 → Task，专属线程消失

```cpp
void SrvStreamChannel::OnFrame(const FrameHeader &h, std::vector<u8> payload)
{
  switch (h.type) {
    case MSG_USN_BATCH:
      // IOCP 线程只搬字节：把 payload 交给 serial lane，decode/ApplyDelta 都在那里做。
      TaskManager::Singleton().PostSerialWorkerTask(
          [self = weak_from_this(), payload = std::move(payload)]() mutable {
            if (auto p = self.lock()) p->ApplyBatch(std::move(payload));
          });
      return;
    case MSG_INDEX_READY:
      TaskManager::Singleton().PostUITask([self = weak_from_this()] {
        if (auto p = self.lock()) p->OnResync(1);
      });
      return;
    case MSG_SUBSCRIBE_ACK: {
      const u32 mask = DecodeSubscribeAck(payload.data(), payload.size());
      if (!mask) return;
      TaskManager::Singleton().PostUITask([self = weak_from_this(), mask] {
        if (auto p = self.lock()) p->OnResync(mask);
      });
      return;
    }
    case MSG_MAINTENANCE: {
      const u32 hold = decodeMaintenance(payload.data(), payload.size());
      TaskManager::Singleton().PostUITask([self = weak_from_this(), hold] {
        if (auto p = self.lock()) p->OnMaintenance(hold);   // 之后 Close()
      });
      return;
    }
    case MSG_ERROR:
      TaskManager::Singleton().PostUITask([self = weak_from_this()] {
        if (auto p = self.lock()) p->Fail(ERROR_INVALID_DATA);
      });
      return;
    default: return;
  }
}
```

**为什么用 `PostSerialWorkerTask` 而不是 `PostWorkerTask`（并行池）**：
`LocalIndexProvider::ApplyDelta` 改的是索引与结果集缓存，现在的实现假设"同一时刻只有一个 stream 线程在应用批次"
（`ExplorerModel.cpp:425-458` 的注释与 `_changeSeq` 语义都建立在这个前提上）。serial lane 是 **1 线程 FIFO、
永不与其它 backend 任务并发**（`BackendTask.h:14-17`），与现在的专属线程语义完全等价；并行池会破坏顺序并需要
给索引加锁 —— 那是另一项工作。

### 4.4 `PrettyTextSrvClient` 对外 API 变化

| 现 API | 新实现 | 说明 |
|---|---|---|
| `EnsureConnected(timeoutMs)` | `req_.Connect(timeoutMs)` + 必要时启动服务（`StartService` 不变） | 唯一保留的阻塞调用；有硬超时；只跑在启动线程 |
| `IndexState(uint64_t&)` **阻塞** | `bool IndexStateAsync(std::function<void(bool ok, uint64_t gen, bool ready, std::string err)>)` | 调用方 `PollServiceStatus` 不再 `std::thread` |
| `IndexState(uint64_t&)`（保留） | 测试/兼容用：`IndexStateAsync` + `cv` 等 5 s | 产品路径不用 |
| `SetForeground(bool)` | `req_.SetForeground` | 仍然非阻塞（现在可以删掉 `try_to_lock` 折中） |
| `StartChangeStream(...)` | `stream_.Start(...)`：`OpenClient` + 首发 `Read()` + 队列 HELLO/SUBSCRIBE | 立即返回，无 `std::thread` |
| `StopChangeStream()` | `stream_.Close()` → `CancelIoEx + DeletePipe` | UI 阻塞从 ≤1 s 降到 ms 级 |
| `ChangeStreamActive()` | `stream_.active()` | 原子 |
| `ServiceReady()` | `_onReady` 回调写入 | 语义不变 |
| `SuspendForMaintenance(s)` | `req_.Close(); stream_.Close();`（**在 `mtx_` 下**） | 顺带修掉现在不持锁 `CloseHandle` 的跨线程竞争 |
| `lastError()` | `req_.lastError()`（`GetLastError` 数值 + 对端断开码） | 诊断不退化 |

删除：`TryOpen` / `SendHello` / `FlushForegroundLocked` / `std::thread th_` / `Loop` / `CancelSynchronousIo` 轮询
（`PrettyTextSrvClient.cpp:205-282, 314-358, 510-524`，约 130 行）。

### 4.5 `ExplorerModel` 需要的改动（3 处）

1. `PollServiceStatus()`（`:620`）：把 `std::thread([this, srv]{ ... })` 整段换成
   ```cpp
   // IndexStateAsync 的回调跑在 IOCP 线程：先 PostUITask 再用 UI 状态
   if (srv->IndexStateAsync([this, weak](bool ok, uint64_t gen, bool ready, std::string) {
         TaskManager::Singleton().PostUITask([this, weak, ok, gen, ready] {
           if (weak.WasInvalidated()) return;
           /* 原来的 PostUITask 体：PublishServiceStatus / ReleaseIndex / EnsureIndexLoaded / 重订阅 */
         });
       })) { _probeTick = ::GetTickCount64(); }
   else if (srv->ProbeInFlight() && ::GetTickCount64() - _probeTick > kProbeTimeoutMs) {
         srv->AbandonProbe("probe timed out");   // 自愈：下次轮询重连
   }
   ```
2. `StartChangeStream()`（`:392`）：`onResync`/`onMaintenance` 两个 lambda 现在由 channel 通过 `PostUITask`
   调用，所以去掉里面多余的 `PostUITask` 包装（可选；不去掉也正确，只是多一次 hop）。
   `onChanges` **完全不变**（它本来就是"worker 上 ApplyDelta + 自己 PostUITask"）。
3. `EnsureServiceAsync()`（`:322`）：不动（还是那个一次性线程，因为 `ShellExecuteEx(runas)` + 首次扫描 ~20 s）。

### 4.6 关闭/取消时序

```
StopChangeStream (UI)                    IOCP worker
────────────────────                     ───────────
stream_.Close()
  ├ CancelIoEx(h, nullptr)  ────────────▶ OnDisConnect(ERROR_OPERATION_ABORTED)
  │                                        ├ _active = false（不再续挂 Read）
  │                                        └ 回调里不再 Post 新任务
  └ DeletePipe(h)
      ├ CancelIoEx（幂等）
      ├ 等 _pending[h] == 0  ◀───────────── _idle.notify_all()
      └ CloseHandle + 归还读/写 overlapped
返回（无 join、无 sleep 轮询、无 200×5 ms）
```

---

## 5. 全局 IOCP 生命周期：**本次不改**

| 项 | 现状 | 本次 |
|---|---|---|
| 启动 | `AppImpl::Init(view*)` → `ZwCompletionPort::SingleInstance().RunAsyn()`（`AppImpl.cpp:220`） | 不动 |
| worker 数 | 1（`createIoCompletionPort(..., 1)`） | 不动（回调只搬字节，1 个够） |
| 停止 | `exitApp` 置位后 loop 退出；`Close()`/join 在单例静态析构 | 不动（`IsWorkerRunning()` 让 `DeletePipe` 在 worker 已退出时不再空等 1 s） |
| 端口上已有 handle | 0 | 本次 attach 2 个（两条连接），进程退出前由 client 析构 `DeletePipe` 摘掉 |

**为什么不再做"每通道独立端口"**：本次回调不许阻塞（§2.1），两条通道共用一个 worker 足够；
独立端口要引入新类 + 新生命周期钩子，收益为零、风险非零（附录 B）。

**残留风险（记录，不在本次修）**：`exitApp` 与 `Close()` 的次序仍由静态析构决定。
`DeletePipe` 分片轮询 `ZwCompletionPort::IsWorkerRunning()`：worker 一旦退出就放弃缓冲；
完成包若始终不来，上限也只有 250 ms，退出不再卡 1 s。如果将来要收掉，最小改法是给 `ZwCompletionPort` 加 `Stop()` 并在 `main.cpp` 的
`_app->run()` 返回后调用；本次不动，避免把生命周期改造混进功能改造。

---

## 6. 分步落地（4 个 PR，全部 GUI 侧）

| PR | 内容 | 验收 |
|---|---|---|
| **PR1** | `ZwIocpPipe`/`ZwIocpPipeManager` 按 §3 改（`Op`/`OnWrite`/`error`/读写信道分离/`OpenClient`/`WriteAsync`/`CreateByte`/`Close`/pending/`DeletePipe`）；`ZwCompletionPort` **不动** | 新增 gtest：`CreateByte` 假服务端 + 两条连接互发 1000 帧（含 1 B / 16 KB / 300 KB payload、按 1/3/7/16384 字节切片写）全部被正确重组；`DeletePipe` 与挂起读并发 1000 次不崩；`_ov` 分配/归还计数相等 |
| **PR2** | `SrvIocpChannel` / `SrvRequestChannel` / `SrvStreamChannel`；`PrettyTextSrvClient` 双实现并存，开关 `PRETTYTEXT_SRV_USE_IOCP`（默认 0） | 开关两态行为一致：状态栏 gen、搜索、变更实时刷新、maintenance step-aside、杀服务自愈 |
| **PR3** | 开关默认 1；删旧路径（`TryOpen`/`SendHello`/`Loop`/`th_`/`CancelSynchronousIo`）；`ExplorerModel::PollServiceStatus` 改 `IndexStateAsync`（少一个线程） | `StartChangeStream→StopChangeStream` < 50 ms；`PollServiceStatus` 不再创建线程（日志断言）；空闲时进程线程数 -2 |
| **PR4** | 清理与文档：`ZwNamePipe*` 标 deprecated（可选）、`IOCP_DESIGN.md` 更新、日志字段补齐 | 静态检查 + 一次完整回归 |

---

## 7. 测试计划（**不需要 `prettytext_srv.exe`**）

用 `CreateByte(fullName, 64<<10, 64<<10, /*overlapped=*/true)` 在 gtest 进程内起一个假服务端
（同一个全局 IOCP 端口，`ZwIocpPipe::Connect()` + `Read()`/`WriteAsync()`），客户端用真实 `SrvIocpChannel`：

1. **帧边界**：服务端把一帧按 `{1,3,7,16384,16384+1}` 字节分多次 `WriteAsync` → 客户端状态机仍还原出完整帧
   （这是 byte 管道的关键用例，替代上一版"MESSAGE 模式免掉重组"的论证）。
2. **跨块大帧**：`MSG_USN_BATCH` payload 用 64 KB / 300 KB / 1 MB 三档（真实批次上限来自服务端 1 MiB journal 读）。
3. **坏帧**：magic/version 错、`payloadLen > kMaxPayload` → `Close(ERROR_INVALID_DATA)`，`active()==false`。
4. **写队列**：并发 100 次 `Send` + 1 次/秒 `SetForeground` → 服务端收到的帧完整、顺序与 `requestId` 单调一致；
   `FOREGROUND` 被合并（服务端统计数量少于调用次数）。
5. **取消/关闭**：挂起读时 `Close()` → `OnDisConnect(ERROR_OPERATION_ABORTED)`，整体 < 50 ms。
6. **请求超时**：服务端不回 `INDEX_STATE_ACK` → UI 侧 deadline 触发 `AbandonProbe` → 下一次探测成功（连接已重建）。
7. **顺序性**：连续 200 个 `MSG_USN_BATCH` → serial lane 内的 `ApplyDelta` 调用顺序与到达顺序一致（用序号断言）。
8. **隔离性**：假服务端在回调里 `Sleep(200)` → 验证请求通道的 ACK 会被延迟但不丢（确认 1 worker 的上限，作为文档依据）。

---

## 8. 风险与缓解

| 风险 | 影响 | 缓解 |
|---|---|---|
| 共用 1 个 IOCP worker | 一个慢回调拖慢两条通道 | §2.1 硬契约 + 大工作量（decode/ApplyDelta）已在 serial lane；§7 用例 8 量化 |
| `DeletePipe` 与完成回调竞争 | 崩溃 / 双释放 | `_pending` 计数 + `_idle` 等归零；`_ov` 只在 pipe 析构里归还 |
| `OnDisConnect` 签名变更 | 编译错误 | 仓库内只有 `test/CommonTest` 一个实现者；PR1 一次改完 |
| `_probeInFlight` 卡死（ACK 丢失） | 状态栏停在旧值 | UI 侧 deadline + `AbandonProbe` + `Close()` 自愈 |
| 帧缓冲区随 `payloadLen` resize | 病态服务端导致大分配 | `kMaxPayload` 校验先于 resize（与现在 `readFrame` 等价） |
| serial lane 与 `Reload` 的相对顺序 | `ApplyDelta` 落在已卸载索引上 | 现有保护：`ApplyDelta` 返回 false（槽位不存在）、`_maintenanceEpoch`（`ExplorerModel.cpp:620-705`）；PR3 复核 |
| 全局端口生命周期未收口 | 退出期次序风险（**既有问题**） | 记录在 §5，独立小修，不混入本次 |

---

## 9. 未决问题

1. **`_pending` 计数的记账点**：由 `ZwIocpPipe` post 成功后回调 manager（推荐，改动 1 行接口），还是 manager
   包一层 `Read/WriteAsync` 包装？前者更省事，后者更内聚。
2. **`Read(int want)` 是否要暴露**：客户端状态机需要"只读还差的字节数"，所以需要；但 `want` 会被 clamp 到
   读缓冲（16 KB），是否把 `PIPE_BUFSIZE` 提到 64 KB 以减少完成次数（每实例多 48 KB 内核缓冲）？
3. **`IndexState` 保留阻塞版本**：仅供测试/兼容（5 s cv）。是否需要，还是测试也走 async？
4. **`MSG_USN_BATCH` 的 decode 位置**：本设计在 serial lane 做（IOCP 线程只搬字节）。若批次小于 64 KB，
   也可以直接在 IOCP 线程 decode 以减少一次队列跳转——是否需要这种快路径？（建议先不做，保持单一策略）
5. **假服务端归属**：放在 `projects/gtest_cases`（现有测试工程）还是 `test/CommonTest`？后者才有
   `ZwCompletionPort::RunAsyn()` 的现成用法。

---

## 附录 A：为什么不做 `PIPE_TYPE_MESSAGE` + 64K（决策依据）

1. 客户端那个"切帧"状态机只占整个 B′ 方案的 ~50 行；消息模式省到 ~20 行，但要多一条
   `SetNamedPipeHandleState(PIPE_READMODE_MESSAGE)` 的兼容回退（老 byte 服务端会 `ERROR_INVALID_PARAMETER`），省下的又还回去一半。
2. 服务端一次 journal 读 1 MiB（`usn_reader.cpp:24`）→ `MSG_USN_BATCH` payload 常态 > 64 KB → 必须让服务端拆批，
   而"不改服务端"是本次的硬约束（决策 1）。
3. 消息模式下"读缓冲 < 消息"会得到 `ERROR_MORE_DATA`，所以"一次读 = 一帧"是**有条件的**，防御循环照写。
4. 结论：byte 模式 + "先读 16 B 头、再读 payloadLen"的状态机，**内存有界、无 memmove、不需服务端配合、不设 64K 上限**。

## 附录 B：为什么不做"每通道独立 IOCP 端口"（被否方案）

- 上一版为解决"全局 1 线程被慢回调拖死"引入了新类 `ZwIocpPort` + `IocpRuntime` + 退出序列改造（~150 行 diff）。
- 本次的回调被约束成"搬字节 + PostTask"（§2.1），慢操作全部在 serial lane / UI，端口 1 线程足够；
  复用 `AppImpl.cpp:220` 已经启动的端口，省掉新类、新启动点和新的退出顺序问题。
- 保留的退路：若将来真出现慢回调，`ZwCompletionPort::RunAsyn(int threads)` 的 10 行扩展即可（`CreateIoCompletionPort`
  的 `numberOfConcurrentThreads` + N 个线程），不需要重构分层。
