# PrettyText

**[English](README.md) | 简体中文**

PrettyText 是一款面向 Windows 的 **编辑器 × 终端 × 文件工具** 一体化桌面工作台。它把文本/代码编辑、CMD/PowerShell 终端、文件树、全局搜索、便签和扩展应用收进同一个窗口，适合需要频繁查看日志、修改配置、执行命令和检索文件的开发者与日常用户。

- 项目主页：<https://github.com/zprettytext/prettytext>
- 下载发布版：<https://github.com/zprettytext/prettytext/releases>
- 产品文档：[PRODUCT.md](PRODUCT.md)

## 功能特性

- **编辑与终端一体化**：多文档 Tab 与终端共用一个窗口，切换文档时终端可跟随当前目录；支持 CMD / PowerShell 以及 Windows Terminal / 进程内 ConPTY 终端。
- **代码编辑**：按需加载的 tree-sitter 语法高亮与代码折叠、多编码（含中文编码）支持、大文件打开、自动换行、URL 识别与点击打开。
- **终端体验**：提示符显示当前 Git 分支与工作区状态、多终端并存、文件拖放并自动引用路径、完整的复制粘贴与右键菜单。
- **文件与搜索**：文件树浏览、最近目录、全局内容搜索、结果跳转、搜索历史与会话恢复。
- **效率工具**：便签/Notebook、内置扩展应用（日历、磁盘清理、文件解锁、GIF 录制、图片查看等）、主题与快捷键自定义。
- **稳定可靠**：单实例运行、崩溃自恢复、文件外部修改监视与同步提示、内存与堆栈诊断支持。
- **原生性能**：C++20 + 自研界面/编辑内核 + 自研 Direct2D 渲染层，应用内嵌 WebView2 承载扩展应用。

## 下载与使用

所有发布包均可在 [GitHub Releases](https://github.com/zprettytext/prettytext/releases) 下载。

### 安装版

| 安装包 | 说明 |
| --- | --- |
| `prettytext_<version>_min.exe` | 精简版：内置 JSON / XML / Markdown 基础语法高亮 |
| `prettytext_<version>_full.exe` | 完整版：内置全部 tree-sitter 语法高亮插件 |

安装版默认安装到 `%LOCALAPPDATA%\PrettyText`，当前用户安装，不需要管理员权限。

### 便携版（解压即用）

| 压缩包 | 说明 |
| --- | --- |
| `prettytext_<version>_min_portable.zip` | 精简便携版：基础语法高亮 |
| `prettytext_<version>_full_portable.zip` | 完整便携版：全部内置语法高亮 |

使用方式：

1. 将压缩包解压到任意目录（例如 `D:\Apps\PrettyText`）。
2. 进入解压后的 `PrettyText` 目录，双击运行 `PrettyText.exe`。
3. 无需安装，也无需单独安装本程序依赖的运行库（MSVC 运行时已随包附带）。
4. 用户配置与数据保存在 `%APPDATA%\prettytext`，与安装版共用；卸载安装版不会删除该目录。

> 系统要求：Windows 10 / Windows 11（x64）。扩展应用依赖 **Microsoft Edge WebView2 Runtime**，Windows 11 通常已自带；如缺失请从微软官网安装。

## 从源码构建

### 环境要求

- Windows 10/11 x64
- Visual Studio 2022（安装「使用 C++ 的桌面开发」工作负载，MSVC v143 工具集）
- Windows SDK `10.0.26100.0` 或更新版本
- Git（支持子模块）
- Python 3.10+
- CMake 4.3+（GitHub Actions 使用 CMake 4.5.1）
- vcpkg
- NSIS（仅生成安装包时需要，`makensis` 需在 `PATH` 中）
- Node.js（仅生成更新清单 `latest.json` 时需要）

### 1. 获取源码

```powershell
git clone --recurse-submodules https://github.com/zprettytext/prettytext.git
cd prettytext
```

如果克隆时没有递归拉取子模块，可以补执行：

```powershell
git submodule update --init --recursive
```

### 2. 安装 vcpkg 依赖

```powershell
vcpkg install `
  "cpr[ssl]:x64-windows" `
  "sqlite3:x64-windows" `
  "tinyxml2:x64-windows" `
  "nlohmann-json:x64-windows" `
  "minizip:x64-windows" `
  "webview2:x64-windows" `
  "zstd:x64-windows" `
  "openssl:x64-windows" `
  "cereal:x64-windows" `
  "wil:x64-windows" `
  --overlay-ports="$PWD\3rdparty\vcpkg-ports"

vcpkg integrate install
```

`3rdparty/vcpkg-ports/webview2` 固定了 WebView2 SDK 版本。

### 3. 配置 corehost CMake 工程

`external/console/corehost` 子模块中的 VS 工程在 CMake 配置阶段生成，不随仓库提交：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\configure_corehost.ps1
```

脚本会自动查找 Visual Studio 与 Windows SDK 中的 `dxc.exe`，并将 `PRETTYTEXT_BIN_DIR` 指向主仓库的 `bin` 目录。也可以显式指定 CMake 路径：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\configure_corehost.ps1 -Cmake "C:\path\to\cmake.exe"
```

### 4. 编译

```powershell
# 写入版本头文件（版本号格式为 x.y.z.n）
python scripts\build_prettytext.py 0.7.5.390

# 使用 VS 2022 的 MSBuild 构建 Release x64
msbuild build\PrettyText_New.slnx /t:Rebuild /p:Configuration=FinalRelease /p:Platform=x64 /m
```

生成产物位于 `bin\FinalRelease\x64`。也可以直接用 Visual Studio 2022 打开 `build\PrettyText_New.slnx`，选择 `FinalRelease | x64` 构建。

### 5. 打包发布

```powershell
# 收集第三方运行时 DLL、CRT 与 corehost 的 conpty_inproc.dll
python scripts\stage_runtime_deps.py --config FinalRelease

# 整理公开版发布目录 release\PrettyText
python scripts\release_to_github.py `
  --src_folder bin\FinalRelease\x64 `
  --version 0.7.5.390

# 生成 Min / Full 安装包与便携版压缩包
python scripts\release_prettytext.py 0.7.5.390 1 `
  --bin-path release\PrettyText `
  --no-latest --no-sync
```

打包结果位于 `release\client\<version>\`：

- `prettytext_<version>_min.exe` / `prettytext_<version>_full.exe`
- `prettytext_<version>_min_portable.zip` / `prettytext_<version>_full_portable.zip`
- `config.json`、`release-note_<version>.txt`

### GitHub Actions 自动发布

仓库内置 `.github/workflows/release.yml`，支持两种触发方式：

1. 在 GitHub 页面进入 **Actions → Release → Run workflow**，填写版本号（如 `0.7.5.390`）。
2. 推送形如 `v0.7.5.390` 的 tag：

   ```powershell
   git tag v0.7.5.390
   git push origin v0.7.5.390
   ```

工作流会自动拉取子模块、安装 vcpkg 依赖、配置 corehost、构建 `FinalRelease | x64`、生成 Min/Full 安装包与便携版压缩包，并上传到 GitHub Release。

## 仓库结构

```text
prettytext/
├── projects/                 # 应用与组件源码
│   ├── PrettyText/           # 主程序壳层、窗口、托盘、WebView2 容器
│   ├── PrettyUtils/          # 基础工具、Direct2D 渲染、Markdown、WebView 消息路由、R2 等
│   ├── PrettyRes/            # 资源与多语言字符串
│   ├── ElementUI/            # 基于 elements 的 UI 控件层
│   ├── editor/               # 编辑器内核 EditorModel 与 EditorApp
│   ├── CleanupShared/        # 磁盘清理共享策略
│   └── ...                   # 截图、取色器、文件索引服务等
├── include/                  # 公共头文件、版本头、第三方单头文件
├── external/                 # Git 子模块
│   ├── zprettyui/            # UI 相关代码与 elements 依赖
│   ├── contour/              # 终端模拟器（contour fork）
│   └── console/corehost/     # Windows Terminal / ConPTY 后端
├── 3rdparty/                 # 第三方源码、tree-sitter 语法、vcpkg overlay ports、预编译运行库
├── build/                    # PrettyText_New.slnx 与 MSBuild props
├── install/                  # NSIS 安装脚本、图标、运行时许可说明
├── scripts/                  # 构建、打包、发布与版本脚本
├── docs/                     # 设计与功能文档
├── webapp/                   # 独立仓库：内置 Web 应用（本地工作区可选，不参与桌面构建）
├── backend/                  # 独立后端仓库（本地工作区可选，不参与桌面构建）
└── web/                      # 独立站点仓库（本地工作区可选，不参与桌面构建）
```

> 注：`webapp/`、`backend/`、`web/` 是独立 Git 仓库，已从主仓库忽略；仅桌面主程序源码发布在本仓库中。

## 子模块

主仓库构建依赖以下公开子模块，默认分支均为 `main`：

| 子模块 | 说明 |
| --- | --- |
| [zprettytext/zprettyui](https://github.com/zprettytext/zprettyui) | PrettyText UI 组件与 elements 集成 |
| [zprettytext/contour](https://github.com/zprettytext/contour) | Fork 自 [contour-terminal/contour](https://github.com/contour-terminal/contour) 的 PrettyText 终端模拟器 |
| [zprettytext/corehost](https://github.com/zprettytext/corehost) | Fork 自 [YexuanXiao/corehost](https://github.com/YexuanXiao/corehost) 的 PrettyText ConPTY / conhost 后端 |

> **Fork 说明：** `zprettytext/contour` fork 自 [contour-terminal/contour](https://github.com/contour-terminal/contour)，`zprettytext/corehost` fork 自 [YexuanXiao/corehost](https://github.com/YexuanXiao/corehost)。两个 fork 在上游基础上加入了 PrettyText 专用的 Windows 集成与构建适配。上游项目相互独立，与 PrettyText 无隶属关系。

`webapp` 独立发布在 [zprettytext/webapp](https://github.com/zprettytext/webapp)。

## 说明与致谢

- 终端能力使用 [contour-terminal/contour](https://github.com/contour-terminal/contour) 的 PrettyText fork；ConPTY 后端使用 [YexuanXiao/corehost](https://github.com/YexuanXiao/corehost) 的 PrettyText fork（一个独立从零实现的 Windows conhost 替代实现）。
- UI 控件与布局使用了 elements、yoga 等开源项目；语法高亮基于 tree-sitter 及社区 grammar；Markdown 渲染基于 md4c 等项目。
- 第三方组件的版权与许可归各自作者所有，详见对应源码目录中的 LICENSE 文件。
- 发布包使用 GitHub Actions 自动构建；如需启用代码签名或同步到自建更新服务器，请在仓库 Secrets 中配置证书与部署凭据后扩展 `release.yml`。
