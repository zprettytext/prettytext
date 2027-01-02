#!/usr/bin/env python3
"""Stage runtime DLLs and prebuilt helpers into a build output folder."""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# Different vcpkg baselines/ports may name the same runtime DLLs differently
# (e.g. zlib 1.3 -> zlib1.dll vs zlib 1.4 -> libz.dll, minizip.dll vs
# libminizip.dll). Each entry is a list of accepted names; the required flag
# controls whether at least one of them must exist.
VCPKG_RUNTIME_DLL_GROUPS = [
    (["WebView2Loader.dll"], True),
    (["minizip.dll", "libminizip.dll"], True),
    (["zlib1.dll", "libz.dll"], True),
    (["libcurl.dll"], True),
    (["libcrypto-3-x64.dll"], True),
    (["sqlite3.dll"], True),
    (["tinyxml2.dll"], True),
    (["zstd.dll"], True),
    # cpr is header-only/static in older releases and a DLL in newer ones.
    (["cpr.dll"], False),
]

CRT_DLLS = ["msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"]


def find_vs_install() -> Path | None:
    for env_name in ("VSINSTALLDIR", "VSINSTALL"):
        value = os.environ.get(env_name)
        if value:
            candidate = Path(value)
            if candidate.is_dir():
                return candidate
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / \
        "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.is_file():
        try:
            base_cmd = [
                str(vswhere), "-latest", "-products", "*",
                "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property", "installationPath",
            ]
            out = subprocess.check_output(
                base_cmd[:-2] + ["-version", "[17.0,18.0)", "-property", "installationPath"],
                text=True,
            ).strip().splitlines()
            if not out:
                out = subprocess.check_output(base_cmd, text=True).strip().splitlines()
            if out:
                return Path(out[0])
        except Exception:
            pass
    return None


def find_vcpkg_root(explicit: str | None) -> Path | None:
    if explicit:
        return Path(explicit)
    if os.environ.get("VCPKG_ROOT"):
        return Path(os.environ["VCPKG_ROOT"])
    exe = shutil.which("vcpkg") or shutil.which("vcpkg.exe")
    if exe:
        return Path(exe).resolve().parent
    return None


def copy_required(src: Path, dst: Path, names: list[str], missing: list[str]) -> None:
    for name in names:
        source = src / name
        if not source.is_file():
            missing.append(f"{name} (from {src})")
            continue
        shutil.copy2(source, dst / name)


def copy_runtime_groups(src: Path, dst: Path, missing: list[str]) -> None:
    for candidates, required in VCPKG_RUNTIME_DLL_GROUPS:
        copied_any = False
        for name in candidates:
            source = src / name
            if source.is_file():
                shutil.copy2(source, dst / name)
                copied_any = True
        if copied_any:
            continue
        if any((dst / name).is_file() for name in candidates):
            continue
        if required:
            missing.append(f"{' or '.join(candidates)} (from {src})")


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage PrettyText runtime dependencies.")
    parser.add_argument("--config", default="FinalRelease", choices=["Release", "FinalRelease"])
    parser.add_argument("--src-folder", default=None, help="Output folder (default: bin/<config>/x64)")
    parser.add_argument("--vcpkg-root", default=None)
    parser.add_argument("--vs-install", default=None)
    args = parser.parse_args()

    out_dir = Path(args.src_folder).resolve() if args.src_folder else ROOT / "bin" / args.config / "x64"
    if not out_dir.is_dir():
        print(f"[X] output folder not found: {out_dir}")
        return 2

    prebuilt_dir = ROOT / "3rdparty" / "prebuilt" / "x64"
    if not prebuilt_dir.is_dir():
        print(f"[X] prebuilt asset folder not found: {prebuilt_dir}")
        return 2
    for source in prebuilt_dir.iterdir():
        if source.is_file():
            shutil.copy2(source, out_dir / source.name)
    print(f"[OK] prebuilt assets copied from {prebuilt_dir}")

    vcpkg_root = find_vcpkg_root(args.vcpkg_root)
    if vcpkg_root is None or not (vcpkg_root / "installed").is_dir():
        print("[X] vcpkg root not found; set VCPKG_ROOT or pass --vcpkg-root")
        return 2
    vcpkg_bin = vcpkg_root / "installed" / "x64-windows" / "bin"
    missing: list[str] = []
    copy_runtime_groups(vcpkg_bin, out_dir, missing)

    vs_install = Path(args.vs_install) if args.vs_install else find_vs_install()
    crt_dir = None
    if os.environ.get("VCToolsRedistDir"):
        candidate = Path(os.environ["VCToolsRedistDir"]) / "x64" / "Microsoft.VC143.CRT"
        if candidate.is_dir():
            crt_dir = candidate
    if crt_dir is None and vs_install is not None:
        redist_root = vs_install / "VC" / "Redist" / "MSVC"
        if redist_root.is_dir():
            candidates = sorted(redist_root.glob("*/x64/Microsoft.VC143.CRT"), reverse=True)
            if candidates:
                crt_dir = candidates[0]
    if crt_dir is None:
        missing.append("MSVC CRT redist folder (Microsoft.VC143.CRT)")
    else:
        copy_required(crt_dir, out_dir, CRT_DLLS, missing)

    corehost_config = "MinSizeRel" if args.config == "FinalRelease" else "Release"
    corehost_poc = ROOT / "external" / "console" / "corehost" / "build" / corehost_config / "poc_conpty.dll"
    if corehost_poc.is_file():
        shutil.copy2(corehost_poc, out_dir / "conpty_inproc.dll")
        print(f"[OK] conpty_inproc.dll copied from {corehost_poc}")
    elif not (out_dir / "conpty_inproc.dll").is_file():
        missing.append(f"conpty_inproc.dll (expected {corehost_poc})")

    if missing:
        print("[X] missing runtime dependencies:")
        for item in missing:
            print("    " + item)
        return 2
    print(f"[OK] runtime dependencies staged into {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
