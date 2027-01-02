#!/usr/bin/env python3
"""Regenerate TreeSitterCore.def from the vendored tree-sitter public header.

The tree-sitter runtime does not mark its public functions with
__declspec(dllexport), so the Windows DLL build needs an explicit module
definition file. Run this after upgrading tree-sitter:

    python projects/editor/EditorModel/syntax/tools/gen_core_def.py
"""
import pathlib
import re

HERE = pathlib.Path(__file__).resolve().parent
SYNTAX = HERE.parent
ROOT = SYNTAX.parents[3]
TREE_SITTER = ROOT / "3rdparty" / "tree-sitter"
API_H = TREE_SITTER / "tree-sitter" / "lib" / "include" / "tree_sitter" / "api.h"
OUT = TREE_SITTER / "tree-sitter" / "TreeSitterCore.def"

# Defined only when TREE_SITTER_FEATURE_WASM is enabled; the vendored build does
# not enable it, so exporting them would fail to link.
EXCLUDED = {
    "ts_wasm_store_new",
    "ts_wasm_store_language_count",
    "ts_wasm_store_load_language",
}


def main() -> None:
    text = API_H.read_text(encoding="utf-8")
    names = sorted(
        name
        for name in set(re.findall(r"\b(ts_[a-zA-Z0-9_]+)\s*\(", text))
        if name not in EXCLUDED
    )

    lines = ["LIBRARY TreeSitterCore", "EXPORTS"]
    lines += [f"    {name}" for name in names]
    lines.append("")
    OUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUT} ({len(names)} exports)")


if __name__ == "__main__":
    main()
