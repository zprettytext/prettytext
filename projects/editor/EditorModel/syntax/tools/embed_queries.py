#!/usr/bin/env python3
"""Regenerate EmbeddedQueries.h from the vendored tree-sitter query files.

Usage (from the repository root):
    python projects/editor/EditorModel/syntax/tools/embed_queries.py

The C++ and C++ queries are embedded as raw string literals so SyntaxService
does not depend on the working directory or on files shipped next to the exe.
"""
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
SYNTAX = HERE.parent
ROOT = SYNTAX.parents[3]
THIRD_PARTY = ROOT / "3rdparty" / "tree-sitter"
OUT = SYNTAX / "EmbeddedQueries.h"

SOURCES = [
    ("kQueryC", THIRD_PARTY / "tree-sitter-c" / "queries" / "highlights.scm",
     "tree-sitter-c v0.24.2 : queries/highlights.scm"),
    ("kQueryCpp", THIRD_PARTY / "tree-sitter-cpp" / "queries" / "highlights.scm",
     "tree-sitter-cpp v0.23.4 : queries/highlights.scm"),
    ("kFoldC", SYNTAX / "queries" / "fold-c.scm",
     "C fold regions"),
    ("kFoldCpp", SYNTAX / "queries" / "fold-cpp.scm",
     "C++ fold regions"),
    ("kQueryCmake", SYNTAX / "queries" / "highlights-cmake.scm",
     "CMake highlight query (local override of tree-sitter-cmake v0.7.5)"),
    ("kFoldCmake",
     THIRD_PARTY / "tree-sitter-basic-language" / "cmake" / "queries" / "folds.scm",
     "CMake fold regions"),
    ("kQueryRust", THIRD_PARTY / "tree-sitter-rust" / "queries" / "highlights.scm",
     "tree-sitter-rust v0.24.0 : queries/highlights.scm"),
    ("kFoldRust", SYNTAX / "queries" / "fold-rust.scm",
     "Rust fold regions"),
    ("kQueryJson", SYNTAX / "queries" / "highlights-json.scm",
     "JSON highlight query (local override)"),
    ("kFoldJson", SYNTAX / "queries" / "fold-json.scm",
     "JSON fold regions"),
    ("kQueryXml", THIRD_PARTY / "tree-sitter-basic-language" / "xml" / "queries" / "highlights.scm",
     "tree-sitter-grammars/tree-sitter-xml v0.7.0 : xml/highlights.scm"),
    ("kFoldXml", SYNTAX / "queries" / "fold-xml.scm",
     "XML fold regions"),
    ("kQueryYaml", THIRD_PARTY / "tree-sitter-basic-language" / "yaml" / "queries" / "highlights.scm",
     "tree-sitter-grammars/tree-sitter-yaml v0.7.2 : queries/highlights.scm"),
    ("kFoldYaml", SYNTAX / "queries" / "fold-yaml.scm",
     "YAML fold regions"),
    ("kQueryJavascript",
     THIRD_PARTY / "tree-sitter-basic-language" / "javascript" / "queries" / "highlights.scm",
     "tree-sitter-javascript v0.25.0 : queries/highlights.scm"),
    ("kQueryJavascriptJsx",
     THIRD_PARTY / "tree-sitter-basic-language" / "javascript" / "queries" / "highlights-jsx.scm",
     "tree-sitter-javascript v0.25.0 : queries/highlights-jsx.scm"),
    ("kQueryJavascriptParams",
     THIRD_PARTY / "tree-sitter-basic-language" / "javascript" / "queries" / "highlights-params.scm",
     "tree-sitter-javascript v0.25.0 : queries/highlights-params.scm"),
    ("kFoldJavascript", SYNTAX / "queries" / "fold-javascript.scm",
     "JavaScript fold regions"),
    ("kQueryTypescript",
     THIRD_PARTY / "tree-sitter-basic-language" / "typescript" / "queries" / "highlights.scm",
     "tree-sitter-typescript v0.23.2 : queries/highlights.scm (TypeScript-specific)"),
    ("kFoldTypescript", SYNTAX / "queries" / "fold-typescript.scm",
     "TypeScript fold regions"),
    ("kQueryHtml",
     THIRD_PARTY / "tree-sitter-basic-language" / "html" / "queries" / "highlights.scm",
     "tree-sitter-html v0.23.2 : queries/highlights.scm"),
    ("kFoldHtml", SYNTAX / "queries" / "fold-html.scm",
     "HTML fold regions"),
    ("kQueryCss",
     THIRD_PARTY / "tree-sitter-basic-language" / "css" / "queries" / "highlights.scm",
     "tree-sitter-css v0.25.0 : queries/highlights.scm"),
    ("kFoldCss", SYNTAX / "queries" / "fold-css.scm",
     "CSS fold regions"),
    ("kQueryPython",
     THIRD_PARTY / "tree-sitter-basic-language" / "python" / "queries" / "highlights.scm",
     "tree-sitter-python v0.25.0 : queries/highlights.scm"),
    ("kFoldPython", SYNTAX / "queries" / "fold-python.scm",
     "Python fold regions"),
    ("kQueryBash",
     THIRD_PARTY / "tree-sitter-basic-language" / "bash" / "queries" / "highlights.scm",
     "tree-sitter-bash v0.25.1 : queries/highlights.scm"),
    ("kFoldBash", SYNTAX / "queries" / "fold-bash.scm",
     "Bash fold regions"),
    ("kQuerySql",
     THIRD_PARTY / "tree-sitter-extern-language" / "sql" / "queries" / "highlights.scm",
     "@derekstride/tree-sitter-sql v0.3.11 : queries/highlights.scm"),
    ("kFoldSql", SYNTAX / "queries" / "fold-sql.scm",
     "SQL fold regions"),
    ("kQueryBatch",
     THIRD_PARTY / "tree-sitter-extern-language" / "batch" / "queries" / "highlights.scm",
     "tree-sitter-batch v0.11.1 : queries/highlights.scm"),
    ("kFoldBatch", SYNTAX / "queries" / "fold-batch.scm",
     "Batch fold regions"),
    ("kQueryPowershell",
     THIRD_PARTY / "tree-sitter-extern-language" / "powershell" / "queries" / "highlights.scm",
     "tree-sitter-powershell v0.26.4 : queries/highlights.scm"),
    ("kFoldPowershell", SYNTAX / "queries" / "fold-powershell.scm",
     "PowerShell fold regions"),
    ("kQueryProto",
     THIRD_PARTY / "tree-sitter-basic-language" / "proto" / "queries" / "highlights.scm",
     "tree-sitter-proto 0.1.0 : queries/highlights.scm"),
    ("kQueryProtoExtra", SYNTAX / "queries" / "highlights-proto-extra.scm",
     "Proto extras (field/enum/oneof names, stream)"),
    ("kFoldProto",
     THIRD_PARTY / "tree-sitter-basic-language" / "proto" / "queries" / "folds.scm",
     "Proto fold regions"),
    ("kQueryMarkdown", THIRD_PARTY / "tree-sitter-markdown" / "queries" / "highlights.scm",
     "tree-sitter-markdown v0.5.3 : queries/highlights.scm"),
    ("kQueryMarkdownInline",
     THIRD_PARTY / "tree-sitter-markdown" / "inline" / "queries" / "highlights.scm",
     "tree-sitter-markdown v0.5.3 : inline/queries/highlights.scm"),
    ("kFoldMarkdown", SYNTAX / "queries" / "fold-markdown.scm",
     "Markdown fold regions"),
    ("kQueryVueHtmlTags",
     THIRD_PARTY / "tree-sitter-vue" / "queries" / "html_tags" / "highlights.scm",
     "tree-sitter-vue v0.1.0 : queries/html_tags/highlights.scm"),
    ("kQueryVue",
     THIRD_PARTY / "tree-sitter-vue" / "queries" / "vue" / "highlights.scm",
     "tree-sitter-vue v0.1.0 : queries/vue/highlights.scm"),
    ("kFoldVue",
     THIRD_PARTY / "tree-sitter-vue" / "queries" / "vue" / "folds.scm",
     "Vue fold regions"),
]

DELIM = "SCM"


def main() -> None:
    lines = [
        "// AUTO-GENERATED by tools/embed_queries.py -- do not edit by hand.",
        "#pragma once",
        "",
        "namespace syntax {",
        "namespace embedded {",
        "",
    ]
    for name, path, comment in SOURCES:
        text = path.read_text(encoding="utf-8")
        assert f"){DELIM}\"" not in text, f"raw delimiter collision in {path}"
        lines.append(f"// {comment}")
        lines.append(f"inline constexpr char {name}[] = R\"{DELIM}({text}){DELIM}\";")
        lines.append("")
    lines += [
        "}  // namespace embedded",
        "}  // namespace syntax",
        "",
    ]
    OUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
