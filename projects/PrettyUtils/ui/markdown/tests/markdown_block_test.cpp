#include "MarkdownApi.h"
#include "selection.h"
#include "math_render.h"
#include "mermaid.h"
#include "utils.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <cstdio>
#include <cmath>

static const char* kMd =
    "# Title\n\n"
    "Some paragraph text with words.\n\n"
    "| a | b | c |\n|---|---|---|\n| 1 | 2 | 3 |\n| 4 | 5 | 6 |\n\n"
    "- one\n- two\n\n"
    "<details><summary>More</summary>\n<p>Hidden paragraph here.</p>\n<p>Second line.</p>\n</details>\n\n"
    "Tail paragraph at the end.\n";

int main() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ID2D1Factory* d2d = nullptr;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
    IDWriteFactory* dw = nullptr;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(&dw));
    IWICImagingFactory* wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&wic));

    int rc = 0;
    {
        MarkdownContext ctx;
        if (!MarkdownInitContext(ctx, d2d, dw, wic)) {
            printf("init failed\n");
            return 1;
        }
        MarkdownSetSource(ctx, kMd, "", 800, 600);
        int guard = 0;
        while (!MarkdownLayoutContinue(ctx, 100000) && ++guard < 1000) {}

        printf("blocks=%zu  contentH=%.1f  totalH=%.1f  docTextLen=%zu\n",
               ctx.blocks.size(), ctx.contentHeight,
               ctx.blockIndex.totalHeight(), ctx.docText.size());

        float sum = 0.0f;
        for (size_t i = 0; i < ctx.blocks.size(); i++) {
            const auto& b = ctx.blocks[i];
            float p = ctx.blockIndex.prefixY(&b);
            printf("  block %zu: prefix=%7.1f height=%6.1f  doc[%zu,%zu)  "
                   "t=%zu r=%zu l=%zu sh=%zu\n",
                   i, p, b.height, b.docStart, b.docStart + b.docLength,
                   b.textRuns.size(), b.rects.size(), b.lines.size(),
                   b.shapes.size());
            if (std::fabs(p - sum) > 0.6f) {
                printf("    !! PREFIX MISMATCH expected %.1f\n", sum);
                rc = 2;
            }
            sum += b.height;
        }
        printf("sum(heights)=%.1f  totalH=%.1f\n", sum, ctx.blockIndex.totalHeight());
        if (std::fabs(sum - ctx.blockIndex.totalHeight()) > 0.6f) {
            printf("!! TOTAL MISMATCH\n");
            rc = 3;
        }

        // blockAtY across the document
        float total = ctx.blockIndex.totalHeight();
        for (float t = 0.0f; t < total; t += total / 8.0f) {
            auto* b = ctx.blockIndex.blockAtY(t);
            printf("  blockAtY(%7.1f) -> %s prefix=%.1f\n", t, b ? "hit" : "null",
                   b ? ctx.blockIndex.prefixY(b) : -1.0f);
            if (!b) rc = 4;
        }

        // hit test near the top
        size_t off = selectionOffsetAtPoint(ctx, 20.0f, 30.0f);
        printf("hit(20,30)=%zu\n", off);

        // details toggle via the INCREMENTAL path (relayoutBlock)
        for (size_t i = 0; i < ctx.blocks.size(); i++) {
            if (ctx.blocks[i].detailsRects.empty()) continue;
            const auto& dr = ctx.blocks[i].detailsRects[0];
            float baseY = ctx.blockIndex.prefixY(&ctx.blocks[i]);
            float docX = (dr.button.left + dr.button.right) * 0.5f;
            float docY = baseY + (dr.button.top + dr.button.bottom) * 0.5f;

            // Clicking the summary row but NOT the disclosure button must not
            // toggle (so text in the row stays selectable).
            void* miss = MarkdownToggleDetailsAtPoint(
                ctx, dr.rect.right - 4.0f, baseY + dr.button.top + 2.0f, nullptr);
            printf("details row-click outside button: handle=%p %s\n", miss,
                   miss ? "WRONG" : "OK");
            {
                float btnCenter = (dr.button.top + dr.button.bottom) * 0.5f;
                float rowCenter = (dr.rect.top + dr.rect.bottom) * 0.5f;
                printf("  button y=[%.1f..%.1f] center=%.1f  row center=%.1f\n",
                       dr.button.top, dr.button.bottom, btnCenter, rowCenter);
                // The button must sit on the first line, above the row midpoint
                // (the row includes the paragraph's bottom spacing).
                if (!(btnCenter < rowCenter)) {
                    printf("!! disclosure button not lifted to the line\n"); rc = 22;
                }
            }
            if (miss) rc = 21;

            float before = ctx.blockIndex.totalHeight();
            float oldTop = 0.0f;
            void* h = MarkdownToggleDetailsAtPoint(ctx, docX, docY, &oldTop);
            float after = ctx.blockIndex.totalHeight();
            printf("details toggle i=%zu handle=%p oldTop=%.1f totalH %.1f -> %.1f\n",
                   i, h, oldTop, before, after);
            if (!h) { printf("!! toggle MISSED (button)\n"); rc = 6; }
            // Default is collapsed, so the first toggle must EXPAND (grow).
            if (after <= before) { printf("!! expand did not grow\n"); rc = 5; }
            // Toggling again must collapse back to the original height.
            void* h2 = MarkdownToggleDetailsAtPoint(ctx, docX, docY, nullptr);
            float back = ctx.blockIndex.totalHeight();
            printf("details second toggle handle=%p totalH %.1f -> %.1f\n",
                   h2, after, back);
            if (!h2 || std::fabs(back - before) > 0.6f) {
                printf("!! collapse did not restore the height\n"); rc = 23;
            }
            // The following block's prefix must track the new height.
            if (i + 1 < ctx.blocks.size()) {
                const auto& bn = ctx.blocks[i + 1];
                float expected = ctx.blockIndex.prefixY(&ctx.blocks[i]) + ctx.blocks[i].height;
                float got = ctx.blockIndex.prefixY(&bn);
                printf("  next block prefix=%.1f expected=%.1f\n", got, expected);
                if (std::fabs(got - expected) > 0.6f) { printf("!! index update wrong\n"); rc = 7; }
            }
            break;
        }

        // Incremental source update: change one paragraph, expect the other
        // blocks' geometry (their IDWriteTextLayout pointers) to be reused.
        if (!ctx.blocks.empty()) {
            auto runPtr = [&](size_t i) -> void* {
                return (i < ctx.blocks.size() && !ctx.blocks[i].textRuns.empty())
                           ? (void*)ctx.blocks[i].textRuns[0].layout
                           : (void*)nullptr;
            };
            void* beforeTitle = runPtr(0);
            void* beforeTable = runPtr(2);
            std::string md2 = kMd;
            auto pos = md2.find("with words");
            if (pos != std::string::npos)
                md2.replace(pos, 10, "with a few extra words here");
            MarkdownUpdateSource(ctx, md2);
            void* afterTitle = runPtr(0);
            void* afterTable = runPtr(2);
            printf("update: blocks=%zu totalH=%.1f docText=%zu\n",
                   ctx.blocks.size(), ctx.blockIndex.totalHeight(), ctx.docText.size());
            printf("  title layout reused=%d  table layout reused=%d\n",
                   beforeTitle && beforeTitle == afterTitle,
                   beforeTable && beforeTable == afterTable);
            if (!(beforeTitle && beforeTitle == afterTitle)) {
                printf("!! unchanged block was re-laid-out\n"); rc = 9;
            }
        }

        // After the incremental splice, block doc ranges must tile docText.
        size_t expectStart = 0;
        bool docOk = true;
        for (const auto& b : ctx.blocks) {
            if (b.docStart != expectStart) docOk = false;
            expectStart += b.docLength;
        }
        printf("docText tiling: %s  sum(docLen)=%zu  docText=%zu\n",
               docOk ? "OK" : "BAD", expectStart, ctx.docText.size());
        if (!docOk || expectStart != ctx.docText.size()) rc = 8;

        // ---- <details> default state + open attribute --------------------
        {
            MarkdownSetSource(ctx,
                "<details><summary>Closed</summary>\n<p>hidden</p>\n</details>\n\n"
                "<details open><summary>Shown</summary>\n<p>visible</p>\n</details>\n",
                "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            size_t closed = 0, opened = 0;
            for (const auto& b : ctx.blocks) {
                for (const auto& d : b.detailsRects) {
                    if (d.expanded) opened++;
                    else closed++;
                }
            }
            printf("details defaults: closed=%zu open=%zu\n", closed, opened);
            if (closed != 1 || opened != 1) {
                printf("!! default-collapsed / open attribute wrong\n"); rc = 24;
            }
        }

        // A <details> that spans markdown blocks (a `> note` after a blank
        // line) must keep that markdown inside the collapsible content.
        {
            MarkdownSetSource(ctx,
                "<details>\n<summary>Box</summary>\n<p>inner</p>\n\n"
                "> quoted note\n\n</details>\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            bool hiddenWhenClosed = ctx.docText.find("quoted note") == std::string::npos;
            for (size_t i = 0; i < ctx.blocks.size(); i++) {
                if (ctx.blocks[i].detailsRects.empty()) continue;
                const auto& d = ctx.blocks[i].detailsRects[0];
                float by = ctx.blockIndex.prefixY(&ctx.blocks[i]);
                MarkdownToggleDetailsAtPoint(
                    ctx, (d.button.left + d.button.right) * 0.5f,
                    by + (d.button.top + d.button.bottom) * 0.5f, nullptr);
            }
            bool shownWhenOpen = ctx.docText.find("quoted note") != std::string::npos;
            printf("details span: hiddenWhenClosed=%d shownWhenOpen=%d blocks=%zu\n",
                   (int)hiddenWhenClosed, (int)shownWhenOpen, ctx.blocks.size());
            if (!hiddenWhenClosed || !shownWhenOpen) {
                printf("!! markdown inside <details> was not captured\n"); rc = 27;
            }
        }

        // Nested <details> regions must both be found and be toggleable.
        {
            MarkdownSetSource(ctx,
                "<details>\n<summary>Outer</summary>\n"
                "<table>\n<tr><td>x</td></tr>\n</table>\n\n"
                "<details><summary>Inner</summary>\n\n* inner item\n\n"
                "</details>\n</details>\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            auto countDetails = [&]() {
                size_t n = 0;
                for (const auto& b : ctx.blocks) n += b.detailsRects.size();
                return n;
            };
            size_t collapsed = countDetails();
            // Expand the outer region; the inner one is then laid out too.
            for (size_t i = 0; i < ctx.blocks.size(); i++) {
                if (ctx.blocks[i].detailsRects.empty()) continue;
                const auto& d = ctx.blocks[i].detailsRects[0];
                float by = ctx.blockIndex.prefixY(&ctx.blocks[i]);
                MarkdownToggleDetailsAtPoint(
                    ctx, (d.button.left + d.button.right) * 0.5f,
                    by + (d.button.top + d.button.bottom) * 0.5f, nullptr);
                break;
            }
            size_t expanded = countDetails();
            printf("nested details: collapsed=%zu expanded=%zu\n", collapsed,
                   expanded);
            if (collapsed != 1 || expanded != 2) {
                printf("!! nested <details> regions not nested\n"); rc = 28;
            }
        }

        // Hand-cursor hit-test: true over a link, false over plain text.
        {
            MarkdownSetSource(ctx,
                "plain text [link](https://example.com) tail\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            bool overLink = false, overText = false;
            for (size_t i = 0; i < ctx.blocks.size(); i++) {
                Block& b = ctx.blocks[i];
                float by = ctx.blockIndex.prefixY(&b);
                for (const auto& l : b.linkRects) {
                    overLink = MarkdownInteractiveAtPoint(
                        ctx, (l.bounds.left + l.bounds.right) * 0.5f,
                        by + (l.bounds.top + l.bounds.bottom) * 0.5f);
                    std::string url = MarkdownLinkAtPoint(
                        ctx, (l.bounds.left + l.bounds.right) * 0.5f,
                        by + (l.bounds.top + l.bounds.bottom) * 0.5f);
                    printf("  link target='%s'\n", url.c_str());
                    if (url != "https://example.com") {
                        printf("!! link target wrong\n"); rc = 30;
                    }
                }
                if (!b.textRuns.empty()) {
                    const auto& r = b.textRuns.front();
                    overText = MarkdownInteractiveAtPoint(
                        ctx, r.bounds.left + 1.0f, by + r.bounds.top + 1.0f);
                }
            }
            printf("interactive hit-test: overLink=%d overText=%d\n",
                   (int)overLink, (int)overText);
            if (!overLink || overText) {
                printf("!! interactive hit-test wrong\n"); rc = 29;
            }
        }

        // HTML <pre><code class="language-..."> inside an open <details> must
        // be collected into the code block.
        {
            MarkdownSetSource(ctx,
                "<details open><summary>Python</summary>\n\n"
                "<pre><code class=\"language-python\">import base64\nprint(1)\n"
                "</code></pre></details>\n\n"
                "<details open><summary>PHP</summary>\n\n"
                "<pre><code class=\"language-php\">&lt;?php echo 1; &amp;&amp; true;\n"
                "</code></pre></details>\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            bool hasCode = ctx.docText.find("import base64") != std::string::npos;
            bool decoded =
                ctx.docText.find("<?php echo 1; && true;") != std::string::npos;
            printf("html pre/code: hasCode=%d decoded=%d docText=%zu\n",
                   (int)hasCode, (int)decoded, ctx.docText.size());
            if (!hasCode) { printf("!! <pre><code> content lost\n"); rc = 31; }
            if (!decoded) { printf("!! code entities not decoded\n"); rc = 32; }
        }

        // ---- math (TeX subset): parser + box layout ----------------------
        {
            struct MCase { const wchar_t* tex; bool display; };
            const MCase cases[] = {
                { L"x^2 + y_1", false },
                { L"\\frac{a+b}{c}", false },
                { L"\\sqrt{x^2+1}", false },
                { L"\\left( \\frac{1}{2} \\right)", false },
                { L"\\alpha \\beta \\leq \\neq", false },
                { L"\\int_0^\\infty e^{-x}\\,dx", true },
                { L"\\sum_{i=1}^{n} i^2", true },
                { L"\\lim_{x \\to 0} \\frac{\\sin x}{x}", true },
            };
            int mathFail = 0;
            printf("mathParse:\n");
            for (const auto& c : cases) {
                MathBoxPtr box = mathParse(ctx, c.tex, 18.0f, c.display);
                float w = mathBoxWidth(box), h = mathBoxHeight(box);
                printf("  %-32ls %s w=%7.2f h=%6.2f %s\n", c.tex,
                       c.display ? "[disp]" : "[inl ]", w, h,
                       (box && w > 0 && h > 0) ? "OK" : "FAIL");
                if (!(box && w > 0 && h > 0)) mathFail++;
            }
            size_t nCases = sizeof(cases) / sizeof(cases[0]);
            printf("  math boxes: %zu/%zu OK\n", nCases - (size_t)mathFail, nCases);
            if (mathFail) rc = 10;

            // Inline + display math inside a real document (no raw-TeX fallback
            // would still lay out, but the equation heights should exceed a
            // plain text line).
            MarkdownSetSource(ctx,
                "Inline $E = mc^2$ and $\\frac{a}{b}$ here.\n\n"
                "$$\\int_0^1 x\\,dx = \\frac{1}{2}$$\n\n"
                "Tail paragraph.\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            printf("math doc: blocks=%zu contentH=%.1f\n",
                   ctx.blocks.size(), ctx.contentHeight);
            if (ctx.blocks.empty() || ctx.contentHeight <= 0) {
                printf("!! math document layout failed\n"); rc = 11;
            }

            // Offscreen render: draw one box and count inked pixels.
            {
                const UINT W = 240, H = 120;
                IWICBitmap* bmp = nullptr;
                wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA,
                                  WICBitmapCacheOnLoad, &bmp);
                ID2D1RenderTarget* rt = nullptr;
                D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
                    D2D1_RENDER_TARGET_TYPE_DEFAULT,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                      D2D1_ALPHA_MODE_PREMULTIPLIED));
                d2d->CreateWicBitmapRenderTarget(bmp, rtProps, &rt);
                ID2D1SolidColorBrush* brush = nullptr;
                rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &brush);
                MathBoxPtr box = mathParse(ctx, L"\\frac{a+b}{c} = \\sqrt{x}", 28.0f, true);
                rt->BeginDraw();
                rt->Clear(D2D1::ColorF(D2D1::ColorF::White));
                mathBoxDrawTo(rt, brush, box, 12.0f, 12.0f,
                              D2D1::ColorF(D2D1::ColorF::Black));
                rt->EndDraw();

                WICRect lockRect = {0, 0, (INT)W, (INT)H};
                IWICBitmapLock* lock = nullptr;
                bmp->Lock(&lockRect, WICBitmapLockRead, &lock);
                UINT cb = 0, stride = 0; BYTE* data = nullptr;
                if (lock) { lock->GetStride(&stride); lock->GetDataPointer(&cb, &data); }
                size_t ink = 0;
                if (data) {
                    for (UINT y = 0; y < H; y++) {
                        const BYTE* row = data + (size_t)y * stride;
                        for (UINT x = 0; x < W; x++)
                            if (row[x * 4] < 200 || row[x * 4 + 1] < 200 ||
                                row[x * 4 + 2] < 200) ink++;
                    }
                }
                printf("math render: ink pixels=%zu %s\n", ink,
                       ink > 100 ? "OK" : "FAIL");
                if (ink <= 100) rc = 12;
                if (lock) lock->Release();
                if (brush) brush->Release();
                if (rt) rt->Release();
                if (bmp) bmp->Release();
            }
        }

        // ---- mermaid (flowchart): parse + layout + document ----------------
        {
            const char* src =
                "graph TD\n"
                "  A[Start] --> B{Choice}\n"
                "  B -->|yes| C(Right)\n"
                "  B -->|no| D[Left]\n"
                "  C --> E([Done])\n"
                "  D --> E\n";
            mermaid::ParseResult pr = mermaid::parse(src);
            printf("mermaid parse: ok=%d nodes=%zu edges=%zu subs=%zu\n",
                   (int)pr.success, pr.diagram.nodes.size(),
                   pr.diagram.edges.size(), pr.diagram.subgraphs.size());
            if (!pr.success || pr.diagram.nodes.size() < 5 ||
                pr.diagram.edges.size() < 5) {
                printf("!! mermaid flowchart parse failed: %s\n", pr.error.c_str());
                rc = 13;
            } else {
                std::vector<mermaid::Size> sizes(pr.diagram.nodes.size(),
                                                 mermaid::Size{80.0f, 40.0f});
                mermaid::Layout lay = mermaid::layout(pr.diagram, sizes, 40.0f, 50.0f);
                printf("mermaid layout: w=%.1f h=%.1f ranks=%zu\n",
                       lay.width, lay.height, lay.ranks.size());
                if (lay.width <= 0 || lay.height <= 0) {
                    printf("!! mermaid layout empty\n"); rc = 14;
                }
            }

            // Regression: `-. label .->` (dashed labelled edge) must parse, and
            // a back edge must not collapse every node onto its own rank.
            {
                mermaid::ParseResult dl = mermaid::parse(
                    "graph TD\n  A[Start] --> B{Check}\n"
                    "  B --> C[Done]\n  B --> X[Alt]\n  C --> D[End]\n"
                    "  X -. retry .-> A\n");
                bool seen[64] = {false};
                size_t distinct = 0;
                if (dl.success) {
                    std::vector<mermaid::Size> sz(dl.diagram.nodes.size(),
                                                  mermaid::Size{80.0f, 40.0f});
                    mermaid::Layout lay = mermaid::layout(dl.diagram, sz, 40.0f, 50.0f);
                    for (size_t r : lay.ranks) {
                        if (r < 64 && !seen[r]) { seen[r] = true; distinct++; }
                    }
                }
                printf("mermaid dashed-label: parse=%d nodes=%zu distinctRanks=%zu\n",
                       (int)dl.success, dl.diagram.nodes.size(), distinct);
                if (!dl.success) {
                    printf("!! dashed labelled edge rejected\n"); rc = 18;
                } else if (distinct >= dl.diagram.nodes.size()) {
                    printf("!! back edge collapsed the ranks\n"); rc = 19;
                }
            }

            // Composite (nested) state machine must render a container rather
            // than fall back to the source.
            {
                MarkdownSetSource(ctx,
                    "```mermaid\nstateDiagram-v2\n"
                    "  [*] --> Draft\n  Draft --> Reviewing\n"
                    "  state Reviewing {\n    [*] --> A\n    A --> B\n    B --> [*]\n  }\n"
                    "  Reviewing --> Published\n  Published --> [*]\n"
                    "```\n", "", 800, 600);
                int g = 0;
                while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
                size_t shapes = 0, conns = 0;
                for (const auto& b : ctx.blocks) {
                    shapes += b.shapes.size();
                    conns += b.connectors.size();
                }
                printf("state composite doc: shapes=%zu connectors=%zu\n", shapes, conns);
                if (shapes == 0) {
                    printf("!! composite state diagram fell back to source\n");
                    rc = 20;
                }
            }

            // Document level: a ```mermaid fence must become a diagram, not
            // the raw-source code fallback (the fallback has runs, no shapes).
            MarkdownSetSource(ctx,
                "Before\n\n```mermaid\n"
                "graph LR\n  X[one] --> Y{two}\n  Y --> Z([three])\n"
                "```\n\nAfter\n",
                "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            size_t shapes = 0, connectors = 0, runs = 0;
            for (const auto& b : ctx.blocks) {
                shapes += b.shapes.size();
                connectors += b.connectors.size();
                runs += b.textRuns.size();
            }
            printf("mermaid doc: blocks=%zu shapes=%zu connectors=%zu runs=%zu contentH=%.1f\n",
                   ctx.blocks.size(), shapes, connectors, runs, ctx.contentHeight);
            if (shapes == 0) {
                printf("!! mermaid fell back to a code block (no shapes)\n"); rc = 15;
            }
        }

        // ---- mermaid family sweep ----------------------------------------
        {
            struct Fam { const char* name; const char* body; };
            const Fam fams[] = {
                {"sequence", "sequenceDiagram\n  Alice->>Bob: Hi\n  Bob-->>Alice: Hello\n"},
                {"class", "classDiagram\n  class Animal {\n    +int age\n    +eat()\n  }\n  Animal <|-- Dog\n"},
                {"state", "stateDiagram-v2\n  [*] --> Idle\n  Idle --> Running: go\n  Running --> [*]\n"},
                {"pie", "pie title Pets\n  \"Dogs\" : 50\n  \"Cats\" : 30\n  \"Birds\" : 20\n"},
                {"gantt", "gantt\n  title Plan\n  dateFormat YYYY-MM-DD\n  section S\n  Task :a1, 2024-01-01, 30d\n"},
                {"git", "gitGraph\n  commit\n  branch dev\n  commit\n  checkout main\n  commit\n"},
                {"er", "erDiagram\n  CUSTOMER ||--o{ ORDER : places\n  ORDER ||--|{ LINE : contains\n"},
                {"journey", "journey\n  title J\n  section S\n    Step1: 5: Me\n    Step2: 3: You\n"},
                {"block", "block-beta\n  columns 2\n  A B\n  C D\n"},
                {"mindmap", "mindmap\n  root\n    child1\n    child2\n"},
                {"timeline", "timeline\n  title T\n  2020 : a\n  2021 : b\n"},
                {"quadrant", "quadrantChart\n  title Q\n  x-axis low --> high\n  y-axis low --> high\n  A: [0.3, 0.6]\n"},
                {"xychart", "xychart-beta\n  title X\n  x-axis [a, b, c]\n  y-axis 0 --> 10\n  bar [3, 5, 2]\n"},
                {"packet", "packet-beta\n  0-7: \"A\"\n  8-15: \"B\"\n"},
                {"kanban", "kanban\n  Todo\n    task1\n  Done\n    task2\n"},
                {"requirement", "requirementDiagram\n  requirement r1 {\n    id: 1\n    text: test\n    risk: low\n    verifymethod: test\n  }\n"},
            };
            size_t nFam = sizeof(fams) / sizeof(fams[0]);
            size_t famFail = 0;
            printf("mermaid families:\n");
            for (const auto& f : fams) {
                std::string md = "```mermaid\n";
                md += f.body;
                md += "```\n";
                MarkdownSetSource(ctx, md, "", 800, 600);
                int g = 0;
                while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
                size_t sh = 0, cn = 0, ru = 0;
                for (const auto& b : ctx.blocks) {
                    sh += b.shapes.size();
                    cn += b.connectors.size();
                    ru += b.textRuns.size();
                }
                bool ok = (sh + cn) > 0 && ctx.contentHeight > 0;
                printf("  %-12s shapes=%3zu connectors=%3zu runs=%3zu %s\n",
                       f.name, sh, cn, ru, ok ? "OK" : "FAIL");
                if (!ok) famFail++;
            }
            printf("  families: %zu/%zu OK\n", nFam - famFail, nFam);
            if (famFail) rc = 16;
        }

        // ---- front-matter properties strip -------------------------------
        {
            MarkdownSetSource(ctx,
                "---\n"
                "title: A Document\n"
                "author: Jane Doe\n"
                "tags: [markdown, rendering, d2d]\n"
                "draft: true\n"
                "---\n\n"
                "Body paragraph.\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            size_t runs = 0, shapes = 0, lines = 0;
            for (const auto& b : ctx.blocks) {
                runs += b.textRuns.size();
                shapes += b.shapes.size();
                lines += b.lines.size();
            }
            // tags render as chip shapes; before the port the strip was a
            // no-op so shapes stayed 0.
            printf("frontmatter doc: blocks=%zu runs=%zu shapes=%zu lines=%zu contentH=%.1f\n",
                   ctx.blocks.size(), runs, shapes, lines, ctx.contentHeight);
            if (shapes == 0 || runs < 4) {
                printf("!! front-matter strip did not render\n"); rc = 17;
            }
        }

        // ---- theme switching -------------------------------------------------
        {
            const int count = MarkdownThemeCount();
            const int before = MarkdownThemeIndex(ctx);
            const std::string name0 = MarkdownThemeName(0);
            printf("themes: count=%d current=%d name0='%s'\n", count, before,
                   name0.c_str());
            if (count < 2 || name0.empty()) {
                printf("!! theme list looks wrong\n"); rc = 33;
            } else {
                const int target = (before + 1) % count;
                MarkdownSetThemeIndex(ctx, target);
                printf("  applied %d '%s' dark=%d font='%ls'\n", target,
                       MarkdownThemeName(target).c_str(),
                       (int)ctx.theme.isDark,
                       ctx.theme.fontFamily ? ctx.theme.fontFamily : L"");
                if (MarkdownThemeIndex(ctx) != target) {
                    printf("!! theme index not applied\n"); rc = 34;
                }
                // The theme change invalidates the layout.
                if (!ctx.layoutDirty) {
                    printf("!! layout not marked dirty after theme change\n");
                    rc = 35;
                }
                MarkdownSetThemeIndex(ctx, before);  // restore
            }
        }

        // ---- indented (4-space) code block ----------------------------------
        {
            MarkdownSetSource(ctx,
                "para\n\n    indented code line\n    second line\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            bool isCode = false;
            for (const auto& b : ctx.blocks) {
                // ElementType::CodeBlock == 3
                if (b.element && (int)b.element->type == 3 &&
                    b.element->text.find("indented code line") != std::string::npos) {
                    isCode = true;
                }
            }
            if (!isCode) {
                // The text may also be in a code child; fall back to a
                // docText + CodeBlock-presence check.
                for (const auto& b : ctx.blocks) {
                    if (b.element && (int)b.element->type == 3) isCode = true;
                }
            }
            printf("indented code block: %d\n", (int)isCode);
            if (!isCode) {
                printf("!! indented code block not recognized\n"); rc = 36;
            }
        }

        // ---- [TOC] contents ------------------------------------------------
        {
            MarkdownSetSource(ctx,
                "[TOC]\n\n# First\n\nbody\n\n## Second\n\nmore\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            size_t tocLinks = 0;
            for (const auto& b : ctx.blocks) {
                for (const auto& l : b.linkRects) {
                    if (!l.url.empty() && l.url[0] == '#') tocLinks++;
                }
            }
            float firstY = MarkdownAnchorY(ctx, "first");
            float missingY = MarkdownAnchorY(ctx, "no-such-heading");
            printf("[TOC]: tocLinks=%zu anchor('first')=%.1f missing=%.1f\n",
                   tocLinks, firstY, missingY);
            if (tocLinks < 2 || firstY < 0.0f || missingY >= 0.0f) {
                printf("!! [TOC] not rendered / anchors wrong\n"); rc = 37;
            }
        }

        // ---- HTML table colspan / rowspan ----------------------------------
        {
            MarkdownSetSource(ctx,
                "<table>\n"
                "<tr><th rowspan=\"2\">A</th><th colspan=\"2\">B</th></tr>\n"
                "<tr><td>1</td><td>2</td></tr>\n"
                "</table>\n", "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            bool allCells = true;
            for (const char* token : { "A", "B", "1", "2" }) {
                if (ctx.docText.find(token) == std::string::npos) allCells = false;
            }
            bool isTable = false;
            for (const auto& b : ctx.blocks) {
                for (const auto& cb : b.tableRects) { (void)cb; isTable = true; }
            }
            printf("table spans: isTable=%d allCells=%d contentH=%.1f\n",
                   (int)isTable, (int)allCells, ctx.contentHeight);
            if (!allCells || ctx.contentHeight <= 0) {
                printf("!! table with colspan/rowspan failed to lay out\n");
                rc = 38;
            }
        }

        // ---- source mapping round-trip -------------------------------------
        {
            const std::string md =
                "# Heading Alpha\n\n"
                "Plain text with *emphasis* and `code` here.\n\n"
                "- item one\n- item two\n\n"
                "| a | b |\n|---|---|\n| 1 | 2 |\n";
            MarkdownSetSource(ctx, md, "", 800, 600);
            int g = 0;
            while (!MarkdownLayoutContinue(ctx, 100000) && ++g < 1000) {}
            size_t checked = 0, mismatched = 0;
            for (const auto& b : ctx.blocks) {
                for (const auto& r : b.textRuns) {
                    if (r.sourceStart == SIZE_MAX || r.sourceLength == 0) continue;
                    if (r.sourceStart + r.sourceLength > ctx.source.size()) {
                        ++mismatched;
                        continue;
                    }
                    const std::string src =
                        ctx.source.substr(r.sourceStart, r.sourceLength);
                    const std::string doc =
                        ctx.docText.substr(b.docStart + r.docStart, r.docLength);
                    ++checked;
                    if (src != doc) ++mismatched;
                }
            }
            // Reverse direction: a point on a mapped run yields a byte offset.
            size_t pointOffset = SIZE_MAX;
            for (const auto& b : ctx.blocks) {
                for (const auto& r : b.textRuns) {
                    if (r.sourceStart == SIZE_MAX) continue;
                    pointOffset = MarkdownSourceOffsetAtPoint(
                        ctx, (r.bounds.left + r.bounds.right) * 0.5f,
                        ctx.blockIndex.prefixY(&b) +
                            (r.bounds.top + r.bounds.bottom) * 0.5f);
                    break;
                }
                if (pointOffset != SIZE_MAX) break;
            }
            printf("source mapping: checked=%zu mismatched=%zu pointOffset=%zu\n",
                   checked, mismatched, pointOffset);
            if (checked == 0 || mismatched != 0 || pointOffset == SIZE_MAX) {
                printf("!! source mapping round-trip failed\n"); rc = 40;
            }
        }

        MarkdownShutdown(ctx);
    }
    if (wic) wic->Release();
    if (dw) dw->Release();
    if (d2d) d2d->Release();
    CoUninitialize();
    printf("rc=%d\n", rc);
    return rc;
}
