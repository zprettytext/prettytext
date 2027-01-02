# Native markdown renderer (PrettyUtils / ui / markdown)

A Direct2D + DirectWrite markdown renderer ported from the Tinta C++ project.
It parses markdown with [md4c](https://github.com/mity/md4c) into a small block
model, lays the blocks out into device-independent geometry, and draws them with
D2D. It compiles into `PrettyUtils.lib` and is consumed by `EditorApp`
(`EditorAppType_Markdown`).

## Feature matrix

| Feature | Status | Notes |
|---|---|---|
| Headings (ATX / Setext, h1–h6) | ✅ real | per-level theme colors |
| Paragraphs, hard/soft breaks | ✅ real | |
| Emphasis, strong, strikethrough | ✅ real | |
| Inline code spans | ✅ real | pill background + padding |
| Links, autolinks | ✅ real | hit-test rectangles tracked |
| Lists (ordered / unordered) | ✅ real | |
| Task lists (checkboxes) | ✅ real | |
| Blockquotes | ✅ real | |
| Fenced / indented code blocks | ✅ real | syntax highlighting |
| Tables (`<table>` and GFM) | ✅ real | column widths + alignment |
| Horizontal rules | ✅ real | |
| Footnotes | ✅ real | |
| Front-matter | ✅ real | read-only properties strip (`frontmatter_ui.cpp`) |
| Images — local, SVG | ✅ real | deferred bitmap (created at draw) |
| Images — remote (http/https) | ✅ real | via host `downloadImage` hook |
| HTML block/inline (`<img>`, `<table>`, `<details>`) | ✅ real | |
| `<details>` collapse/expand | ✅ real | click toggle + scroll anchoring |
| GitHub alerts (NOTE/TIP/...) | ✅ real | |
| Emoji shortcodes, wiki-links, file refs | ✅ real | |
| Syntax highlighting | ✅ real | many languages |
| Themes | ✅ real | |
| Text selection (caret / word / line) | ✅ real | `selection.cpp` |
| Copy / select all | ✅ real | |
| Chunked (viewport-first) layout | ✅ real | `PostUITask` time slices |
| Incremental re-layout (one block) | ✅ real | `relayoutBlock`, O(log n) index |
| Incremental re-parse (hash diff) | ✅ real | `updateDocumentSource` |
| Math (`$..$`, `$$..$$`) | ✅ real | `math_parser.cpp` / `math_macros.cpp` / `math_render.cpp` |
| Mermaid diagrams | ✅ real | `mermaid.cpp` (flowchart parse+layout) + `mermaid_ext.cpp` + family files |
| Mermaid-ext (sequence/pie/state/…) | ✅ real | `mermaid_seq/uml/c4/pie/gantt/git/grid/narrative/charts/charts2/block.cpp` |
| Config directory (portable / APPDATA) | ✅ real | `config_dir.cpp` |
| Front-matter editing UI | ❌ absent | interactive editor is host-side UI |
| Editing (input / caret / undo / IME) | ❌ absent | host integration not implemented |

## Architecture

```
MarkdownContext.h      renderer state only (factories, theme, text formats,
                       layout output, image cache, host hooks, block model)
MarkdownContext.cpp    lifecycle (shutdown, caches)
LayoutTypes.h          layout output structs (text runs, rects, lines, …)
BlockLayout.h/.cpp     Block / BlockDelta / BlockIndex (RB-tree height index)

MarkdownLayoutInternal.h   internal layout ABI + shared includes (private)

render_helpers.cpp     layout primitives + UAX#14 line breaking
render_inline.cpp      inline content, math, paragraphs, headings
render_blocks.cpp      fenced code, blockquotes, lists
render_blocks2.cpp     tables, rules, front-matter strip, element dispatcher
render_core.cpp        block-index machinery + document orchestration
render_diagrams.cpp    diagram layout
render_images.cpp      image loading, deferred bitmaps, async completion

math_parser.h/.cpp     LaTeX subset -> math syntax tree
math_macros.h/.cpp     equation-local macro expansion
math_render.h/.cpp     math box layout + D2D drawing

mermaid.h/.cpp         flowchart parse + layered graph layout
mermaid_ext.h/.cpp     diagram-family detection + build dispatcher
mermaid_*.cpp          sequence/class/state/er/pie/git/gantt/mindmap/
                       timeline/journey/quadrant/xychart/packet/kanban/
                       requirement/c4/architecture/block/radar/sankey/
                       treemap family builders

MarkdownApi.h/.cpp     public facade (init, set source, hit-test, selection)
MarkdownDraw.h/.cpp    draw the laid-out document into an ID2D1DeviceContext
selection.h/.cpp       caret/selection model over docText
markdown.h/.cpp        md4c bridge + inline extensions
themes / syntax / frontmatter / footnotes / document / inline_style / utils
```

### Public vs internal headers

- **Public** (exported, `PRETTYTEXT_CLASS`): `MarkdownApi.h`, `MarkdownDraw.h`,
  `MarkdownContext.h`, `BlockLayout.h`, `LayoutTypes.h`, `selection.h`.
- **Internal** (private to the module): `MarkdownLayoutInternal.h` and the
  renderer `.h` files it pulls in.

### Layout data flow

1. `MarkdownSetSource` parses (md4c → element tree) and builds the block list.
2. `layoutDocumentViewportFirst` lays out the first screen; the host continues
   with `MarkdownLayoutContinue` (chunked, via `PostUITask`).
3. Layout writes into scratch buffers, which are swapped into each `Block`
   (`BlockIndex` keeps a RB-tree prefix-sum of heights for O(log n) `blockAtY`).
4. Editing calls `updateDocumentSource` (hash-diff, reuse unchanged geometry);
   a single block can be re-laid-out with `relayoutBlock`.
5. `MarkdownDraw` walks the blocks; image bitmaps are realized lazily at draw
   time (`ensureImageBitmaps`).

## Verifying changes

There is a batch-based regression harness (no IDE project needed):

```
# from D:/work/prettytext/projects/PrettyUtils/ui/markdown
mdtest.bat         # compiles the module + tests/markdown_block_test.cpp, runs it
```

See `tests/README.md`.
