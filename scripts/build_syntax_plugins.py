#!/usr/bin/env python3
"""Package tree-sitter grammars into per-language plugin packages + manifest.

Usage (from the repository root):
    # Package already-built DLLs from bin/FinalRelease/x64
    python scripts/build_syntax_plugins.py

    # Build the plugin projects first, then package
    python scripts/build_syntax_plugins.py --build

    python scripts/build_syntax_plugins.py --config Release --out release/syntax-plugins

Output layout (ready to sync to the R2 bucket "prettytext-plugin"):
    <out>/manifest.json
    <out>/<id>-<version>.zip

Each zip:
    manifest.json                 single-plugin metadata
    tree_sitter_<id>.dll          grammar (renamed from the built output)
    queries/*.scm                 highlights (in composition order) + fold
    LICENSE.txt                   upstream license
    README.txt                    source / version attribution
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import subprocess
import sys
import zipfile
from datetime import datetime, timezone

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))

import syntax_plugins as reg  # noqa: E402

# Fixed timestamp so re-running with unchanged inputs yields identical zips.
_ZIP_DATE = (2026, 1, 1, 0, 0, 0)

# Set once per run by _run_id().
_RUN_ID: str | None = None


def plugin_manifest(plugin: reg.Plugin, file_name: str) -> dict:
    entry = {
        "version": plugin.version,
        "file": file_name,
        "entry": plugin.entry,
        "dll": plugin.dll,
        "languages": plugin.languages,
        "requires": plugin.requires,
        "highlights": [q.as_ for q in plugin.highlights],
    }
    if plugin.fold is not None:
        entry["fold"] = plugin.fold.as_
    if plugin.extra_entries:
        entry["extra_entries"] = plugin.extra_entries
    if plugin.injections:
        entry["injections"] = [
            {
                "language": inj.language,
                "queries": [q.as_ for q in inj.queries],
                "range": inj.range,
            }
            for inj in plugin.injections
        ]
    return entry


def _zip_write(path: pathlib.Path, arcname: str, data: bytes) -> None:
    info = zipfile.ZipInfo(arcname, date_time=_ZIP_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    path.writestr(info, data)


def _payload_parts(plugin: reg.Plugin, built: pathlib.Path) -> list[tuple[str, bytes]]:
    """The (name, bytes) pairs that make up a package, excluding manifest.json."""
    parts = [(plugin.dll, built.read_bytes())]
    queries = list(plugin.highlights)
    for injection in plugin.injections:
        queries.extend(injection.queries)
    if plugin.fold is not None:
        queries.append(plugin.fold)
    for query in queries:
        src = ROOT / query.src
        if not src.is_file():
            raise SystemExit(f"[X] missing query for plugin '{plugin.id}': {src}")
        parts.append((query.as_, src.read_bytes()))
    if plugin.license is not None:
        lic = ROOT / plugin.license
        if not lic.is_file():
            raise SystemExit(f"[X] missing license for plugin '{plugin.id}': {lic}")
        parts.append(("LICENSE.txt", lic.read_bytes()))
    return parts


def _run_id() -> str:
    """UTC stamp shared by every package produced in one run.

    The zip container bytes depend on the Python/zlib that produced them, so the
    payload hash alone is not a safe URL key across build environments. A per-run
    id guarantees a fresh URL whenever packages are (re)published, which keeps
    the CDN from ever serving stale content under a reused name.
    """
    global _RUN_ID
    if _RUN_ID is None:
        _RUN_ID = datetime.now(timezone.utc).strftime("%Y%m%d%H%M%S")
    return _RUN_ID


def package_plugin(plugin: reg.Plugin, build_dir: pathlib.Path, out_dir: pathlib.Path) -> dict:
    built = build_dir / plugin.built_dll
    if not built.is_file():
        raise SystemExit(
            f"[X] missing built DLL for plugin '{plugin.id}': {built}\n"
            f"    build the solution (or pass --build) first."
        )

    parts = _payload_parts(plugin, built)
    # Content-addressed URL: the run id changes on every publish so a cached copy
    # under an old name can never be served for new content.
    file_name = f"{plugin.id}-{plugin.version}-{_run_id()}.zip"
    manifest = plugin_manifest(plugin, file_name)
    package = out_dir / file_name

    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name, data in parts:
            _zip_write(zf, name, data)

        readme = (
            f"{plugin.id} grammar package\n"
            f"version: {plugin.version}\n"
            f"tree-sitter grammar ABI: {reg.ABI}\n"
            f"entry point: {plugin.entry}\n"
        )
        if plugin.extra_entries:
            readme += "extra entry points: " + ", ".join(
                f"{k}={v}" for k, v in plugin.extra_entries.items()
            ) + "\n"
        _zip_write(zf, "README.txt", readme.encode("utf-8"))

        # Single-plugin manifest (for offline import).
        single = {
            "schema": reg.SCHEMA,
            "abi": reg.ABI,
            "id": plugin.id,
            **manifest,
        }
        _zip_write(zf, "manifest.json", json.dumps(single, indent=2).encode("utf-8"))

    data = package.read_bytes()
    manifest["size"] = len(data)
    manifest["sha256"] = hashlib.sha256(data).hexdigest()
    print(f"  {file_name:44s} {len(data):>9,d} B  {manifest['sha256'][:16]}...")
    return manifest


def build_projects(config: str, platform: str) -> None:
    """Build every grammar plugin project (opt-in, standalone plugin release)."""
    vswhere = pathlib.Path(
        r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    )
    msbuild = None
    if vswhere.is_file():
        out = subprocess.check_output(
            [str(vswhere), "-latest", "-requires", "Microsoft.Component.MSBuild",
             "-find", r"MSBuild\**\Bin\MSBuild.exe"],
            text=True,
        ).strip().splitlines()
        if out:
            msbuild = out[0]
    if not msbuild:
        raise SystemExit("[X] MSBuild not found; build the solution manually.")

    # The props resolve OutDir/include paths through $(SolutionDir).
    solution_dir = str(ROOT / "build") + "\\"
    for plugin in reg.PLUGINS:
        project = ROOT / plugin.project_path
        if not project.is_file():
            raise SystemExit(f"[X] project not found: {project}")
        print(f"building {project.relative_to(ROOT)} ...")
        result = subprocess.run(
            [msbuild, str(project),
             f"-p:Configuration={config}", f"-p:Platform={platform}",
             f"-p:SolutionDir={solution_dir}",
             "-m", "-nologo", "-v:minimal"],
        )
        if result.returncode != 0:
            raise SystemExit(f"[X] build failed: {plugin.name}")


def main() -> None:
    parser = argparse.ArgumentParser(description="Package tree-sitter language plugins.")
    parser.add_argument("--config", default="FinalRelease", help="build configuration")
    parser.add_argument("--platform", default="x64")
    parser.add_argument("--bin", default=None, help="directory containing the built DLLs")
    parser.add_argument("--out", default="release/syntax-plugins", help="output directory")
    parser.add_argument("--build", action="store_true", help="build plugin projects first")
    args = parser.parse_args()

    build_dir = (
        pathlib.Path(args.bin)
        if args.bin
        else ROOT / "bin" / args.config / args.platform / reg.PLUGIN_DIR_NAME
    )
    out_dir = (ROOT / args.out).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    # Remove packages from a previous run so the folder exactly matches the
    # manifest (content-addressed names change whenever the payload changes).
    for stale in out_dir.glob("*.zip"):
        stale.unlink()
    (out_dir / "manifest.json").unlink(missing_ok=True)

    if args.build:
        build_projects(args.config, args.platform)

    print(f"packaging from {build_dir}")
    print(f"          to   {out_dir}")

    plugins = {}
    for plugin in reg.PLUGINS:
        plugins[plugin.id] = package_plugin(plugin, build_dir, out_dir)

    manifest = {
        "schema": reg.SCHEMA,
        "abi": reg.ABI,
        "generated_at": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "base_url": reg.BASE_URL,
        "plugins": plugins,
    }
    (out_dir / "manifest.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    total = sum(p["size"] for p in plugins.values())
    print(f"\nmanifest.json written ({len(plugins)} plugins, {total:,d} B packaged)")


if __name__ == "__main__":
    main()
