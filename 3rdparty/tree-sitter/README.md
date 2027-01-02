# Vendored tree-sitter dependencies

These sources are vendored into PrettyUtils so the syntax service is
self-contained and builds without vcpkg/CMake. Only the files required to
compile the runtime and the C/C++ grammars are kept; `.git` metadata, tests,
bindings and examples are not included. Licenses are preserved next to each
component.

| Component | Upstream | Version | Commit / tag | License |
|---|---|---|---|---|
| tree-sitter core | https://github.com/tree-sitter/tree-sitter | v0.26.11 | `v0.26.11` | MIT |
| tree-sitter-c | https://github.com/tree-sitter/tree-sitter-c | v0.24.2 | `v0.24.2` | MIT |
| tree-sitter-cpp | https://github.com/tree-sitter/tree-sitter-cpp | 0.23.4 | local checkout (ABI 15) | MIT |
| tree-sitter-rust | https://github.com/tree-sitter/tree-sitter-rust | v0.24.0 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-basic-language (json) | https://github.com/tree-sitter/tree-sitter-json | v0.24.8 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (xml) | https://github.com/tree-sitter-grammars/tree-sitter-xml | v0.7.0 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (javascript) | https://github.com/tree-sitter/tree-sitter-javascript | v0.25.0 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-basic-language (typescript) | https://github.com/tree-sitter/tree-sitter-typescript | v0.23.2 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (tsx) | https://github.com/tree-sitter/tree-sitter-typescript | v0.23.2 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-vue | https://github.com/tree-sitter-grammars/tree-sitter-vue | 0.1.0 | main `ce8011a` (ABI 15) | MIT |
| tree-sitter-basic-language (html) | https://github.com/tree-sitter/tree-sitter-html | v0.23.2 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (css) | https://github.com/tree-sitter/tree-sitter-css | v0.25.0 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-basic-language (python) | https://github.com/tree-sitter/tree-sitter-python | v0.25.0 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-basic-language (bash) | https://github.com/tree-sitter/tree-sitter-bash | v0.25.1 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-extern-language (sql) | https://github.com/DerekStride/tree-sitter-sql | v0.3.11 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-extern-language (powershell) | https://github.com/airbus-cert/tree-sitter-powershell | v0.26.4 | shipped `src/parser.c` (ABI 15) | MIT |
| tree-sitter-extern-language (batch) | https://github.com/wharflab/tree-sitter-batch | v0.11.1 | regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (proto) | https://github.com/mitchellh/tree-sitter-proto | 0.1.0 | main `42d82fa` + local proto2 patch, regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-basic-language (cmake) | https://github.com/uyha/tree-sitter-cmake | v0.7.5 | main `58993af` regenerated with tree-sitter-cli 0.26.11 (ABI 15) | MIT |
| tree-sitter-markdown (block + inline) | https://github.com/tree-sitter-grammars/tree-sitter-markdown | v0.5.3 | shipped `src/parser.c` (ABI 15) | MIT |

`tree-sitter-extern-language` groups the external / larger grammars that don't
belong to the small `basic-language` set into a second DLL (`TreeSitterExternLanguage.dll`):
SQL, PowerShell and batch. Each still exports its own `tree_sitter_<lang>` entry
point. SQL and batch ship ABI 14 and are regenerated to ABI 15 with the matching
CLI; PowerShell already ships ABI 15.

`tree-sitter-basic-language` groups the small, cheap grammars into a single
DLL so adding common formats does not add one module per language. It currently
contains JSON, XML, JavaScript, TypeScript, HTML, CSS, Python, Bash, CMake and
Protocol Buffers; each language still exports its own entry point (`tree_sitter_json` /
`tree_sitter_xml` / `tree_sitter_javascript` / `tree_sitter_typescript` /
`tree_sitter_html` / `tree_sitter_css` / `tree_sitter_python` /
`tree_sitter_bash` / `tree_sitter_cmake` / `tree_sitter_proto`). Layout mirrors the upstream packages so the vendored sources
need no edits (`xml/src/scanner.c` resolves `../../common/scanner.h`, and
`typescript/typescript/src/scanner.c` resolves `../../common/scanner.h` into
`typescript/common/`; each `parser.c` picks up its own `tree_sitter/parser.h`).

JSON, XML, TypeScript, HTML, Protocol Buffers and CMake were regenerated to ABI 15 with
tree-sitter-cli 0.26.11 (`tree-sitter generate` inside the grammar directory);
their shipped upstream `parser.c` files report an older ABI, whose `TSLanguage`
layout does not match the core's generated headers. The proto grammar needs a
`tree-sitter.json` in the grammar directory, otherwise the CLI falls back to
ABI 14. TypeScript regeneration uses
`tree-sitter-javascript@0.23.1` (its declared dependency). JavaScript v0.25.0 and
CSS v0.25.0 already ship an ABI 15 `parser.c`, so they are vendored as-is. The
XML/JavaScript/TypeScript/HTML/CSS highlight queries are embedded from the
vendored `queries/highlights*.scm` (plus local fold queries); the JSON highlight
query is a PrettyUtils override in
`projects/editor/EditorModel/syntax/queries/highlights-json.scm`
(the upstream one lists object keys before the generic string capture, which
the service's "later pattern wins" rule would override). Proto additionally uses
the local `projects/editor/EditorModel/syntax/queries/highlights-proto-extra.scm`
appended after the upstream query to color the proto2 keywords, field/enum/oneof
names and `stream`. The CMake highlight query is a local override
(`projects/editor/EditorModel/syntax/queries/highlights-cmake.scm`): upstream
uses nvim-only `#lua-match?` predicates that this service ignores, which turned
every command argument into `@constant` and every line comment into
`@keyword.directive`; the override rewrites those two predicates as `#match?`.
CMake folds come from the upstream `queries/folds.scm`.

Notes:

- `tree-sitter/lib/src/lib.c` includes every runtime `.c`; only `lib.c` is
  compiled. `lib/src/wasm` is intentionally omitted (guarded by
  `TREE_SITTER_FEATURE_WASM`, which is never defined).
- `tree-sitter-cpp/src/scanner.c` is the grammar's external scanner.
- `tree-sitter-basic-language/xml/src/scanner.c` carries the upstream fix for
  `array_delete(&array_pop(tags))`. The newer `array.h` made `array_delete` a
  macro that evaluates its argument several times, so that expression popped
  the tag stack repeatedly and corrupted it (crash in
  `scan_self_closing_tag_delimiter`). The popped element is now stored in a
  local before deletion (and `deserialize` uses `array_clear`), matching
  upstream `master`.
- `tree-sitter-basic-language/proto` carries local grammar patches (kept in
  `grammar.js` next to the sources; regenerate with `tree-sitter generate` using
  the vendored `tree-sitter.json`):
  - Upstream 0.1.0 only accepts `syntax = "proto3";`, so every proto2 file
    (e.g. Chrome's `syntax = "proto2";`, `required`, `extensions`, `extend`,
    `group`) failed to parse. The error recovery then re-lexed `to` inside
    `"proto2"` as the `reserved ... to ...` keyword, which showed up as a stray
    blue keyword. The patch accepts proto2 and proto3 (any quoted version, and a
    missing `syntax` line for legacy files) and adds `required`, `extensions`,
    `extend` and `group`.
  - `reserved` field names are quoted strings in the spec, but upstream parsed
    them as identifiers, so `reserved "old";` was a parse error. The patch
    accepts strings (and still tolerates bare identifiers).
- `tree-sitter-basic-language/css/src/parser.c` carries a local grammar patch:
  `declaration` / `last_declaration` accept an optional leading `*` so the IE star
  hack (`*zoom:1`, used by Asciidoctor/Doxygen stylesheets) parses. Upstream
  v0.25.0 rejects it and then enters cascading error recovery, which silently
  killed highlighting for the rest of the file. Regenerate with the matching CLI
  after editing `grammar.js`.
- Markdown uses **two** grammars (block + inline) built into one
  `TreeSitterMarkdown.dll`: the block sources live in `src/`, the inline sources
  in `inline/src/`, each exporting its own entry point (`tree_sitter_markdown` /
  `tree_sitter_markdown_inline`). Both v0.5.3 `parser.c` files already report
  ABI 15 and their generated `tree_sitter/parser.h` is identical to the core's, so
  no regeneration is needed. The block grammar emits `(inline)` nodes that the
  service reparses with the inline grammar through the generic injection layers
  (`AddInjection` / `ParseInjections` in `TreeSitterParser`; HTML uses the same
  mechanism for `<script>` / `<style>`).
- Grammar highlight queries live next to their grammar (`queries/highlights.scm`,
  or `inline/queries/` for Markdown) and are embedded into `EmbeddedQueries.h`
  at build time; fold queries are local PrettyUtils files under
  `projects/editor/EditorModel/syntax/queries/` (see
  `projects/editor/EditorModel/syntax/tools/embed_queries.py`). TypeScript
  reuses the JavaScript highlights and additionally concatenates its own
  TypeScript-specific query (see `QueryRegistry::EnsureLanguage`).
- All vendored grammars report language ABI version 15, which the core
  v0.26.11 supports (`TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION = 13`).
- TypeScript regeneration must use `tree-sitter-javascript@0.23.1` (its declared
  dependency); the grammar is built from `typescript/grammar.js`, which
  `require`s `tree-sitter-javascript/grammar`.

To refresh a component, clone the exact tag into a temporary directory and copy
the same file set; then regenerate `EmbeddedQueries.h`. Keep the PrettyUtils
`*.vcxproj` / `TreeSitterCore.def` files that live in these directories: they are
not part of upstream and the copy should not delete them.

## Build split

Every grammar has its own DLL project so the heavy grammar data stays out of
`PrettyUtils.dll` and each language can be shipped/downloaded as a plugin. The
four "native" projects live next to their sources; the languages that used to be
grouped into `TreeSitterBasicLanguage` / `TreeSitterExternLanguage` now have one
project each under `3rdparty/tree-sitter/plugins/`:

| Source | Compiled by | Output |
|---|---|---|
| `tree-sitter/lib/src/lib.c` | `tree-sitter/TreeSitterCore` | `TreeSitterCore.dll` |
| `tree-sitter-c/src/parser.c` | `tree-sitter-c/TreeSitterC` | `TreeSitterC.dll` |
| `tree-sitter-cpp/src/parser.c`, `scanner.c` | `tree-sitter-cpp/TreeSitterCpp` | `TreeSitterCpp.dll` |
| `tree-sitter-rust/src/parser.c`, `scanner.c` | `tree-sitter-rust/TreeSitterRust` | `TreeSitterRust.dll` |
| `tree-sitter-markdown/src/*`, `inline/src/*` | `tree-sitter-markdown/TreeSitterMarkdown` | `TreeSitterMarkdown.dll` |
| `tree-sitter-basic-language/{json,xml,javascript,typescript,html,css,python,bash,proto,cmake}/src/*` | `plugins/TreeSitter<Lang>` | `TreeSitter<Lang>.dll` |
| `tree-sitter-extern-language/{sql,powershell,batch}/src/*` | `plugins/TreeSitter<Lang>` | `TreeSitter<Lang>.dll` |

All grammar DLLs build into the `tree-sitter-plugin/` subdirectory of the build
output (`bin/<Configuration>/<Platform>/tree-sitter-plugin/`); only
`TreeSitterCore.dll` stays in `bin/<Configuration>/<Platform>/`. `EditorModel`
references every grammar project build-only so a normal build produces the whole
plugin set.

`PrettyUtils.dll` keeps the `tree_sitter/api.h` include and the C++ wrappers
(`TreeSitterParser`, `HighlightCache`, `QueryRegistry`, `SyntaxService`), and
loads the grammar DLLs on demand. The core runtime's module definition file is
generated by `projects/editor/EditorModel/syntax/tools/gen_core_def.py`; grammar DLLs
need no `.def` because
`parser.c` already marks `tree_sitter_<lang>` with `__declspec(dllexport)` when
`TREE_SITTER_HIDE_SYMBOLS` is not defined (do not define it for those projects).

## Per-language plugin projects

The grouped `TreeSitterBasicLanguage` / `TreeSitterExternLanguage` DLLs could not
be split at packaging time, so each of their languages now has its own project
under `3rdparty/tree-sitter/plugins/` (e.g. `TreeSitterJson.vcxproj`,
`TreeSitterTypescript.vcxproj`); the grouped projects have been removed. Together
with the existing per-language projects (`TreeSitterC` / `TreeSitterCpp` /
`TreeSitterRust` / `TreeSitterMarkdown`) this gives one DLL per language, which is
what the plugin packages ship.

Ownership and packaging live in the repository `scripts/` directory:

| Script | Purpose |
|---|---|
| `scripts/syntax_plugins.py` | Single source of truth: per-language DLL/entry, source files, highlight/fold queries, injections, dependencies, baseline set, plugin directory name |
| `scripts/gen_syntax_projects.py` | Regenerates the per-language vcxproj and registers them in `build/PrettyText_New.sln` / `.slnx` (idempotent) |
| `scripts/build_syntax_plugins.py` | Packages each language into `<id>-<version>.zip` + `manifest.json` for the R2 bucket (see `projects/editor/EditorModel/syntax/PLUGIN_DESIGN.md`) |
| `scripts/upload_syntax_plugins.py` | Uploads the packages to R2 (`R2_ACCESS_KEY_ID` / `R2_SECRET_ACCESS_KEY` / `R2_ENDPOINT`) |
| `scripts/release_syntax_plugins.bat` | Standalone plugin release: build the 17 grammar projects, package, and upload (`--no-build` to skip the build). Independent of the client release scripts |

All grammar DLLs build into the `tree-sitter-plugin/` subdirectory of the build
output (e.g. `bin/FinalRelease/x64/tree-sitter-plugin/`); only
`TreeSitterCore.dll` stays next to the module. `TreeSitterLanguageLoader`
searches the module directory and then this subdirectory, and falls back to a
downloaded plugin. Keep the name in sync with `PLUGIN_DIR_NAME` in
`scripts/syntax_plugins.py`.

To refresh or add a language: edit `scripts/syntax_plugins.py`, run
`python scripts/gen_syntax_projects.py`, then `python scripts/build_syntax_plugins.py`
after building (and `python scripts/upload_syntax_plugins.py` to publish).
