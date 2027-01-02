import argparse
import json
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

MIN_PLUGINS = ("TreeSitterJson.dll", "TreeSitterXml.dll", "TreeSitterMarkdown.dll")


def create_portable_zip(source_dir: Path, pack_type: str, target_path: Path, version: str) -> bool:
    """Create a portable archive that runs after extracting."""
    if not (source_dir / "PrettyText.exe").is_file():
        print(f"[X] portable source is missing PrettyText.exe: {source_dir}")
        return False

    root_files = sorted(
        p for p in source_dir.iterdir()
        if p.is_file() and (p.suffix.lower() in (".exe", ".dll") or p.name == "MSVC_Runtime_License.txt")
    )
    plugin_dir = source_dir / "tree-sitter-plugin"
    if not plugin_dir.is_dir():
        print(f"[X] portable source is missing plugin folder: {plugin_dir}")
        return False

    plugins = sorted(plugin_dir.glob("*.dll"))
    if pack_type == "Min":
        by_name = {p.name: p for p in plugins}
        missing = [name for name in MIN_PLUGINS if name not in by_name]
        if missing:
            print(f"[X] portable Min package is missing plugins: {', '.join(missing)}")
            return False
        plugins = [by_name[name] for name in MIN_PLUGINS]
    elif not plugins:
        print(f"[X] portable Full package has no plugins in: {plugin_dir}")
        return False

    readme = (
        "PrettyText portable package\r\n"
        f"Version: {version}\r\n"
        "\r\n"
        "1. Extract this archive to any folder.\r\n"
        "2. Run PrettyText.exe. No installation is required.\r\n"
        "\r\n"
        "User settings and data are stored under %APPDATA%\\prettytext.\r\n"
        "Project: https://github.com/zprettytext/prettytext\r\n"
    )

    target_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(target_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for path in root_files:
            zf.write(path, f"PrettyText/{path.name}")
        for path in plugins:
            zf.write(path, f"PrettyText/tree-sitter-plugin/{path.name}")
        zf.writestr("PrettyText/README.txt", readme.encode("utf-8"))
    return True


def main():
    parser = argparse.ArgumentParser(description="Build PrettyText installers with NSIS.")
    parser.add_argument("version", help="Version number, e.g. 0.7.5.390")
    parser.add_argument("install_type", nargs="?", default="1",
                        help="0 = Zoom, 1 = Public (default: 1)")
    parser.add_argument("--bin-path", default=None,
                        help="Staging folder with release binaries")
    parser.add_argument("--out-dir", default=None,
                        help="Output directory for versioned installers (default: release/client)")
    parser.add_argument("--no-latest", action="store_true",
                        help="Do not run generate-latest.js")
    parser.add_argument("--no-sync", action="store_true",
                        help="Do not run the server sync script")
    args = parser.parse_args()

    version = args.version
    is_public = args.install_type == "1"
    install_type = "Public" if is_public else "Zoom"
    install_flag = "/DINSTTYPE=Public" if is_public else "/DINSTTYPE=Zoom"

    if args.bin_path:
        bin_path = Path(args.bin_path).resolve()
    else:
        bin_path = ROOT / "release" / ("PrettyText" if is_public else "prettytext_gitee")
    if not bin_path.is_dir():
        print(f"[X] staging folder not found: {bin_path}")
        return 2

    nsi_path = ROOT / "install" / "prettytext_install.nsi"
    install_dir = nsi_path.parent
    release_folder = Path(args.out_dir).resolve() if args.out_dir else ROOT / "release" / "client"
    target_folder = release_folder / version
    target_folder.mkdir(parents=True, exist_ok=True)

    # Min ships the baseline grammars; Full ships every bundled grammar.
    packages = [
        ("Min", "PrettyTextInstallerMin.exe", f"prettytext_{version}_min.exe"),
        ("Full", "PrettyTextInstallerFull.exe", f"prettytext_{version}_full.exe"),
    ]
    portable_packages = [
        ("Min", f"prettytext_{version}_min_portable.zip"),
        ("Full", f"prettytext_{version}_full_portable.zip"),
    ]

    makensis = shutil.which("makensis") or shutil.which("makensis.exe")
    if not makensis:
        print("[X] makensis not found in PATH")
        return 2

    for pack_type, output_name, target_name in packages:
        print(f"[*] Calling makensis for {pack_type} ...")
        cmd = [
            makensis,
            install_flag,
            f"/DPACKTYPE={pack_type}",
            f"/DF_PATH={bin_path}",
            f"/DPRODUCT_VERSION={version}",
            str(nsi_path),
        ]
        result = subprocess.run(cmd, capture_output=True, text=True,
                                encoding="utf-8", errors="replace")
        if result.returncode != 0:
            print(f"[X] makensis ({pack_type}) failed:\n{result.stdout}\n{result.stderr}")
            return 3

        installer_output_path = install_dir / output_name
        if not installer_output_path.is_file():
            print(f"[X] installer was not produced: {installer_output_path}")
            return 4

        target_installer_path = target_folder / target_name
        shutil.copy2(installer_output_path, target_installer_path)
        print(f"[OK] {pack_type} installer: {target_installer_path}")

    for pack_type, target_name in portable_packages:
        target_zip = target_folder / target_name
        if not create_portable_zip(bin_path, pack_type, target_zip, version):
            return 4
        print(f"[OK] {pack_type} portable: {target_zip}")

    release_note = ROOT / "scripts" / "release-note.txt"
    if release_note.is_file():
        target_note = target_folder / f"release-note_{version}.txt"
        shutil.copy2(release_note, target_note)
        print(f"[OK] release note: {target_note}")

    config = {
        "version": version,
        "install_type": install_type,
        "packages": [pack for pack, _, _ in packages],
    }
    (target_folder / "config.json").write_text(
        json.dumps(config, indent=4, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"[OK] config.json: {target_folder / 'config.json'}")

    if not args.no_latest:
        generate_js = ROOT / "scripts" / "release" / "client" / "generate-latest.js"
        if not generate_js.is_file():
            print(f"[X] generate-latest.js not found: {generate_js}")
            return 5
        node = shutil.which("node")
        if not node:
            print("[X] node not found in PATH")
            return 5
        result = subprocess.run([node, str(generate_js)], capture_output=True, text=True,
                                encoding="utf-8", errors="replace")
        if result.returncode != 0:
            print(f"[X] generate-latest.js failed:\n{result.stdout}\n{result.stderr}")
            return 5
        print("[OK] latest.json generated")

    if not args.no_sync:
        sync_bat = ROOT / "scripts" / "release" / "client" / "sync_remote.bat"
        if not sync_bat.is_file():
            print(f"[X] sync script not found: {sync_bat}")
            return 6
        result = subprocess.run([str(sync_bat)], shell=True, capture_output=True, text=True,
                                encoding="utf-8", errors="replace")
        if result.returncode != 0:
            print(f"[X] sync_remote.bat failed:\n{result.stdout}\n{result.stderr}")
            return 6
        print("[OK] remote server synced")

    return 0


if __name__ == "__main__":
    sys.exit(main())
