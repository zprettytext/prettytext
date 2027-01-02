# Markdown renderer tests

`markdown_block_test.cpp` is a small self-contained regression harness for the
block model and layout indexing. It has no test framework dependency; it prints
a report and returns a non-zero exit code on failure.

It covers:

- RB-tree `BlockIndex` prefix sums vs. a running sum over all blocks
- `BlockIndex::blockAtY` hit-testing
- `<details>` collapse via the incremental `relayoutBlock` path, and the
  following block's prefix offset afterwards
- incremental re-parse reuse (unchanged blocks keep their geometry)
- per-block `docText` tiling / global text rebuild

## Support probe

`mermaid_support_probe.cpp` answers "does every diagram in this document
render?". It extracts the ```` ```mermaid ```` blocks from a markdown file,
runs each through `mermaidext::detectKind` and either `mermaid::parse` +
`mermaid::layout` (flowchart) or `mermaidext::build` (families), and prints a
per-block verdict. It also runs a small flowchart-construct matrix to pinpoint
which construct is unsupported.

```
cl /nologo /EHsc /std:c++20 /I. mermaid.cpp mermaid_ext.cpp mermaid_*.cpp ^
   tests/mermaid_support_probe.cpp /Fe:mermaid_support_probe.exe
mermaid_support_probe.exe path\to\document.md
```

Remaining known limitation: none of the eight diagram families in the
reference document are rejected. Dashed labelled edges (`A -. label .-> B`),
back-edge ranking and nested/composite state machines are supported.

## Running

```
# from D:/work/prettytext/projects/PrettyUtils/ui/markdown
mdtest.bat
```

`mdtest.bat` compiles the whole module plus the test, links against
`d2d1.lib dwrite.lib windowcodecs.lib urlmon.lib shlwapi.lib user32.lib ole32.lib
advapi32.lib`, and runs the resulting `markdown_block_test.exe`. A passing run
prints `rc=0` and exits 0.

The tests are registered in `PrettyUtils.vcxproj` as `<None>` items (so they are
visible in the IDE) but are not part of the shipped build.
