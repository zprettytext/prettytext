# PrettyText 打包发布脚本流程说明

> 本文档详细描述 `scripts/` 目录下各个脚本的职责、执行流程，以及两个入口批处理文件（`release_to_public.bat` / `release_to_zoom.bat`）的完整流水线。

---

## 目录结构总览

```
scripts/
├── release_to_public.bat     # 入口：Public 公开版本发布
├── release_to_zoom.bat       # 入口：Zoom 定制版本发布
├── build_prettytext.py      # Step 1: 生成版本头文件 (PrettyVersion.h)
├── get_version.py           # 辅助：自动读取版本号并自增 build 号
├── release_to_github.py     # Step 2: 复制编译产物到发布目录 + 可选签名
├── release_prettytext.py    # Step 3: 调用 NSIS 生成安装包与便携版压缩包
├── release-note.txt         # 发布说明模板（空文件）
└── release/                 # 发布相关子目录
```

---

## 核心脚本详解

### 1. `get_version.py` — 版本号自动获取

**调用方：** 两个 `.bat` 入口（当用户未手动传入版本号时）

**流程：**
1. 读取 `include/PrettyUtils/PrettyVersion.h` 中的 `#define CLIENT_VERSION` 宏
2. 解析形如 `X.Y.Z.B` 的四段版本号
3. 将 Build 号（第4段）**+1** 作为新版本号
4. 将新版本号打印到 stdout，供 `.bat` 的 `for /f` 捕获

> **注意：** 该脚本只读取并计算版本号，不修改任何文件。实际写入版本号由 `build_prettytext.py` 完成。

---

### 2. `build_prettytext.py` — 写入版本头文件

**调用方式：** `python build_prettytext.py <版本号>`

**流程：**
1. 接收版本号参数（如 `0.1.2.4`）
2. 通过 `git rev-parse HEAD` 获取当前 commit hash 和分支名
3. 生成完整的 `include/PrettyUtils/PrettyVersion.h`，包含：
   - `CLIENT_VERSION` — 三段版本号
   - `CLIENT_VERSION_CODE` — 数字版本代号
   - `BIN_VERSION_RAW` — 逗号分隔的版本（用于 Windows 资源文件）
   - `GIT_COMMIT_HASH` / `GIT_BRANCH` / `BUILD_TIME` — Git 与构建元信息
   - `VERSION_BLOCK_V` / `VERSION_BLOCK_INFO` — Windows 版本资源宏
   - 产品名称、公司名称、版权声明等常量

> 该头文件被 C++ 工程引用，确保编译产物内嵌正确的版本信息。

---

### 3. `release_to_github.py` — 编译产物分发与签名

**调用方式：**
```
python release_to_github.py --src_folder <源目录> --version <版本号> [--sign]
```

**流程：**

| 步骤 | 说明 |
|------|------|
| ① 清理旧产物 | 删除 `removed_artifacts` 中列出的历史文件（改名/下线的 exe/pdb，以及 `jsoncpp.dll`、`wpty.dll` 等遗留依赖），避免被 NSIS 的 `*.dll`/`*.exe` 通配打到安装包里 |
| ② 校验并拷贝主文件 | 先检查产物是否比 `PrettyVersion.h` 新、是否齐全，再把 DLL/EXE/资源文件列表从源目录拷贝到目标发布目录 |
| ③ 收集 PDB | 从 `--src_folder` 递归查找所有 `.pdb` 文件，拷贝到 `<repo>/release/pdb/<版本号>/` |
| ④ 签名（可选） | 若附带 `--sign`，对目标目录中所有 `.exe` 调用 `sign.bat` 逐个签名（`.dll` 不再签名）；任一文件签名失败立即中止发布 |
| ⑤ WebView2Agent（仅签名模式） | 将签名后的文件拷贝到 `<repo>/release/webview-agent/` 并重命名 `PrettyText.exe` → `zWebView2Agent.exe`；清掉根目录遗留的旧 grammar DLL，并同步 `tree-sitter-plugin/` 插件目录 |
| ⑥ Git 提交（仅签名模式） | 对 `webview-agent` 目录执行 `git add .` → `git commit -m "up"` → `git push` |

**两个入口的关键差异：**

| | `release_to_public.bat` | `release_to_zoom.bat` |
|---|---|---|
| `--src_folder` | `bin/FinalRelease/x64` | `bin/Release/x64` |
| `--sign` | ❌ 不带 | ✅ 带 `--sign` |
| 目标目录 | `<repo>/release/PrettyText` | `<repo>/release/prettytext_gitee` |
| WebView2Agent | ❌ 不处理 | ✅ 拷贝并重命名 |
| Git 推送 | ❌ 不推送 | ✅ 推送到 webview-agent 仓库 |

**待拷贝的核心文件列表（共 25 个）：**

```
Conpty.dll, crbase.dll, EditorApp.dll, EditorModel.dll, elements.dll,
ElementUI.dll, jsoncpp.dll, libcrypto-3-x64.dll, libcurl.dll,
OpenConsole.exe, PrettyRes.dll, PrettyText.exe,
PrettyUtils.dll, sqlite3.dll, tinyxml2.dll, zlib1.dll, zstd.dll,
terminal.dll, PrettyColorPicker.exe, PrettyScreenShot.exe,
WebView2Loader.dll, 7z.exe, 7z.dll, minizip.dll, logo.ico
```

> **语法插件：** `tree-sitter-plugin/` 目录整体单独拷贝（不计入上面的 25 个核心文件）。签名模式下该目录也会同步到
> `webview-agent/`，否则 `zWebView2Agent.exe` 加载不到 `TreeSitterYaml.dll` 等语法 DLL，语言高亮会失效。

> **清理说明：** `PrettyTextSrv` 工程已从产品中移除，脚本在拷贝前会删除源目录、发布目录及 `webview-agent` 中遗留的
> `PrettyTextSrv.exe` / `PrettyTextSrv.pdb`，避免旧产物被打进安装包。签名模式下还会清掉 `webview-agent` 根目录里
> 重构前遗留的 `TreeSitter*.dll`（`TreeSitterCore.dll` 保留），它们已不被语法加载器使用。

> **预编译依赖说明：** `WebView2Loader.dll` / `minizip.dll` 是延迟加载（delay-load）依赖，vcpkg applocal 不会自动拷贝。
> 两个入口 `.bat` 在 MSBuild 成功后会从 `<vcpkg-root>\installed\x64-windows\bin` 手动复制到输出目录，
> 再由本脚本统一分发（依赖缺失时脚本会拒绝发布）。

> **WebView2 SDK 版本说明：** 客户端实际编译使用的是 vcpkg 的 `webview2` 包
> （`<vcpkg-root>\installed\x64-windows\include\WebView2.h`），而非仓库内的 `3rdparty/webview2`（已删除）。
> vcpkg baseline 自带的 SDK 版本较旧，项目通过本地 overlay port `3rdparty/vcpkg-ports/webview2` 固定到较新的 SDK。
> 升级或重装时**必须带 `--overlay-ports`**，否则会退回 vcpkg baseline 的版本：
>
> ```batch
> <vcpkg-root>\vcpkg.exe upgrade webview2:x64-windows ^
>   --overlay-ports=<repo>\3rdparty\vcpkg-ports --no-dry-run
> ```
>
> 升级 overlay 端口版本时，需同步更新 `3rdparty/vcpkg-ports/webview2/vcpkg.json` 的 `version`
> 与 `portfile.cmake` 的 `SHA512`（对应 NuGet 包 `Microsoft.Web.WebView2`）。

---

### 4. `release_prettytext.py` — 安装包与便携版生成

**调用方式：** `python release_prettytext.py <版本号> <安装类型> [--bin-path ...] [--out-dir ...] [--no-latest] [--no-sync]`

**参数说明：**
- `版本号` — 如 `0.7.5.390`
- `安装类型` — `0` = Zoom 版，`1` = Public 版
- `--bin-path` — 发布文件暂存目录，默认 `<repo>/release/PrettyText`（Public）或 `<repo>/release/prettytext_gitee`（Zoom）
- `--out-dir` — 输出目录，默认 `<repo>/release/client`

**流程：**

| 步骤 | 说明 |
|------|------|
| ① 确定类型 | `0` → Zoom：`/DINSTTYPE=Zoom`，bin 源 = `<repo>/release/prettytext_gitee` |
|  | `1` → Public：`/DINSTTYPE=Public`，bin 源 = `<repo>/release/PrettyText` |
| ② 调用 NSIS | 生成 `prettytext_<版本>_min.exe` 与 `prettytext_<版本>_full.exe` |
| ③ 生成便携版 | 打包 `prettytext_<版本>_min_portable.zip` 与 `prettytext_<版本>_full_portable.zip` |
| ④ 拷贝发布说明 | 将 `scripts/release-note.txt` 拷贝为 `release-note_<版本>.txt` |
| ⑤ 写入配置 | 生成 `config.json`（含 version、install_type、packages） |
| ⑥ 可选步骤 | 生成 `latest.json`（未传 `--no-latest` 时）并同步更新服务器（未传 `--no-sync` 时） |

---

## 完整执行流程（主入口）

### 🅰 `release_to_public.bat` — Public 公开版

```
┌─────────────────────────────────────────────────────────────────┐
│ release_to_public.bat                                           │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  ① taskkill /F /IM prettytext.exe     ← 强制结束运行中的进程    │
│                                                                 │
│  ② 获取版本号：                                                  │
│     ├─ 命令行参数传入（%1）                                      │
│     └─ 或自动调用 get_version.py（读取头文件 + build号+1）       │
│                                                                 │
│  ③ 初始化构建环境：                                             │
│     call vcvars64.bat  ← VS 2022 x64 Native Tools               │
│                                                                 │
│  ④ 写入版本头文件：                                              │
│     python build_prettytext.py %VERSION%                        │
│     → 生成 include/PrettyUtils/PrettyVersion.h                  │
│                                                                 │
│  ⑤ 清理旧 pdb：                                                  │
│     del bin/FinalRelease/x64/*.pdb                              │
│                                                                 │
│  ⑥ MSBuild 编译：                                                │
│     MSBuild PrettyText_New.sln                                  │
│     /p:Configuration=FinalRelease /p:Platform=x64               │
│                                                                 │
│  ⑦ 分发编译产物：                                                │
│     python release_to_github.py                                 │
│     --src_folder bin/FinalRelease/x64 --version %VERSION%       │
│     → 拷贝到 <repo>/release/PrettyText/                         │
│     → PDB 归档到 <repo>/release/pdb/<version>/                  │
│     → ❌ 不签名，不处理 WebView2Agent                            │
│                                                                 │
│  ⑧ 生成安装包并发布：                                            │
│     python release_prettytext.py %VERSION% 1                     │
│     → makensis /DINSTTYPE=Public → 生成安装包                    │
│     → 拷贝到 update-server/releases/<version>/                  │
│     → Git add/commit/push                                       │
│                                                                 │
│  ✔ 完成                                                         │
└─────────────────────────────────────────────────────────────────┘
```

### 🅱 `release_to_zoom.bat` — Zoom 定制版

```
┌─────────────────────────────────────────────────────────────────┐
│ release_to_zoom.bat                                             │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  ① taskkill /F /IM prettytext.exe     ← 强制结束运行中的进程    │
│                                                                 │
│  ② 获取版本号：（同 Public）                                     │
│                                                                 │
│  ③ 初始化构建环境：vcvars64.bat                                  │
│                                                                 │
│  ④ 写入版本头文件： build_prettytext.py                          │
│                                                                 │
│  ⑤ 清理旧 pdb：                                                  │
│     del bin/Release/x64/*.pdb                                   │
│                                                                 │
│  ⑥ MSBuild 编译：                                                │
│     MSBuild PrettyText_New.sln                                  │
│     /p:Configuration=Release /p:Platform=x64                    │
│                                                                 │
│  ⑦ 分发编译产物 + 签名：                                         │
│     python release_to_github.py --sign                          │
│     --src_folder bin/Release/x64 --version %VERSION%            │
│     → 拷贝到 <repo>/release/prettytext_gitee/                   │
│     → 对 exe 逐个调用 sign.bat 签名                              │
│     → 拷贝到 webview-agent/ 并重命名 PrettyText.exe             │
│     → Git push webview-agent                                    │
│                                                                 │
│  ⑧ 生成安装包并发布：                                            │
│     python release_prettytext.py %VERSION% 0                     │
│     → makensis /DINSTTYPE=Zoom → 生成安装包                      │
│     → 拷贝到 update-server/releases/<version>/                  │
│     → Git add/commit/push                                       │
│                                                                 │
│  ✔ 完成                                                         │
└─────────────────────────────────────────────────────────────────┘
```

---

## Public vs Zoom 差异对比

| 维度 | Public (`release_to_public.bat`) | Zoom (`release_to_zoom.bat`) |
|------|---|---|
| **MSBuild 配置** | `FinalRelease \| x64` | `Release \| x64` |
| **源目录** | `bin/FinalRelease/x64` | `bin/Release/x64` |
| **发布目标目录** | `<repo>/release/PrettyText` | `<repo>/release/prettytext_gitee` |
| **签名** | 不签名 | 签名（`--sign`） |
| **WebView2Agent** | 不处理 | 拷贝并重命名为 `zWebView2Agent.exe` |
| **NSIS 安装类型** | `/DINSTTYPE=Public` | `/DINSTTYPE=Zoom` |
| **Git 推送 webview-agent** | 不推送 | 推送 |

---

## 关键路径速查

| 路径 | 说明 |
|------|------|
| `<repo>/` | 项目根目录 |
| `<repo>/include/PrettyUtils/PrettyVersion.h` | 由 `build_prettytext.py` 生成的版本头文件 |
| `<repo>/build/PrettyText_New.slnx` | VS 解决方案 |
| `<repo>/install/prettytext_install.nsi` | NSIS 安装脚本 |
| `<repo>/install/PrettyTextInstaller.exe` | NSIS 生成的安装包输出 |
| `<repo>/release/PrettyText/` | Public 版编译产物 |
| `<repo>/release/prettytext_gitee/` | Zoom 版编译产物（Gitee） |
| `<repo>/release/pdb/<version>/` | PDB 归档目录 |
| `<repo>/release/webview-agent/` | WebView2Agent 发布目录 |
| `update-server/releases/<version>/` | 更新服务器发布目录 |
| `D:/src/depot_tools/python3.bat` | Python3 启动器 |
| `D:/Program Files/Microsoft Visual Studio/2022/Community/VC/Auxiliary/Build/vcvars64.bat` | VS 2022 环境 |

---

## 使用方式

```batch
# Public 公开版 — 手动指定版本号
release_to_public.bat 1.2.3.4

# Public 公开版 — 自动获取版本号（build 号 +1）
release_to_public.bat

# Zoom 定制版 — 手动指定版本号
release_to_zoom.bat 1.2.3.4

# Zoom 定制版 — 自动获取版本号
release_to_zoom.bat
```

---

## 前置依赖

- **Visual Studio 2022 Community** — 编译环境
- **MSBuild** — 命令行构建
- **Python 3**（通过 `depot_tools`）— 运行脚本
- **NSIS (makensis.exe)** — 生成 Windows 安装包
- **Git** — 版本控制与自动推送
- **sign.bat** — 代码签名工具（仅 Zoom 版需要，需在 PATH 中可找到）
