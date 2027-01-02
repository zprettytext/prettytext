#!/usr/bin/env python3
"""Single source of truth for the tree-sitter language plugins.

Consumed by:
    scripts/gen_syntax_projects.py   -> generate per-language vcxproj
    scripts/build_syntax_plugins.py  -> package zips + manifest.json

All repository paths are relative to the repository root. Per-language
composition (which highlight files are concatenated, which injections are
applied) is described here and mirrored into the published manifest so the
client can add languages without a client release.

Keep this table sorted by ``id`` and keep ``entry`` in sync with the grammar's
exported symbol. The ``dll`` name is the name the file gets *inside* the plugin
package; the built DLL may use a different output name (see ``build_dll``).
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, List, Optional

# Bump when the manifest schema changes.
SCHEMA = 1

# tree-sitter grammar ABI (matches TreeSitterCore v0.26.11). This is the hard
# compatibility gate: plugins are served from an ABI-keyed channel.
ABI = 15

# Public plugin repository (Cloudflare R2 bucket "prettytext-plugin").
# Packages live in a grammar-ABI-keyed channel so a future ABI bump can add a
# parallel v<next> tree without breaking clients pinned to this ABI.
BASE_URL = f"https://plugin.prettytext.cc/tree-sitter/v{ABI}/"

# Subdirectory (relative to the build output root and to the install directory)
# that holds the grammar DLLs. Keep this in sync with
# TreeSitterLanguageLoader.cpp and the installer layout.
PLUGIN_DIR_NAME = "tree-sitter-plugin"

@dataclass(frozen=True)
class Query:
    src: str           # repository-relative source path
    as_: str           # path inside the plugin package


@dataclass(frozen=True)
class Injection:
    language: str
    queries: List[Query]
    range: str


@dataclass(frozen=True)
class Plugin:
    id: str
    name: str                       # vcxproj / project name
    dll: str                        # file name inside the package
    entry: str                      # exported entry point
    version: str                    # upstream version + build revision
    languages: List[str]            # normalized language aliases
    sources: List[str]              # repository-relative parser/scanner sources
    includes: List[str]             # repository-relative include directories
    highlights: List[Query]
    fold: Optional[Query] = None
    injections: List[Injection] = field(default_factory=list)
    requires: List[str] = field(default_factory=list)
    extra_entries: Dict[str, str] = field(default_factory=dict)
    license: Optional[str] = None
    build_dll: Optional[str] = None  # built DLL name when it differs from `dll`

    @property
    def built_dll(self) -> str:
        return self.build_dll or self.dll

    @property
    def project_path(self) -> str:
        """Repository-relative path of the vcxproj that builds this plugin."""
        if self.id in EXISTING_PROJECT_IDS:
            return f"3rdparty/tree-sitter/tree-sitter-{self.id}/{self.name}.vcxproj"
        return f"3rdparty/tree-sitter/plugins/{self.name}.vcxproj"


def _q(src: str, name: str) -> Query:
    return Query(src=src, as_=f"queries/{name}")


_FOLD = "projects/editor/EditorModel/syntax/queries"
_TS = "3rdparty/tree-sitter"

PLUGINS: List[Plugin] = [
    Plugin(
        id="bash",
        name="TreeSitterBash",
        dll="tree_sitter_bash.dll",
        entry="tree_sitter_bash",
        version="0.25.1-1",
        languages=["bash", "sh", "shell"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/bash/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/bash/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/bash/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/bash/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-bash.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/bash/LICENSE",
        build_dll="TreeSitterBash.dll",
    ),
    Plugin(
        id="batch",
        name="TreeSitterBatch",
        dll="tree_sitter_batch.dll",
        entry="tree_sitter_batch",
        version="0.11.1-1",
        languages=["batch", "bat", "cmd"],
        sources=[f"{_TS}/tree-sitter-extern-language/batch/src/parser.c"],
        includes=[f"{_TS}/tree-sitter-extern-language/batch/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-extern-language/batch/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-batch.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-extern-language/batch/LICENSE",
        build_dll="TreeSitterBatch.dll",
    ),
    Plugin(
        id="c",
        name="TreeSitterC",
        dll="tree_sitter_c.dll",
        entry="tree_sitter_c",
        version="0.24.2-1",
        languages=["c"],
        sources=[f"{_TS}/tree-sitter-c/src/parser.c"],
        includes=[f"{_TS}/tree-sitter-c/src"],
        highlights=[_q(f"{_TS}/tree-sitter-c/queries/highlights.scm", "highlights.scm")],
        fold=Query(f"{_FOLD}/fold-c.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-c/LICENSE",
        build_dll="TreeSitterC.dll",
    ),
    Plugin(
        id="cmake",
        name="TreeSitterCmake",
        dll="tree_sitter_cmake.dll",
        entry="tree_sitter_cmake",
        version="0.7.5-1",
        languages=["cmake"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/cmake/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/cmake/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/cmake/src"],
        # Local override: the upstream query relies on nvim-only `#lua-match?`
        # predicates, which this service ignores (keeping the match), so every
        # command argument became @constant and every comment @keyword.directive.
        # The override rewrites them as `#match?` with equivalent regexes.
        highlights=[
            _q(f"{_FOLD}/highlights-cmake.scm", "highlights.scm")
        ],
        fold=Query(f"{_TS}/tree-sitter-basic-language/cmake/queries/folds.scm",
                   "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/cmake/LICENSE",
        build_dll="TreeSitterCmake.dll",
    ),
    Plugin(
        id="cpp",
        name="TreeSitterCpp",
        dll="tree_sitter_cpp.dll",
        entry="tree_sitter_cpp",
        version="0.23.4-2",
        languages=["cpp", "c++", "cxx", "c/c++"],
        sources=[
            f"{_TS}/tree-sitter-cpp/src/parser.c",
            f"{_TS}/tree-sitter-cpp/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-cpp/src"],
        # The C highlights supply comments/numbers/strings/preprocessor; the
        # namespace pattern sits between them so lowercase namespaces like `std`
        # reach @namespace (capitalized scopes are upgraded to @type by the C++
        # query that follows); the C++ query wins where they overlap.
        highlights=[
            _q(f"{_TS}/tree-sitter-c/queries/highlights.scm", "c-highlights.scm"),
            _q(f"{_FOLD}/namespace-cpp.scm", "namespace.scm"),
            _q(f"{_TS}/tree-sitter-cpp/queries/highlights.scm", "cpp-highlights.scm"),
        ],
        fold=Query(f"{_FOLD}/fold-cpp.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-cpp/LICENSE",
        build_dll="TreeSitterCpp.dll",
    ),
    Plugin(
        id="css",
        name="TreeSitterCss",
        dll="tree_sitter_css.dll",
        entry="tree_sitter_css",
        version="0.25.0-1",
        languages=["css"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/css/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/css/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/css/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/css/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-css.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/css/LICENSE",
        build_dll="TreeSitterCss.dll",
    ),
    Plugin(
        id="html",
        name="TreeSitterHtml",
        dll="tree_sitter_html.dll",
        entry="tree_sitter_html",
        version="0.23.2-1",
        languages=["html", "htm", "xhtml"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/html/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/html/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/html/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/html/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-html.scm", "queries/fold.scm"),
        injections=[
            Injection(
                language="javascript",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights.scm",
                        "inject-js-highlights.scm",
                    ),
                    _q(
                        f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights-params.scm",
                        "inject-js-params.scm",
                    ),
                ],
                range="(script_element (raw_text) @content)",
            ),
            Injection(
                language="css",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/css/queries/highlights.scm",
                        "inject-css-highlights.scm",
                    )
                ],
                range="(style_element (raw_text) @content)",
            ),
        ],
        requires=["javascript", "css"],
        license=f"{_TS}/tree-sitter-basic-language/html/LICENSE",
        build_dll="TreeSitterHtml.dll",
    ),
    Plugin(
        id="javascript",
        name="TreeSitterJavascript",
        dll="tree_sitter_javascript.dll",
        entry="tree_sitter_javascript",
        version="0.25.0-1",
        languages=["javascript", "js", "jsx", "mjs", "cjs"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/javascript/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/javascript/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/javascript/src"],
        highlights=[
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights.scm",
                "highlights.scm",
            ),
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights-jsx.scm",
                "highlights-jsx.scm",
            ),
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights-params.scm",
                "highlights-params.scm",
            ),
        ],
        fold=Query(f"{_FOLD}/fold-javascript.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/javascript/LICENSE",
        build_dll="TreeSitterJavascript.dll",
    ),
    Plugin(
        id="json",
        name="TreeSitterJson",
        dll="tree_sitter_json.dll",
        entry="tree_sitter_json",
        version="0.24.8-1",
        languages=["json", "jsonc", "json5"],
        sources=[f"{_TS}/tree-sitter-basic-language/json/src/parser.c"],
        includes=[f"{_TS}/tree-sitter-basic-language/json/src"],
        # Local override: upstream lists object keys before the generic string
        # capture, which this service's "later pattern wins" rule would override.
        highlights=[_q(f"{_FOLD}/highlights-json.scm", "highlights.scm")],
        fold=Query(f"{_FOLD}/fold-json.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/json/LICENSE",
        build_dll="TreeSitterJson.dll",
    ),
    Plugin(
        id="markdown",
        name="TreeSitterMarkdown",
        dll="tree_sitter_markdown.dll",
        entry="tree_sitter_markdown",
        version="0.5.3-1",
        languages=["markdown", "md", "mdown", "mkd"],
        sources=[
            f"{_TS}/tree-sitter-markdown/src/parser.c",
            f"{_TS}/tree-sitter-markdown/src/scanner.c",
            f"{_TS}/tree-sitter-markdown/inline/src/parser.c",
            f"{_TS}/tree-sitter-markdown/inline/src/scanner.c",
        ],
        includes=[
            f"{_TS}/tree-sitter-markdown/src",
            f"{_TS}/tree-sitter-markdown/inline/src",
        ],
        highlights=[
            _q(f"{_TS}/tree-sitter-markdown/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-markdown.scm", "queries/fold.scm"),
        injections=[
            Injection(
                language="markdown_inline",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-markdown/inline/queries/highlights.scm",
                        "inline-highlights.scm",
                    )
                ],
                range="(inline) @content",
            )
        ],
        extra_entries={"markdown_inline": "tree_sitter_markdown_inline"},
        license=f"{_TS}/tree-sitter-markdown/LICENSE",
        build_dll="TreeSitterMarkdown.dll",
    ),
    Plugin(
        id="powershell",
        name="TreeSitterPowershell",
        dll="tree_sitter_powershell.dll",
        entry="tree_sitter_powershell",
        version="0.26.4-1",
        languages=["powershell", "pwsh", "ps1", "psm1", "psd1"],
        sources=[
            f"{_TS}/tree-sitter-extern-language/powershell/src/parser.c",
            f"{_TS}/tree-sitter-extern-language/powershell/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-extern-language/powershell/src"],
        highlights=[
            _q(
                f"{_TS}/tree-sitter-extern-language/powershell/queries/highlights.scm",
                "highlights.scm",
            )
        ],
        fold=Query(f"{_FOLD}/fold-powershell.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-extern-language/powershell/LICENSE",
        build_dll="TreeSitterPowershell.dll",
    ),
    Plugin(
        id="proto",
        name="TreeSitterProto",
        dll="tree_sitter_proto.dll",
        entry="tree_sitter_proto",
        version="0.1.0-1",
        languages=["proto", "protobuf", "proto3"],
        sources=[f"{_TS}/tree-sitter-basic-language/proto/src/parser.c"],
        includes=[f"{_TS}/tree-sitter-basic-language/proto/src"],
        # Upstream highlights first; the local extras add the field/enum/oneof
        # names and `stream` that the upstream query leaves uncaptured.
        highlights=[
            _q(
                f"{_TS}/tree-sitter-basic-language/proto/queries/highlights.scm",
                "highlights.scm",
            ),
            _q(f"{_FOLD}/highlights-proto-extra.scm", "highlights-extra.scm"),
        ],
        fold=Query(f"{_TS}/tree-sitter-basic-language/proto/queries/folds.scm",
                   "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/proto/LICENSE",
        build_dll="TreeSitterProto.dll",
    ),
    Plugin(
        id="python",
        name="TreeSitterPython",
        dll="tree_sitter_python.dll",
        entry="tree_sitter_python",
        version="0.25.0-1",
        languages=["python", "py", "pyi", "python3"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/python/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/python/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/python/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/python/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-python.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/python/LICENSE",
        build_dll="TreeSitterPython.dll",
    ),
    Plugin(
        id="rust",
        name="TreeSitterRust",
        dll="tree_sitter_rust.dll",
        entry="tree_sitter_rust",
        version="0.24.0-1",
        languages=["rust", "rs"],
        sources=[
            f"{_TS}/tree-sitter-rust/src/parser.c",
            f"{_TS}/tree-sitter-rust/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-rust/src"],
        highlights=[_q(f"{_TS}/tree-sitter-rust/queries/highlights.scm", "highlights.scm")],
        fold=Query(f"{_FOLD}/fold-rust.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-rust/LICENSE",
        build_dll="TreeSitterRust.dll",
    ),
    Plugin(
        id="sql",
        name="TreeSitterSql",
        dll="tree_sitter_sql.dll",
        entry="tree_sitter_sql",
        version="0.3.11-1",
        languages=["sql"],
        sources=[
            f"{_TS}/tree-sitter-extern-language/sql/src/parser.c",
            f"{_TS}/tree-sitter-extern-language/sql/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-extern-language/sql/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-extern-language/sql/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-sql.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-extern-language/sql/LICENSE",
        build_dll="TreeSitterSql.dll",
    ),
    Plugin(
        id="tsx",
        name="TreeSitterTsx",
        dll="tree_sitter_tsx.dll",
        entry="tree_sitter_tsx",
        version="0.23.2-1",
        languages=["tsx"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/typescript/tsx/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/typescript/tsx/src/scanner.c",
        ],
        includes=[
            f"{_TS}/tree-sitter-basic-language/typescript/tsx/src",
            f"{_TS}/tree-sitter-basic-language/typescript/common",
        ],
        # JS generics/JSX first, TS-specific rules last so they win. TSX is the
        # TS grammar with JSX enabled; the JS highlights-params query is omitted
        # (required/optional_parameter wrap parameters, so it would be a
        # structural query error).
        highlights=[
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights.scm",
                "js-highlights.scm",
            ),
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights-jsx.scm",
                "jsx-highlights.scm",
            ),
            _q(
                f"{_TS}/tree-sitter-basic-language/typescript/queries/highlights.scm",
                "ts-highlights.scm",
            ),
        ],
        fold=Query(f"{_FOLD}/fold-typescript.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/typescript/LICENSE",
        build_dll="TreeSitterTsx.dll",
    ),
    Plugin(
        id="typescript",
        name="TreeSitterTypescript",
        dll="tree_sitter_typescript.dll",
        entry="tree_sitter_typescript",
        version="0.23.2-1",
        languages=["typescript", "ts", "mts", "cts"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/typescript/typescript/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/typescript/typescript/src/scanner.c",
        ],
        includes=[
            f"{_TS}/tree-sitter-basic-language/typescript/typescript/src",
            f"{_TS}/tree-sitter-basic-language/typescript/common",
        ],
        # Generic JavaScript rules first, TypeScript-specific rules last so they
        # win. The JS highlights-params query is deliberately omitted: the TS
        # grammar wraps parameters in required_parameter/optional_parameter and
        # the JS params pattern is a structural error for this grammar.
        highlights=[
            _q(
                f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights.scm",
                "js-highlights.scm",
            ),
            _q(
                f"{_TS}/tree-sitter-basic-language/typescript/queries/highlights.scm",
                "ts-highlights.scm",
            ),
        ],
        fold=Query(f"{_FOLD}/fold-typescript.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/typescript/LICENSE",
        build_dll="TreeSitterTypescript.dll",
    ),
    Plugin(
        id="vue",
        name="TreeSitterVue",
        dll="tree_sitter_vue.dll",
        entry="tree_sitter_vue",
        version="0.1.0-1",
        languages=["vue"],
        sources=[
            f"{_TS}/tree-sitter-vue/src/parser.c",
            f"{_TS}/tree-sitter-vue/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-vue/src"],
        # Vue single-file components. `vue-highlights.scm` starts with
        # `; inherits: html_tags`, so the shared tag rules come first.
        highlights=[
            _q(f"{_TS}/tree-sitter-vue/queries/html_tags/highlights.scm", "html-tags-highlights.scm"),
            _q(f"{_TS}/tree-sitter-vue/queries/vue/highlights.scm", "vue-highlights.scm"),
        ],
        fold=Query(f"{_TS}/tree-sitter-vue/queries/vue/folds.scm", "queries/fold.scm"),
        injections=[
            Injection(
                language="typescript",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/typescript/queries/highlights.scm",
                        "inject-ts-highlights.scm",
                    )
                ],
                range="(script_element (raw_text) @content)",
            ),
            Injection(
                language="css",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/css/queries/highlights.scm",
                        "inject-css-highlights.scm",
                    )
                ],
                range="(style_element (raw_text) @content)",
            ),
            Injection(
                language="typescript",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/typescript/queries/highlights.scm",
                        "inject-ts-highlights.scm",
                    )
                ],
                range="(interpolation (raw_text) @content)",
            ),
            Injection(
                # Selects the TSX grammar for <script lang="tsx"> / lang="jsx">.
                # The range predicate is evaluated by the client's injection
                # parser; the layer is added after the typescript one so it wins.
                language="tsx",
                queries=[
                    _q(
                        f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights.scm",
                        "inject-tsx-js-highlights.scm",
                    ),
                    _q(
                        f"{_TS}/tree-sitter-basic-language/javascript/queries/highlights-jsx.scm",
                        "inject-tsx-jsx-highlights.scm",
                    ),
                    _q(
                        f"{_TS}/tree-sitter-basic-language/typescript/queries/highlights.scm",
                        "inject-tsx-ts-highlights.scm",
                    ),
                ],
                range=(
                    '(script_element (start_tag (tag_name) @_tag '
                    '(attribute (attribute_name) @_attr '
                    '(quoted_attribute_value (attribute_value) @lang))) '
                    '(raw_text) @content) '
                    '(#eq? @_attr "lang") (#any-of? @lang "tsx" "jsx")'
                ),
            ),
        ],
        requires=["typescript", "css", "tsx"],
        license=f"{_TS}/tree-sitter-vue/LICENSE",
        build_dll="TreeSitterVue.dll",
    ),
    Plugin(
        id="xml",
        name="TreeSitterXml",
        dll="tree_sitter_xml.dll",
        entry="tree_sitter_xml",
        version="0.7.0-1",
        languages=["xml", "svg", "xsd", "xslt", "xsl", "rng"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/xml/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/xml/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/xml/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/xml/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-xml.scm", "queries/fold.scm"),
        # tree-sitter-xml is MIT; the vendored copy keeps the shared
        # tree-sitter-basic-language LICENSE.
        license=f"{_TS}/tree-sitter-basic-language/LICENSE",
        build_dll="TreeSitterXml.dll",
    ),
    Plugin(
        id="yaml",
        name="TreeSitterYaml",
        dll="tree_sitter_yaml.dll",
        entry="tree_sitter_yaml",
        version="0.7.2-1",
        languages=["yaml", "yml"],
        sources=[
            f"{_TS}/tree-sitter-basic-language/yaml/src/parser.c",
            f"{_TS}/tree-sitter-basic-language/yaml/src/scanner.c",
        ],
        includes=[f"{_TS}/tree-sitter-basic-language/yaml/src"],
        highlights=[
            _q(f"{_TS}/tree-sitter-basic-language/yaml/queries/highlights.scm", "highlights.scm")
        ],
        fold=Query(f"{_FOLD}/fold-yaml.scm", "queries/fold.scm"),
        license=f"{_TS}/tree-sitter-basic-language/yaml/LICENSE",
        build_dll="TreeSitterYaml.dll",
    ),
]

PLUGINS_BY_ID: Dict[str, Plugin] = {p.id: p for p in PLUGINS}

# Languages that need a per-language vcxproj generated (the others already have
# a dedicated project). Sorted for deterministic output.
GENERATED_PROJECT_IDS = [
    "bash",
    "batch",
    "cmake",
    "css",
    "html",
    "javascript",
    "json",
    "powershell",
    "proto",
    "python",
    "sql",
    "tsx",
    "typescript",
    "vue",
    "xml",
    "yaml",
]

# Existing grammar projects kept as-is during the transition.
EXISTING_PROJECT_IDS = ["c", "cpp", "markdown", "rust"]
