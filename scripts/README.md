# PrettyText 打包发布脚本说明

本文档说明 `scripts/` 目录下与版本、构建、打包和发布相关的脚本。当前只有 Public 公开发布渠道，GitHub Actions 和 `release_to_public.bat` 都走同一套流程。

## 目录总览

```text
scripts/
├── configure_corehost.ps1     # 配置 external/console/corehost 的 CMake 工程
├── build_prettytext.py        # 写入版本头文件 include/PrettyUtils/PrettyVersion.h
├── get_version.py             # 读取版本头并自增 build 号
├── stage_runtime_deps.py      # 收集 vcpkg 运行库、CRT、pch 依赖到输出目录
├── release_to_github.py       # 整理编译产物到 release/PrettyText 并归档 PDB
├── release_prettytext.py      # 生成 Min/Full 安装包和便携版压缩包
├── release_to_public.bat      # 本地一键公开版发布入口
├── release/client/
│   ├── generate-latest.js     # 根据 release/client 生成 latest.json
│   └── sync_remote.bat        # 使用 rclone 同步 release/client（需环境变量）
└── release-note.txt           # 发布说明模板
```

## 核心脚本

### 1. `get_version.py`

- 调用方：`release_to_public.bat`（未手动传入版本号时）
- 读取 `include/PrettyUtils/PrettyVersion.h` 中的 `CLIENT_VERSION`
- 将第四段 build 号加 1 后输出，供批处理捕获

### 2. `build_prettytext.py`

```powershell
python scripts\build_prettytext.py 0.7.5.390
```

- 写入 `include/PrettyUtils/PrettyVersion.h`
- 包含 `CLIENT_VERSION`、Windows 资源版本号、Git commit/branch、构建时间和产品信息

### 3. `configure_corehost.ps1`

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\configure_corehost.ps1
```

- 优先使用 Visual Studio 2022 工具链，自动查找 `vswhere.exe` 和 Windows SDK 的 `dxc.exe`
- 以 `-DPRETTYTEXT_BIN_DIR=<repo>/bin` 配置 `external/console/corehost`，生成 VS 工程到 `external/console/corehost/build`

### 4. `stage_runtime_deps.py`

```powershell
python scripts\stage_runtime_deps.py --config FinalRelease
```

- 复制 `3rdparty/prebuilt/x64` 中的预编译工具和运行库
- 从 vcpkg 的 `installed\x64-windows\bin` 复制运行时 DLL（兼容不同 vcpkg 版本对 `minizip`、`zlib`、`cpr` 的不同命名）
- 从 Visual Studio 复制 MSVC 14.x CRT 运行库
- 将 corehost 构建出的 `poc_conpty.dll` 复制为 `conpty_inproc.dll`

### 5. `release_to_github.py`

```powershell
python scripts\release_to_github.py `
  --src_folder bin\FinalRelease\x64 `
  --version 0.7.5.390
```

| 步骤 | 说明 |
|------|------|
| ① 清理旧产物 | 删除已下线的 EXE/PDB 和遗留第三方 DLL，避免被 NSIS 的 `*.dll`/`*.exe` 通配打包 |
| ② 校验产物 | 检查编译产物是否齐全且比 `PrettyVersion.h` 更新，校验语法插件目录 |
| ③ 暂存文件 | 将 EXE、DLL、运行时依赖、语法插件和安装资源复制到 `release/PrettyText/` |
| ④ 归档 PDB | 将 `.pdb`、`.exe`、`.dll` 备份到 `release/pdb/<version>/` |

默认源目录为 `bin/FinalRelease/x64`，默认目标目录为 `release/PrettyText`。

### 6. `release_prettytext.py`

```powershell
python scripts\release_prettytext.py 0.7.5.390 `
  --bin-path release\PrettyText `
  --out-dir release\client `
  --no-latest --no-sync
```

**参数：**

- `版本号` — 如 `0.7.5.390`
- `--bin-path` — 发布文件暂存目录，默认 `<repo>/release/PrettyText`
- `--out-dir` — 输出目录，默认 `<repo>/release/client`
- `--no-latest` — 不生成 `latest.json`
- `--no-sync` — 不同步到更新服务器

**输出文件（`release/client/<version>/`）：**

| 文件 | 说明 |
|------|------|
| `prettytext_<version>_min.exe` | 精简版安装包（基础语法插件） |
| `prettytext_<version>_full.exe` | 完整版安装包（全部语法插件） |
| `prettytext_<version>_min_portable.zip` | 精简版便携包，解压即用 |
| `prettytext_<version>_full_portable.zip` | 完整版便携包，解压即用 |
| `release-note_<version>.txt` | 发布说明 |
| `config.json` | 版本与包信息 |

未传 `--no-latest` 时会调用 `scripts/release/client/generate-latest.js` 生成 `latest.json`；未传 `--no-sync` 时会调用 `sync_remote.bat`。

### 7. `generate-latest.js`

- 扫描 `release/client/<version>/` 中符合 `x.y.z.n` 的版本目录
- 取最新版本，读取安装包并计算 MD5
- 输出 `latest.json`，结构为：

```json
{
  "Public": {
    "version": "0.7.5.390",
    "installType": "Public",
    "releaseNotes": "",
    "Min": { "url": "...", "md5": "...", "size": 0 },
    "Full": { "url": "...", "md5": "...", "size": 0 },
    "url": "...",
    "md5": "..."
  },
  "sync.server_url": "https://prettytext.cc/api/v1"
}
```

## 本地发布入口：`release_to_public.bat`

```bat
:: 指定版本号
scripts\release_to_public.bat 0.7.5.390

:: 自动读取版本号并把 build 号 +1
scripts\release_to_public.bat
```

流程：

1. 关闭正在运行的 `PrettyText.exe` 和 `prettytext_srv.exe`
2. 确定版本号
3. 初始化 VS 2022 `vcvars64.bat`
4. `build_prettytext.py` 写入版本头
5. `MSBuild build/PrettyText_New.slnx /t:Rebuild /p:Configuration=FinalRelease /p:Platform=x64`
6. `stage_runtime_deps.py` 收集运行时依赖
7. `release_to_github.py` 整理 `release/PrettyText` 并归档 PDB
8. `release_prettytext.py` 生成 Min/Full 安装包与便携版压缩包
9. 默认继续生成 `latest.json` 并尝试同步更新服务器（需设置 `PRETTYTEXT_SFTP_REMOTE`）

## GitHub Actions 发布

`.github/workflows/release.yml` 会完成与本地相同的构建和打包流程，并将以下 4 个文件上传到 GitHub Release：

- `prettytext_<version>_min.exe`
- `prettytext_<version>_full.exe`
- `prettytext_<version>_min_portable.zip`
- `prettytext_<version>_full_portable.zip`

触发方式：在 Actions 页面手动运行 `Release`，或推送 `v<version>` tag。

## 语法插件脚本

- `gen_syntax_projects.py` — 根据 `syntax_plugins.py` 生成 tree-sitter 插件的 vcxproj
- `build_syntax_plugins.py` — 构建并打包语法插件
- `syntax_plugins.py` — 插件清单与基线语法定义
- `verify_syntax_plugins.ps1` / `verify_syntax_plugins.cmd` — 安装目录语法插件自检

## 前置依赖

- Visual Studio 2022（MSVC v143）与 Windows SDK
- MSBuild
- Python 3
- CMake 4.3+
- vcpkg
- NSIS（`makensis` 在 `PATH` 中）
- Node.js（生成 `latest.json`）
- Git
