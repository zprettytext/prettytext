#include "mermaid.h"
#include "mermaid_ext.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static std::vector<std::string> extractMermaid(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line, cur;
    bool inBlock = false;
    while (std::getline(in, line)) {
        std::string t = line;
        while (!t.empty() && (t.back() == '\r' || t.back() == ' ' || t.back() == '\t'))
            t.pop_back();
        if (!inBlock && t.rfind("```mermaid", 0) == 0) { inBlock = true; cur.clear(); continue; }
        if (inBlock && t == "```") { out.push_back(cur); inBlock = false; continue; }
        if (inBlock) { cur += line; cur += "\n"; }
    }
    return out;
}

static mermaidext::Size measure(const std::string& text,
                                const mermaidext::TextStyle& st, float wrap) {
    float scale = st.scale > 0 ? st.scale : 1.0f;
    size_t lines = 1, maxLen = 0, cur = 0;
    for (char c : text) {
        if (c == '\n') { ++lines; if (cur > maxLen) maxLen = cur; cur = 0; }
        else ++cur;
    }
    if (cur > maxLen) maxLen = cur;
    float w = (float)maxLen * 7.0f * scale;
    if (wrap > 0.0f && w > wrap) w = wrap;
    return mermaidext::Size{w, (float)lines * 16.0f * scale};
}

static const char* kindName(mermaidext::Kind k) {
    switch (k) {
        case mermaidext::Kind::Flowchart: return "flowchart";
        case mermaidext::Kind::Sequence: return "sequence";
        case mermaidext::Kind::Class: return "class";
        case mermaidext::Kind::State: return "state";
        case mermaidext::Kind::Er: return "er";
        case mermaidext::Kind::Pie: return "pie";
        case mermaidext::Kind::Git: return "git";
        case mermaidext::Kind::Gantt: return "gantt";
        case mermaidext::Kind::Mindmap: return "mindmap";
        case mermaidext::Kind::Timeline: return "timeline";
        case mermaidext::Kind::Journey: return "journey";
        case mermaidext::Kind::Quadrant: return "quadrant";
        case mermaidext::Kind::XyChart: return "xychart";
        case mermaidext::Kind::Packet: return "packet";
        case mermaidext::Kind::Kanban: return "kanban";
        case mermaidext::Kind::Requirement: return "requirement";
        case mermaidext::Kind::C4: return "c4";
        case mermaidext::Kind::Architecture: return "architecture";
        case mermaidext::Kind::Block: return "block";
        case mermaidext::Kind::Radar: return "radar";
        case mermaidext::Kind::Sankey: return "sankey";
        case mermaidext::Kind::Treemap: return "treemap";
        default: return "NONE";
    }
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: probe <markdown-file>\n"); return 2; }
    std::ifstream f(argv[1], std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::vector<std::string> blocks = extractMermaid(ss.str());
    printf("mermaid blocks: %zu\n", blocks.size());
    int fails = 0;
    for (size_t i = 0; i < blocks.size(); i++) {
        mermaidext::Kind kind = mermaidext::detectKind(blocks[i]);
        if (kind == mermaidext::Kind::Flowchart) {
            mermaid::ParseResult pr = mermaid::parse(blocks[i]);
            printf("  [%zu] %-12s parse=%d nodes=%zu edges=%zu", i + 1,
                   kindName(kind), (int)pr.success, pr.diagram.nodes.size(),
                   pr.diagram.edges.size());
            if (pr.success) {
                std::vector<mermaid::Size> sizes(pr.diagram.nodes.size(),
                                                 mermaid::Size{80.0f, 40.0f});
                mermaid::Layout lay = mermaid::layout(pr.diagram, sizes, 40.0f, 50.0f);
                size_t maxRank = 0;
                for (size_t r : lay.ranks) if (r > maxRank) maxRank = r;
                printf("  layout=%.0fx%.0f maxRank=%zu ranks=[", lay.width, lay.height,
                       maxRank);
                for (size_t k = 0; k < lay.ranks.size(); k++)
                    printf("%s%zu", k ? "," : "", lay.ranks[k]);
                printf("]");
            } else {
                printf("  ERR=%s (line %zu)", pr.error.c_str(), pr.errorLine);
                // Retry with `-. <label> .->` normalized to a plain `-.->`
                // to confirm the dashed label is the only blocker.
                std::string norm;
                for (size_t k = 0; k < blocks[i].size();) {
                    if (blocks[i][k] == '-' && k + 1 < blocks[i].size() &&
                        blocks[i][k + 1] == '.' &&
                        blocks[i].compare(k, 4, "-.->") != 0) {
                        size_t end = blocks[i].find(".->", k + 2);
                        if (end != std::string::npos) {
                            norm += "-.->";
                            k = end + 3;
                            continue;
                        }
                    }
                    norm += blocks[i][k++];
                }
                mermaid::ParseResult p2 = mermaid::parse(norm);
                printf("\n      retry w/o dashed labels: parse=%d nodes=%zu edges=%zu",
                       (int)p2.success, p2.diagram.nodes.size(),
                       p2.diagram.edges.size());
                ++fails;
            }
            printf("\n");
        } else if (kind == mermaidext::Kind::None) {
            printf("  [%zu] %-12s NOT DETECTED\n", i + 1, kindName(kind));
            ++fails;
        } else {
            mermaidext::Built b = mermaidext::build(kind, blocks[i], measure, 1.0f);
            printf("  [%zu] %-12s ok=%d %.0fx%.0f prims=%zu", i + 1, kindName(kind),
                   (int)b.ok, b.width, b.height, b.prims.size());
            if (!b.ok) { printf("  ERR=%s", b.error.c_str()); ++fails; }
            printf("\n");
        }
    }
    printf("fails=%d\n", fails);

    // Narrow down which flowchart construct(s) fail.
    struct TC { const char* name; const char* src; };
    const TC tcs[] = {
        {"basic", "graph TD\n  A[Start] --> B[End]\n"},
        {"edge label", "graph TD\n  A -->|yes| B\n"},
        {"diamond", "graph TD\n  A{x y} --> B\n"},
        {"stadium", "graph TD\n  A([Done]) --> B\n"},
        {"cylinder", "graph TD\n  A[(Store)] --> B\n"},
        {"circle", "graph TD\n  A((C)) --> B\n"},
        {"subgraph", "graph TD\n  subgraph S[Stage]\n    A --> B\n  end\n"},
        {"classDef", "graph TD\n  classDef cool fill:#fff,stroke:#000\n  A --> B\n"},
        {"class assign", "graph TD\n  A:::cool --> B\n"},
        {"dashed labeled", "graph TD\n  A -. diag .-> B\n"},
        {"dashed plain", "graph TD\n  A -.-> B\n"},
        {"multi link", "graph TD\n  A --> B --> C\n"},
        {"chn label", "graph TD\n  A[提交] --> B{检查}\n"},
    };
    printf("flowchart constructs:\n");
    for (const auto& tc : tcs) {
        mermaid::ParseResult pr = mermaid::parse(tc.src);
        if (pr.success) {
            printf("  %-16s OK\n", tc.name);
        } else {
            printf("  %-16s FAIL line=%zu  %s\n", tc.name, pr.errorLine,
                   pr.error.c_str());
        }
    }
    printf("flowchart layout ranks:\n");
    {
        struct LS { const char* name; const char* src; };
        const LS lss[] = {
            {"chain", "graph TD\n  A --> B\n  B --> C\n"},
            {"diamond", "graph TD\n  A --> B\n  A --> C\n  B --> D\n  C --> D\n"},
            {"back dashed", "graph TD\n  A --> B\n  B --> C\n  C -.-> A\n"},
            {"back dashed lbl", "graph TD\n  A --> B\n  B --> C\n  C -. back .-> A\n"},
            {"subgraph", "graph TD\n  subgraph S\n    A --> B\n  end\n  B --> C\n"},
            {"branch+back", "graph TD\n  A --> B\n  B --> C\n  B --> X\n  C --> D\n  X -.-> A\n"},
        };
        for (const auto& ls : lss) {
            mermaid::ParseResult pr = mermaid::parse(ls.src);
            if (!pr.success) {
                printf("  %-16s PARSE FAIL: %s\n", ls.name, pr.error.c_str());
                continue;
            }
            std::vector<mermaid::Size> sz(pr.diagram.nodes.size(),
                                          mermaid::Size{80.0f, 40.0f});
            mermaid::Layout lay = mermaid::layout(pr.diagram, sz, 40.0f, 50.0f);
            printf("  %-16s %.0fx%.0f ranks=[", ls.name, lay.width, lay.height);
            for (size_t k = 0; k < lay.ranks.size(); k++)
                printf("%s%zu", k ? "," : "", lay.ranks[k]);
            printf("]\n");
        }
    }
    return fails ? 1 : 0;
}
