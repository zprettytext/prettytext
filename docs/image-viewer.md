# 图片查看器（Image Viewer）

WebView2 内的图片查看器：解码/显示全部交给 Chromium，native 只负责喂数据和打印。

- 页面地址：`https://prettytext.localhost/imageviewer`（可带 `?path=<urlencoded 绝对路径>`）
- 入口：主菜单 **应用 → 图片查看器**；拖入图片；文件树/关联打开图片文件（由 `PrettyTextContainer::OpenFile` 路由）

## 页面文件

| 文件 | 作用 |
| --- | --- |
| `webapp/src/pages/imageviewer/App.tsx` | 主组件：加载、缩放/平移/旋转、动画、信息面板、打印 |
| `webapp/src/pages/imageviewer/image/decode.ts` | 解码与降采样（`createImageBitmap`）、动画播放器（WebCodecs `ImageDecoder`） |
| `webapp/src/pages/imageviewer/image/metadata.ts` | 尺寸 + EXIF 解析（JPEG/PNG/GIF/BMP/WebP），零依赖 |
| `webapp/src/pages/imageviewer/lang.ts` | 中英文案 |
| `webapp/hybrid-sdk/src/apps/imageviewer.ts` | 页面 API：扩展名、`imageFileUrl`、`listImagesInFolder`、`printImage`、`printSharedBuffer` |

## 数据通道

### 读图片（`__local` 直读）

`webapp` 用 `<img src="/__local?p=<encodeURIComponent(绝对路径)>">` 或 `fetch()` 直接取图。

- native 侧：`MsEdgeWebView2::TryServeLocalFile`（`OnWebResourceRequested` 内，早于 query 剥离）用 `SHCreateStreamOnFileEx` 流式返回文件，MIME 复用 `GetMimeTypeByFileName`。
- 仅放行图片扩展名（`IsServableLocalImage`）。
- 页面回退：直读失败时走 `file_read_binary`（base64）+ Blob。

### 列目录（`dir_list`）

`FileMessageHander::OnJs2C_ListDirectory`：

```
dir_list { path, exts?, includeDirs? } -> { path, entries: [{ name, path, isDir, size, mtime }] }
```

hybrid-sdk 封装：`listDirectory()`（`common/directory.ts`）、`listImagesInFolder()`（`apps/imageviewer.ts`）。

## 已实现功能

- **查看**：适应窗口 / 100% / 滚轮以光标为中心缩放 / 拖拽平移 / 旋转 / 翻转 / 双击切换；透明棋盘背景。
- **大图降采样**：超过 `MAX_SIDE = 8192` 或 `MAX_PIXELS = 40M` 时用 `createImageBitmap(..., { resizeWidth, resizeHeight })` 解码到有界 canvas；信息面板标注「已降采样显示」。
- **动画控制**：GIF / WebP / APNG 由 `AnimationPlayer` 逐帧惰性解码（WebCodecs `ImageDecoder`），支持播放/暂停/单步、空格键、帧计数。
- **EXIF**：相机、镜头、拍摄时间、曝光、光圈、ISO、焦距、闪光灯、方向、软件、GPS。
- **同目录浏览**：上一张/下一张（自然排序）。
- **信息/操作**：尺寸、大小、格式、修改时间、路径；在资源管理器中显示、用默认程序打开。

## 打印（native 打印 + 预览 + SharedBuffer）

native 模块：`projects/PrettyUtils/ui/print/ImagePrint.{h,cpp}`。

- `ShowPrintPreview(owner, PrintSource)`：把像素拷成不透明 BGRA DIB，然后在本线程（UI 线程）打开一个**非模态**预览窗口，不嵌套消息循环。
- 预览窗：页面白纸 + 阴影、适应页面 / 原始大小切换、**打印…**、取消。页尺寸/方向取默认打印机 DEVMODE（A4 兜底）。
- 打印：`PrintDlgExW` → `StartDoc/StartPage/StretchDIBits(HALFTONE)/EndPage/EndDoc`；fit 单页居中，原始大小可分页平铺，份数由应用处理（避免驱动重复）。

### 传输入口（三级回退）

1. `print_image({ path })`：native 用 WIC（`decodeImageFile`）按原始分辨率解码，质量最好、覆盖常见格式。
2. 直读失败（WIC 不支持的格式 / 已降采样）：页面把当前显示合成为白底不透明 BGRA，经 **SharedBuffer** 传给 native：
   - JS：`chrome.webview.createSharedBuffer` → `getBuffer()` 写入 → `postMessage({ __print:true, width, height, stride, dpiX, dpiY, title, buffer })`。
   - native：`MsEdgeWebView2::TryHandlePrintSharedBuffer` 从 `get_AdditionalObjects` 取 `ICoreWebView2SharedBuffer`，`get_Buffer()` 后交给打印模块，成功即回 `printPreviewOpened` 事件。
3. SharedBuffer 不可用或未回 ack：`canvas.toBlob('image/png')` 导出到临时文件，再 `print_image(tempPath)`。

> SharedBuffer 的 JS API（`createSharedBuffer` / `postMessage` 携带 buffer）需在目标 runtime 上验证；有 capability 检查 + ack 超时，失败会自动落到第 3 级。

## Native 命令

| 命令 | 说明 |
| --- | --- |
| `dir_list` | 列目录（`FileMessageHander`） |
| `print_image` | 打开打印预览（`AppHandlers`，async，`PostUITask`） |
| `/__local?p=` | 本地图片直读路由（非 invoke，走请求拦截） |

## SDK / 构建

- WebView2 SDK 由 vcpkg 提供（`webview2` 包），项目用 overlay 固定在 `3rdparty/vcpkg-ports/webview2`，详见 `scripts/README.md`。
- 打印用到 `comdlg32.lib` / `winspool.lib` / `gdi32.lib`（`ImagePrint.cpp` 内 `#pragma comment`）。

构建：

```
cd webapp && npm run build      # 生成 webapps.zip -> projects/PrettyRes/zip/
# 再重新编译 C++ 解决方案
```

## 已知限制

- `dir_list` 为同步 handler，超大目录可能卡 UI（后续可移到 worker）。
- TIFF / HEIC 取决于 Chromium 支持，不支持时进入错误态；SVG 走 `<img>`（不降采样）。
- 打印像素统一为**不透明 BGRA**（透明区域合成到白底）。
- 纯浏览器 dev 下 `__local` 不可用，会回退 `file_read_binary`（浏览器里同样失败，属预期）。
