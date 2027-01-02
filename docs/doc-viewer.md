# 文档查看器（Word）

WebView2 内的 Word 预览：native 只负责路由和喂字节，渲染全部交给页面。

- 页面地址：`https://prettytext.localhost/docviewer?path=<urlencoded 绝对路径>`
- 入口：文件树/资源管理器双击（文档标签页或 Explorer 右侧预览）、拖入文件
- 支持：`.docx` `.docm`
- 不支持：`.doc`（Word 97-2003 二进制格式），页面会说明原因并提供「用默认程序打开」
- Excel（`.xlsx`/`.xlsm`/`.xls`）不在范围内：为了控制包体积没有引入 SheetJS，
  这些文件仍按原有路由进入文本编辑器

## 页面文件

| 文件 | 作用 |
| --- | --- |
| `webapp/docviewer/index.html` | Vite 入口 |
| `webapp/src/pages/docviewer/App.tsx` | 主组件：加载、缩放、错误态 |
| `webapp/src/pages/docviewer/lang.ts` | 中英文案 |
| `webapp/hybrid-sdk/src/apps/docviewer.ts` | 页面 API：扩展名判定、`officeFileUrl`、`readOfficeBytes` |

## 路由

`EditorApp_ResolveFileOpenParas`（`projects/editor/EditorApp/editor/global/AppApi.cpp`）把
Word 扩展名直接转成 `EditorAppType_WebApp` + docviewer URL，因此文档标签页和 Explorer
预览走的是同一条路径：

```
双击文件
  └ EditorApp_ResolveFileOpenParas          // .docx/.docm/.doc -> WebApp + docviewer?path=
      ├ PrettyTextContainer::OpenFile       // 文档标签页
      └ ExplorerApp::OpenPreview
          └ AppPreviewPlane::Show
              ├ EditorApp_MakeWebPageParas      // .html/.pdf 用
              └ EditorApp_MakeOfficeViewerParas // 兜底：未解析的 Word paras
```

`AppPreviewPlane` 只多加了一行 `EditorApp_MakeOfficeViewerParas` 兜底：预览的 app 与标签页
是同一个 `WebApp`，只是挂在页面的布局里，标题栏、关闭、只读标记（压缩包内文件）都复用原有
逻辑。

## 数据通道

页面优先用 `/__local?p=<encodeURIComponent(绝对路径)>` 直接取字节：

- native 侧：`MsEdgeWebView2::TryServeLocalFile`（`OnWebResourceRequested` 内）。白名单
  `IsServableLocalFile` 放行 `.docx/.docm`，MIME 由 `GetMimeTypeByFileName` 给出。
- 回退：直读失败（浏览器 dev server、路由拒绝）时走 `file_read_binary`（base64）+ `Uint8Array`。
- 用 `fetch` 而不是 invoke 的原因：大文件不必 base64 穿越桥，且 `ArrayBuffer` 可直接喂给
  解析库。

拿到字节后交给 `docx-preview` 的 `renderAsync(bytes, stage, stage, ...)`，输出分页 HTML/CSS；
`useBase64URL` 让内嵌图片不依赖 blob URL。

## 渲染约定

- `breakPages` 保留分页，页面白底 + 阴影；`renderHeaders/renderFooters/renderFootnotes/
  renderEndnotes` 打开。
- 首次进入按面板宽度自适应（`zoom` = 可用宽度 / 页面宽度），工具条可 25%–400% 缩放、
  100%、适应宽度。缩放用 CSS `zoom`，排版仍由 Chromium 负责。
- 只读：不提供编辑、保存。

## 依赖

| 包 | 版本 | 说明 |
| --- | --- | --- |
| `docx-preview` | ^0.4.1 | OOXML → HTML/CSS，内部用 jszip |

压缩后 docviewer 三个文件合计约 55 KB（JS 53.5 KB + CSS 0.9 KB + HTML 0.4 KB）。

## 构建与发布

页面不需要新的宿主命令，`WebAppBundle::kHostApi` 保持不变。

```
cd webapp
npm install
npm run build          # tsc + vite build + 生成 webapps.zip，并写 projects/PrettyRes/json/webapp_version.json
# 重新编译 C++ 解决方案（webapps.zip 以资源形式嵌进 PrettyRes.dll）
python scripts/webapp_bundle.py --version <新版本> --upload   # 可选：发布在线增量包
```

注意：`npm run build` 会把 `webapp_version.json` 写成 `package.json` 的 version
（当前是 `0.0.0`）；发版前用 `WEBAPP_VERSION` 环境变量指定正式版本号。

## 已知限制

- `.doc`（Word 97-2003）无客户端渲染器；Excel 文件不在此页面渲染。
- docx-preview 对复杂排版（文本框、SmartArt、图表、部分域代码、修订痕迹）只做近似还原。
- 只读预览，无打印入口；需要打印时用「用默认程序打开」。
- 加密文档无法打开，页面显示加载失败。
- 文档按整文件读入内存（`SHCreateStreamOnFileEx` 流式返回，页面侧仍是全量 Buffer）。
