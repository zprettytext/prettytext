#!/usr/bin/env python3
"""Convert an Xcode *.dvtcolortheme (XML plist) into a PrettyText theme JSON.

A .dvtcolortheme only carries source-editor colours (background, caret,
selection, and a dict of `xcode.syntax.*` colours). Everything else the editor
theme needs (window/panel chrome, markdown, settings, per-app overrides) is
inherited from a base theme (default: projects/PrettyRes/json/theme/dark.json).

The syntax colours fill the editor-oriented ColorId names the ThemeLoader
accepts (see projects/PrettyUtils/ui/theme/ThemeLoader.cpp, kColorKeys).

Usage:
  python scripts/dvtcolortheme_to_theme.py DarkAndSmooth.dvtcolortheme \
      -o projects/PrettyRes/json/theme/dark-and-smooth.json \
      --id dark-and-smooth --name "Dark and Smooth"

Drop the result into  <AppData>/setting/themes/<id>.json  (ThemeManager::Scan
picks up every *.json there) or ship it via projects/PrettyRes/res.rc.
"""
import argparse
import json
import os
import plistlib
import sys

REPO_THEME_DIR = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "projects", "PrettyRes", "json", "theme"
)
DEFAULT_BASE = os.path.join(REPO_THEME_DIR, "dark.json")

# Xcode syntax key -> PrettyText theme color name (ColorId spelling).
# Later entries win, so a duplicate target keeps the more specific key; the
# `.system` variants are usually the same as their base (Xcode's builtin tint),
# and we only keep the one that has a dedicated slot (EditorVariableKnown).
SYNTAX_MAP = {
    "xcode.syntax.plain": "EditorFront",
    "xcode.syntax.comment": "EditorComment",
    "xcode.syntax.comment.doc": "EditorComment",
    "xcode.syntax.keyword": "EditorKeyword",
    "xcode.syntax.character": "EditorString",  # before `string` so `string` wins
    "xcode.syntax.string": "EditorString",
    "xcode.syntax.number": "EditorNumber",
    "xcode.syntax.preprocessor": "EditorPreprocessor",
    "xcode.syntax.identifier.variable": "EditorVariable",
    "xcode.syntax.identifier.variable.system": "EditorVariableKnown",
    "xcode.syntax.identifier.function": "EditorFunctionCall",
    "xcode.syntax.identifier.type": "EditorType",
    "xcode.syntax.identifier.class": "EditorType",
    "xcode.syntax.identifier.constant": "EditorConstant",
    "xcode.syntax.identifier.macro": "EditorPreprocessor",
    "xcode.syntax.attribute": "EditorAttribute",
    # xcode.syntax.url has no matching ColorId here; the URL tint is applied at
    # draw time (LineDrawer::DrawHttplink), so do not map it (it would clobber
    # the identifier colours).
}


def parse_color(text):
    """'0.45 0.58 0.66 1' -> (r, g, b) 0..255."""
    parts = [float(x) for x in text.split()]
    if len(parts) < 3:
        return None
    return tuple(int(round(max(0.0, min(1.0, parts[i])) * 255)) for i in range(3))


def to_hex(rgb):
    return "#{:02X}{:02X}{:02X}".format(rgb[0], rgb[1], rgb[2])


def mix(a, b, t):
    return tuple(int(round(a[i] * (1.0 - t) + b[i] * t)) for i in range(3))


def luminance(rgb):
    return (0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]) / 255.0


def build(dvt, base):
    global_colors = base.setdefault("global", {}).setdefault("colors", {})

    syntax = dvt.get("DVTSourceTextSyntaxColors", {}) or {}
    background = parse_color(dvt.get("DVTSourceTextBackground", "0.1 0.1 0.1 1"))
    selection = parse_color(dvt.get("DVTSourceTextSelectionColor", "0.2 0.2 0.2 1"))
    caret = parse_color(dvt.get("DVTSourceTextInsertionPointColor", "0.8 0.8 0.8 1"))
    invisibles = parse_color(dvt.get("DVTSourceTextInvisiblesColor", "0.5 0.5 0.5 1"))
    plain = parse_color(syntax.get("xcode.syntax.plain", "0.6 0.6 0.6 1"))
    white = (255, 255, 255)

    # 1. Syntax colors exactly as the theme defines them.
    resolved = {}
    for key, name in SYNTAX_MAP.items():
        if key in syntax:
            resolved[name] = parse_color(syntax[key])
    for name, rgb in resolved.items():
        if rgb is not None:
            global_colors[name] = to_hex(rgb)

    # 2. Fill the ColorIds Xcode has no direct equivalent for.
    front = resolved.get("EditorFront", plain)
    function = resolved.get("EditorFunctionDef") or resolved.get("EditorFunctionCall") or front
    global_colors["EditorFunction"] = to_hex(function)
    global_colors["EditorFunctionDef"] = to_hex(function)
    global_colors["EditorFunctionDec"] = to_hex(function)
    global_colors["EditorOperator"] = to_hex(front)
    global_colors["EditorPunctuation"] = to_hex(mix(front, background, 0.15))

    # 3. Editor chrome derived from background / front / caret / selection.
    global_colors["EditorBack"] = to_hex(background)
    global_colors["EditorFront"] = to_hex(front)
    global_colors["EditorCursor"] = to_hex(caret)
    global_colors["EditorSelectionBack"] = to_hex(selection)
    global_colors["EditorSelectionFront"] = to_hex(mix(front, white, 0.45))
    global_colors["EditorWhitespace"] = to_hex(mix(background, invisibles, 0.45))
    global_colors["EditorIndentGuide"] = to_hex(mix(background, front, 0.15))
    global_colors["EditorLineNumber"] = to_hex(mix(background, front, 0.40))
    global_colors["EditorLineNumberActive"] = to_hex(front)
    global_colors["EditorCurrentLine"] = to_hex(mix(background, front, 0.08))
    global_colors["EditorBracketMatch"] = to_hex(mix(background, front, 0.20))
    global_colors["EditorHighlightFront"] = to_hex(mix(front, white, 0.60))
    global_colors["EditorHighlightBack"] = to_hex(mix(background, front, 0.25))
    global_colors["EditorSearchLabel"] = to_hex(mix(background, front, 0.50))

    # 4. Keep the rest of the editor surfaces cohesive with the new background.
    global_colors["WindowBack"] = to_hex(background)
    global_colors["MarkdownBack"] = to_hex(background)
    global_colors["MarkdownFront"] = to_hex(front)

    base["isDark"] = luminance(background) < 0.5
    return base


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", help="input .dvtcolortheme")
    ap.add_argument("-o", "--output", help="output theme JSON (default: <id>.json next to the base theme)")
    ap.add_argument("--id", default=None, help="theme id (default: input file stem, lowercased)")
    ap.add_argument("--name", default=None, help="display name (default: id)")
    ap.add_argument("--base", default=DEFAULT_BASE, help="base theme JSON to inherit from")
    args = ap.parse_args(argv)

    with open(args.input, "rb") as f:
        dvt = plistlib.load(f)
    with open(args.base, encoding="utf-8") as f:
        base = json.load(f)

    theme_id = args.id or os.path.splitext(os.path.basename(args.input))[0].lower()
    theme_name = args.name or theme_id
    out = args.output or os.path.join(REPO_THEME_DIR, theme_id + ".json")

    base["id"] = theme_id
    base["name"] = theme_name
    base.setdefault("version", "1.0.0")
    theme = build(dvt, base)

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(theme, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print("wrote", out, "(id =", theme_id + ", dark =", theme["isDark"], ")")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
