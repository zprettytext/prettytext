import os
import re
import shutil
import subprocess
import json
import sys
import argparse
from pathlib import Path
from datetime import datetime

ROOT = Path(__file__).resolve().parents[1]


def get_changeset_from_file(file_path):
    try:
        with open(file_path, 'r') as file:
            file_content = json.load(file)
        #matches = re.findall(r'changeset\[\]\s*=\s*L"([^"]+)"', file_content)
        return file_content["commit_id"]
    except Exception as e:
        return None


def copy_files_by_extension(source_dir, destination_dir, extension):
    for root, dirs, files in os.walk(source_dir):
        for file in files:
            if file.endswith(extension):
                source_file_path = os.path.join(root, file)
                destination_file_path = os.path.join(destination_dir, file)
                shutil.copy2(source_file_path, destination_file_path)

def get_current_changeset(directory):
    try:
        output = subprocess.check_output(['git', '-C', directory, 'log', '-1', '--pretty=format:%H'])
        changeset = output.decode('utf-8').strip()
        return changeset
    except subprocess.CalledProcessError:
        print("Error: Unable to get current changeset.")
        return None

def run_git_command(command):
    try:
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", errors="replace", check=True)
        print(f"Git command executed successfully:\n{result.stdout}")
    except subprocess.CalledProcessError as e:
        print(f"Git command failed with error:\n{e.stderr}")

# build_prettytext.py writes this header right before MSBuild, so it marks the build start time.
build_stamp_path = ROOT / "include" / "PrettyUtils" / "PrettyVersion.h"

# terminal.dll is now built by terminal.vcxproj directly into this same
# bin/<Config>/<Platform> folder as the rest of the app, so no cross-copy is
# needed. --contour-bin remains as an override for an externally built DLL.
CONTOUR_BIN_ROOT = Path(__file__).resolve().parents[1] / "external" / "contour" / "build" / "vs2022" / "bin"
CONTOUR_CONFIGS = {"FinalRelease": "MinSizeRel", "Release": "Release"}


def copy_terminal_dll(source_folder, contour_bin=None):
    """Optionally override terminal.dll from an external contour build.

    By default the DLL already sits in source_folder (built in place), so this
    is a no-op; the freshness check below still verifies its timestamp.
    """
    dst = Path(source_folder) / "terminal.dll"
    if contour_bin is None:
        if not dst.is_file():
            print(f"[X] terminal.dll not found in {dst}; build the contour terminal project first.")
            return False
        print(f"[OK] terminal.dll already in build output: {dst}")
        return True
    src = Path(contour_bin) / "terminal.dll"
    if not src.is_file():
        print(f"[X] terminal.dll not found in {src}; build the contour projects first.")
        return False
    # copy2 keeps the source mtime, so a genuinely stale contour build still
    # trips the freshness check instead of being masked by the copy timestamp.
    shutil.copy2(src, dst)
    print(f"[OK] Refreshed terminal.dll from {src}")
    return True


def check_build_freshness(source_folder, build_outputs):
    """Refuse to release stale binaries left over from an earlier build."""
    if not build_stamp_path.is_file():
        print(f"Warning: {build_stamp_path} not found, skipping the stale artifact check.")
        return True

    stamp = build_stamp_path.stat().st_mtime
    stale = []
    for file_name in build_outputs:
        path = os.path.join(source_folder, file_name)
        if not os.path.isfile(path):
            continue
        mtime = os.path.getmtime(path)
        if mtime + 1 < stamp:
            stale.append(f"{file_name} (built {datetime.fromtimestamp(mtime):%Y-%m-%d %H:%M:%S})")

    if stale:
        print(f"[X] Refuse to release, these artifacts are older than {build_stamp_path}:")
        for item in stale:
            print(f"    {item}")
        return False
    return True


# Artifacts removed from the product; drop stale copies so they never get shipped.
removed_artifacts = [
    "eclone_svc.exe",  # renamed to prettytext_srv.exe
    "eclone_svc.pdb",
    "PrettyTextSrv.exe",
    "PrettyTextSrv.pdb",
    "SnapShot.exe",
    # Third-party leftovers from removed dependencies. Nothing in the current build
    # imports them, but the staging folder kept them and NSIS `File *.dll` would
    # package them into the installer.
    "jsoncpp.dll",
    "wpty.dll",
]


def remove_stale_artifacts(folder):
    for file_name in removed_artifacts:
        path = os.path.join(folder, file_name)
        if os.path.isfile(path):
            os.remove(path)
            print(f"Removed stale artifact: {path}")


def remove_stale_grammar_dlls(folder):
    """Grammar DLLs now live in tree-sitter-plugin/; drop legacy root copies.

    Without this, an old TreeSitter*.dll left in the release folder would be
    installed into the app root by the NSIS `File "*.dll"` step.
    """
    if not os.path.isdir(folder):
        return
    for name in os.listdir(folder):
        lower = name.lower()
        if not lower.startswith("treesitter") or not lower.endswith(".dll"):
            continue
        if lower == "treesittercore.dll":
            continue
        path = os.path.join(folder, name)
        if os.path.isfile(path):
            os.remove(path)
            print(f"Removed stale grammar DLL from {folder}: {name}")


def copy_files(source_folder, destination_folder, files_to_copy, destination_only_files=()):
    failed = []

    for file_or_folder in files_to_copy:
        source_path = os.path.join(source_folder, file_or_folder)
        destination_path = os.path.join(destination_folder, file_or_folder)

        if os.path.isdir(source_path):
            shutil.copytree(source_path, destination_path, dirs_exist_ok=True)
        elif os.path.isfile(source_path):
            shutil.copy2(source_path, destination_path)
        elif file_or_folder in destination_only_files:
            print(f"Warning: {file_or_folder} is not a build output, keeping the existing copy in {destination_folder}.")
        else:
            failed.append(f"{file_or_folder} is missing in {source_folder}")

    if failed:
        print("[X] Refuse to release, build artifacts are incomplete:")
        for item in failed:
            print(f"    {item}")
        return False
    return True



def main():
    parser = argparse.ArgumentParser(description="Deploy and optionally sign binaries.")
    parser.add_argument("--sign", action="store_true", help="Sign all exe files after copying")
    parser.add_argument("--src_folder", type=str, default=str(ROOT / "bin" / "Release" / "x64"), help="Source folder for binaries")
    parser.add_argument("--dest-folder", type=str, default=None, help="Staging folder for release binaries")
    parser.add_argument("--contour-bin", type=str, default=None,
                        help="Folder holding the contour-built terminal.dll (default: derived from --src_folder)")
    parser.add_argument("--version", type=str, required=True, help="Version number for the release")
    args = parser.parse_args()

    # 源目录和目标目录
    source_folder = str(Path(args.src_folder).resolve())
    if args.dest_folder:
        destination_folder = str(Path(args.dest_folder).resolve())
    else:
        destination_folder = str(ROOT / "release" / ("prettytext_gitee" if args.sign else "PrettyText"))
    Path(destination_folder).mkdir(parents=True, exist_ok=True)

    # 由本工程构建产出，必须存在且必须比版本头文件新
    build_outputs = [
        "crbase.dll",
        "EditorApp.dll",
        "EditorModel.dll",
        "elements.dll",
        "ElementUI.dll",
        "PrettyRes.dll",
        "PrettyText.exe",
        "PrettyUtils.dll",
        "terminal.dll",
        "TreeSitterCore.dll",
        "PrettyColorPicker.exe",
        "PrettyScreenShot.exe",
        # Explorer index service: the app launches it from its own folder, and
        # the NSIS "File *.exe" step picks it up from the staging folder.
        "prettytext_srv.exe"
    ]

    # Grammar DLLs are plugins: the whole tree-sitter-plugin directory is copied
    # so the installer can ship the Min (baseline) or Full subset. Keep the list
    # in sync with scripts/syntax_plugins.py.
    plugin_dir = "tree-sitter-plugin"
    plugin_dlls = [
        "TreeSitterC.dll",
        "TreeSitterCmake.dll",
        "TreeSitterCpp.dll",
        "TreeSitterRust.dll",
        "TreeSitterJson.dll",
        "TreeSitterXml.dll",
        "TreeSitterJavascript.dll",
        "TreeSitterTypescript.dll",
        "TreeSitterTsx.dll",
        "TreeSitterVue.dll",
        "TreeSitterHtml.dll",
        "TreeSitterCss.dll",
        "TreeSitterPython.dll",
        "TreeSitterBash.dll",
        "TreeSitterSql.dll",
        "TreeSitterPowershell.dll",
        "TreeSitterBatch.dll",
        "TreeSitterProto.dll",
        "TreeSitterMarkdown.dll",
        "TreeSitterYaml.dll",
    ]

    # 由其它步骤放入输出目录的预编译依赖，只要求存在
    prebuilt_assets = [
        "Conpty.dll",
        "libcrypto-3-x64.dll",
        "libcurl.dll",
        "OpenConsole.exe",
        # In-process ConPTY provider that terminal.dll loads by name. Copied
        # into the build output by release_to_{public,zoom}.bat.
        "conpty_inproc.dll",
        "sqlite3.dll",
        "tinyxml2.dll",
        "zstd.dll",
        "WebView2Loader.dll",
        "7z.exe",
        "7z.dll",
    ]

    # vcpkg port versions may produce different runtime DLL names. Ship
    # whichever naming scheme the current build staged.
    runtime_dll_groups = [
        ("minizip.dll", "libminizip.dll"),
        ("zlib1.dll", "libz.dll"),
        ("cpr.dll",),  # optional: older cpr builds are static/header-only
    ]
    for group in runtime_dll_groups:
        present = [
            name for name in group
            if os.path.isfile(os.path.join(source_folder, name))
        ]
        if present:
            prebuilt_assets.extend(present)
        elif group != ("cpr.dll",):
            print("[X] Refuse to release: missing runtime dependency, expected one of: "
                  + ", ".join(group))
            sys.exit(2)

    # 只存在于发布目录、不由构建产出的文件
    destination_only_files = []

    # VS2022 /MD runtime: the release .bat files copy the three imported MSVC 14.x CRT
    # DLLs from VCToolsRedistDir into the build output. Discover them by name so an
    # extra DLL copied later is still shipped. NSIS `File "${F_PATH}\*.dll"` installs
    # them next to PrettyText.exe, so a clean Windows install needs no separate VC
    # redistributable (and the per-user installer needs no elevation).
    def is_msvc_crt_dll(name):
        lower = name.lower()
        return lower.endswith(".dll") and lower.startswith(
            ("msvcp140", "vcruntime140", "concrt140", "vccorlib140")
        )

    crt_dlls = sorted(
        name for name in os.listdir(source_folder) if is_msvc_crt_dll(name)
    ) if os.path.isdir(source_folder) else []
    if not crt_dlls:
        print("[X] Refuse to release: no MSVC runtime DLLs found in " + source_folder)
        sys.exit(2)
    prebuilt_assets.extend(crt_dlls)

    files_to_copy = build_outputs + prebuilt_assets + destination_only_files

    # 生成版本目录，存放 pdb / exe / dll
    version = args.version
    print("version:", version)

    remove_stale_artifacts(source_folder)
    remove_stale_artifacts(destination_folder)
    remove_stale_grammar_dlls(source_folder)
    remove_stale_grammar_dlls(destination_folder)

    if not copy_terminal_dll(source_folder, args.contour_bin):
        sys.exit(2)

    if not check_build_freshness(
            source_folder,
            build_outputs + [os.path.join(plugin_dir, name) for name in plugin_dlls]):
        sys.exit(2)

    # 复制主要文件。产物不完整时直接终止，避免生成混装旧文件的安装包
    if not copy_files(source_folder, destination_folder, files_to_copy, destination_only_files):
        sys.exit(2)

    # Microsoft requires the redistribution notice to accompany the app-local CRT DLLs.
    # NSIS installs it from the staging folder next to PrettyText.exe.
    license_src = Path(__file__).resolve().parents[1] / "install" / "MSVC_Runtime_License.txt"
    if not license_src.is_file():
        print("[X] Missing CRT license notice: " + str(license_src))
        sys.exit(2)
    shutil.copy2(license_src, os.path.join(destination_folder, license_src.name))

    logo_src = ROOT / "install" / "logo.ico"
    if not logo_src.is_file():
        print("[X] Missing installer logo: " + str(logo_src))
        sys.exit(2)
    shutil.copy2(logo_src, os.path.join(destination_folder, "logo.ico"))

    # Replace (not merge) the destination plugin directory so a grammar removed
    # in this build cannot leak into the Full installer from an earlier release.
    dest_plugin_dir = os.path.join(destination_folder, plugin_dir)
    if os.path.isdir(dest_plugin_dir):
        shutil.rmtree(dest_plugin_dir)
    if not copy_files(source_folder, destination_folder, [plugin_dir], ()):
        sys.exit(2)

    dist_version_dir = str(ROOT / "release" / "pdb" / version)
   
    os.makedirs(dist_version_dir, exist_ok=True)
    copy_files_by_extension(source_folder, dist_version_dir, ".pdb")
    copy_files_by_extension(source_folder, dist_version_dir, ".exe")
    copy_files_by_extension(source_folder, dist_version_dir, ".dll")

    # 如果开启签名参数，执行 sign.bat
    if args.sign:
        print("Signing enabled. Running sign.bat for exe files...")
        dir_info = os.walk(destination_folder)
        for path, dir_list, file_list in dir_info:
            for file_name in file_list:
                if file_name in files_to_copy and file_name.endswith(".exe"):
                    full_path = os.path.join(path, file_name)
                    print(f"Signing {full_path}")
                    # `call` runs the batch file in the same cmd and keeps its exit
                    # code: a failed signature must abort the release instead of
                    # silently publishing unsigned binaries.
                    result = subprocess.run(f'call sign.bat "{full_path}"', shell=True)
                    if result.returncode != 0:
                        print(f"[X] Signing failed (exit {result.returncode}): {full_path}")
                        sys.exit(3)

        webview_agent_folder = str(ROOT / "release" / "webview-agent")
        if not copy_files(destination_folder, webview_agent_folder, files_to_copy, destination_only_files):
            sys.exit(2)
        os.replace(os.path.join(webview_agent_folder, "PrettyText.exe"),
                   os.path.join(webview_agent_folder, "zWebView2Agent.exe"))
    else:
        print("Skipping signing step (no --sign parameter provided).")

    git_folder = str(ROOT / "release" / "webview-agent")
    remove_stale_artifacts(git_folder)
    if args.sign:
        # zWebView2Agent uses the same syntax loader, so it needs the same
        # plugin tree. Drop legacy root-level grammars and replace the plugin
        # directory wholesale to avoid mixing DLLs from an older build.
        remove_stale_grammar_dlls(git_folder)
        dest_plugins = os.path.join(git_folder, plugin_dir)
        if os.path.isdir(dest_plugins):
            shutil.rmtree(dest_plugins)
        if not copy_files(destination_folder, git_folder, [plugin_dir], ()):
            sys.exit(2)

        git_commands = [
            ["git", "-C", git_folder, "status"],
            ["git", "-C", git_folder, "add", "."],
            ["git", "-C", git_folder, "commit", "-m", "up", "-a"],
            ["git", "-C", git_folder, "push"]
        ]
    
        for cmd in git_commands:
            run_git_command(cmd)

if __name__ == "__main__":
    main()

