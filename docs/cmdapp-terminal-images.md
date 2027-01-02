# CmdApp 终端图像显示：现状与待补齐清单

> 本文记录为「以后在 CmdApp 中显示终端图像（Sixel / Kitty graphics 等）」所做的差距分析。行号以写作时为准。涉及两个仓库：`d:/work/prettytext`（宿主）与 `d:/work/contour`（`terminal.dll`），以及 `d:/work/console/corehost`（进程内 ConPTY 后端）。

## 0. 结论先行

**CmdApp 的画面不是 corehost 渲染的，而是 `terminal.dll`（contour fork）序列化出来的文本帧。** corehost 已有的 `libuisixel` 解码、`libvtstate::apply_image` 和 D3D12 图像渲染只服务于 corehost 自己的 GUI（corehostw），不会在 CmdApp 中生效。

要让 CmdApp 显示图像，主战场在：

1. `d:/work/contour/src/termdll`：把 `vtbackend` 的 `ImageFragment` 经由帧序列化协议送到宿主；
2. `d:/work/prettytext` 的 `CmdApp` / `CmdBuffer` / GDI 绘制层：保存图像生命周期并用 `AlphaBlend` 绘制到终端单元格上。

corehost 侧基本不需要改动。最小可行范围是**只支持 Sixel**。

## 1. 当前数据流

```
shell
  -> PTY 后端（conpty_inproc.dll = corehost 进程内 ConPTY，或其它后端）
  -> 原始 VT 字节透传给外层终端
       corehost: libconsole/vt_output_processor.hpp:93 apply_image()
                 libcorepty/terminal_sink.hpp:79 append_application_vt()
  -> terminal.dll (contour vtbackend) 解析 VT，生成每 cell 的 ImageFragment
  -> FrameSerializer 只序列化文本行 + 颜色 run
  -> ITerminalClient::OnBufferOutput(data, len)
  -> CmdApp::OnBufferOutput (CmdApp.cpp:609) 写入 _blockBuffer，5ms 节流
  -> CmdApp::OnRecvConsoleData (CmdApp.cpp:803) 解析 ChangeBufferHeader + 变更行
  -> CmdBuffer::AddBufferLine
  -> ZwTextLogic::DrawRegion / LineDrawer::PaintLineToScreen（GDI HDC + ExtTextOut）
```

关键断点：`FrameSerializer` 完全没有读取 `CellProxy::imageFragment()`，图像在序列化阶段就被丢弃。

## 2. 已经具备、无需重做的基础

| 能力 | 位置 | 说明 |
| --- | --- | --- |
| Sixel 解析与栅格化 | `contour/src/vtbackend/SixelParser.cpp`、`Screen.cpp:2309` `sixelImage()` | 已能把 Sixel 转成 RGBA 图像 |
| 每单元格图像片段 | `contour/src/vtbackend/CellProxy.h:257` `setImageFragment()`、`Image.h:200` `ImageFragment` | 已支持按 cell 存 fragment 与 offset/layer |
| GIP 图像协议 | `contour/src/vtbackend/Functions.h:734`、`Screen.cpp:4865` | contour 自家 DCS `!g` 协议 |
| DA1 能力声明 | `contour/src/vtbackend/Screen.cpp:1271-1275` | 已包含 `DeviceAttributes::SixelGraphics`，`chafa`/`viu` 能探测到 Sixel |
| 图像尺寸上限 | `contour/src/vtbackend/Settings.h:48-49` | `maxImageSize = 800x600`，`maxImageRegisterCount = 256` |
| RGBA → HBITMAP | `prettytext/projects/editor/EditorApp/editor/global/TaskbarBadge.cpp:147` | 32 位 top-down `CreateDIBSection` 的可复用写法 |

注意：contour **没有实现 Kitty graphics**（`\x1b_G` APC），只有 Kitty keyboard（`Screen.cpp:4779`）。

## 3. 待补齐清单

### 3.1 帧序列化协议（核心缺口）

文件：`d:/work/contour/src/termdll/Serializer.h`、`Serializer.cpp`

现有 `OnBufferOutput` wire format（`Serializer.h:8-31`）：

```
ChangeBufferHeader
uint32_t changedLineCount
// 每行: number, attri, lineLength, text[lineLength], gcCount, gcInfo[], runCount, runs[]
```

需要扩展：

- 增加图像段：image id / generation、像素宽高、RGBA 数据（整图或增量 tile）、每 cell 的 fragment offset 与 layer；
- 把图像状态纳入 `_rowHashes` / `_rowRevisions` 脏检查，否则图像变化不会触发重发；
- 定义图像释放/失效语义（清屏、alt buffer 切换、滚动淘汰时发释放记录）；
- 协议需带版本号或保留字段，兼容只认旧格式的消费方（序列化单测会用到）。

### 3.2 客户端接口与解包

文件：`d:/work/contour/src/termdll/ITerminal.h`、`d:/work/prettytext/projects/editor/EditorApp/editor/app/cmd/CmdApp.cpp:803`

- `ITerminalClient::OnBufferOutput` 目前只投递字节块；可扩展帧头，或新增 `OnImageUpload` / `OnImageRelease` 回调（需与 `OnBufferOutput` 的顺序一致）；
- `CmdApp::OnRecvConsoleData` 当前按 `sizeof(ChangeBufferHeader)` + 固定行记录循环解析，需增加图像段解析，并维持 UI 线程 marshaling（`OnBufferOutput` → `PostUITask`）。

### 3.3 CmdBuffer 的图像生命周期

文件：`prettytext/projects/editor/EditorApp/editor/app/cmd/CmdBuffer.h` / `.cpp`

仿照现有 `GetLineExtAttri` 的按行扩展属性表，增加行号 → image-fragment 引用映射，并同步处理：

- `_evictedLines` / `_clearLines` / `CompactFromLine` / `RemoveLineExtAttriRange` 时的行号偏移与图像释放；
- 滚动回滚、resize/reflow、alt buffer 切换；
- 引用计数与位图/内存回收，避免长会话泄漏。

### 3.4 GDI 绘制层

文件：`prettytext/projects/editor/EditorApp/editor/logic/ZwTextLogic.cpp:60`、`editor/draw/LineDrawer.cpp:246`

CmdApp 文本绘制走 `HDC` + `ExtTextOut`，**不是** Elements 的 `ctx.canvas.DrawImage`（后者只用于 `yoga_tab.cpp:195` 的页签图标）。

需要：

- 把 RGBA 转成 top-down `DIBSection`，用 `AlphaBlend` / `BitBlt` 画到对应单元格矩形（列宽来自 `_editorModel->GetColumnWidth()`，行高来自字号）；
- z-order：背景之上、文字/光标/选区之下；
- 图像覆盖的 cell 抑制文字占位绘制（否则空格会覆盖图像或出现乱码）；
- 只绘制可视行，配合 `_editorView->GetVScrollPos()` 与局部重绘。

### 3.5 交互与边界

- 选区/复制/鼠标点击/光标是否跳过图像 cell；
- scrollback 中的图像淘汰策略（最容易造成内存增长的地方）；
- DPI 与字号变化时的图像缩放；
- 同时存在多层图像（layer=Replace vs Underlay）时的叠加顺序。

### 3.6 协议能力对齐

- **Kitty graphics**：contour 未实现。若目标工具默认发 `\x1b_G`，需要在 contour 补 APC 解析与放置，或明确只支持 Sixel（DA1 仅声明 Sixel，多数工具会回退到 Sixel）。
- **DA1 应答**：corehost 本地 `append_device_attributes_response` 为 `ESC[?1;2c`（`d:/work/console/corehost/libvtstate/control.hpp:397`），不声明 Sixel；ConPTY 模式下查询会转发给外层 `terminal.dll`，其 DA1 已带 `SixelGraphics`，通常无冲突。但若某条路径在 corehost 内直接应答 DA1，需一并调整。
- **DECSDM / sixel scrolling / 私有调色板**：可与 corehost `libvtstate/vtstate.hpp:92` 的 `apply_image` 行为对齐（mode 80 改变放置原点、可用页范围与滚动行为）。

### 3.7 配置与测试

- `TerminalAttri`（`ITerminal.h:126`）与 `makeSettings`（`TerminalImpl.cpp:107`）目前没有图像开关；需接入 `graphics.sixel_enable` 或等价配置（corehost 侧 `libconfig/registry_config.hpp:510` 默认开启，仅影响 corehost 自己）。
- 补测试：
  - `termdll` 序列化单测（图像段编解码、脏检查、释放）；
  - CmdApp 端到端：`chafa` / `img2txt` / `viu` 输出 Sixel，覆盖滚动、清屏、resize、alt buffer、图像回收。

## 4. 最小可行路径（MVP）

只做 **Sixel**，分四步：

1. `FrameSerializer` 增加「按行的 ImageFragment 列表 + RGBA 位图表」，并把图像纳入脏检查与释放通知；
2. 经 `ITerminalClient` 传到 `CmdApp::OnRecvConsoleData`；
3. `CmdBuffer` 按行持有图像引用，处理滚动淘汰与清理；
4. `ZwLineDrawer` / `ZwTextLogic` 用 `CreateDIBSection` + `AlphaBlend` 在对应 cell 矩形绘制，并抑制图像 cell 的文字绘制。

这样不需要实现 Kitty graphics，也不需要把 corehost 的 D3D12 渲染器搬进 CmdApp。

## 5. 后续补充（待填写）

> 以下分区留给实施过程中记录决策、进度与验证结果；上面第 0～4 节为写作时的差距分析基线。

### 5.1 待确认问题

- （待补充：例如是否支持 Kitty graphics、图像缓存上限、与现有复制/选区行为的取舍等）

### 5.2 设计决策记录

| 日期 | 决策 | 原因 / 权衡 |
| --- | --- | --- |
| | | |

### 5.3 实施进度

- [ ] `FrameSerializer` 图像段与脏检查
- [ ] `ITerminalClient` 接口扩展
- [ ] `CmdApp` / `CmdBuffer` 图像接收与生命周期
- [ ] `ZwTextLogic` / `LineDrawer` GDI 绘制
- [ ] 交互、配置与测试

### 5.4 验证记录

| 日期 | 场景 | 结果 |
| --- | --- | --- |
| | | |

