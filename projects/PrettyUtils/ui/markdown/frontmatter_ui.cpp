#include "frontmatter_ui.h"
#include "utils.h"

#include <algorithm>
#include <string>
#include <vector>

// Read-only front-matter strip: renders the standard properties (title, tags,
// dates, ...) as formatted rows/chips above the document body, using the
// default rule set from frontmatter.h. Tinta's strip is interactive (drag,
// overflow menus, an editor); that is host-side UI and is not part of the
// rendering kernel, so only the layout half is ported here.
float layoutFrontmatterStrip(MarkdownContext& ctx,
                             const std::vector<fm::Property>& properties,
                             float x, float y, float width, float scale,
                             bool /*preview*/) {
    if (width <= 0.0f || properties.empty()) return y;

    static const fm::Settings kDefaults;  // title / tags / created / ... rule set

    const float top = y;
    const float gapX = 6.0f * scale, rowGap = 5.0f * scale;
    const float right = x + width;
    float gx = x, gy = y, lineH = 0.0f;

    auto textColor = [&](bool large) {
        D2D1_COLOR_F c = large ? ctx.theme.heading : ctx.theme.text;
        if (!large) c.a *= 0.85f;
        return c;
    };

    auto emit = [&](const std::wstring& text, bool chip, bool large,
                    D2D1_COLOR_F color) {
        if (text.empty() || !ctx.dwriteFactory || !ctx.textFormat) return;
        const float pad = chip ? 6.0f * scale : 0.0f;
        IDWriteTextLayout* layout = nullptr;
        ctx.dwriteFactory->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()), ctx.textFormat,
            std::max(1.0f, width - pad * 2.0f), 10000.0f, &layout);
        if (!layout) return;
        const DWRITE_TEXT_RANGE all{0, static_cast<UINT32>(text.size())};
        layout->SetFontSize((large ? 18.0f : 12.0f) * scale, all);
        if (large) layout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, all);
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);

        DWRITE_TEXT_METRICS m{};
        layout->GetMetrics(&m);
        const float w = std::min(width, m.widthIncludingTrailingWhitespace + pad * 2.0f);
        const float h = m.height + (chip ? 4.0f * scale : 0.0f);
        if (gx > x && (large || gx + w > right + 0.1f)) {  // wrap to next line
            gy += lineH + rowGap;
            gx = x;
            lineH = 0.0f;
        }
        const D2D1_RECT_F bounds = D2D1::RectF(gx, gy, gx + w, gy + h);
        if (chip) {
            LayoutShape shape;
            shape.type = LayoutShapeType::RoundedRectangle;
            shape.rect = bounds;
            shape.fill = ctx.theme.accent;
            shape.fill.a = 0.12f;
            shape.stroke = D2D1::ColorF(0, 0.0f);
            shape.strokeWidth = 0.0f;
            shape.radius = 5.0f * scale;
            ctx.layoutShapes.push_back(shape);
        }
        LayoutTextRun run;
        run.layout = layout;  // retained; released by clearLayoutCache
        run.pos = D2D1::Point2F(gx + pad, gy + (chip ? 2.0f * scale : 0.0f));
        run.bounds = bounds;
        run.color = color;
        ctx.layoutTextRuns.push_back(run);

        gx += w + gapX;
        lineH = std::max(lineH, h);
        if (large) {  // a large value always occupies its own row
            gy += lineH + rowGap;
            gx = x;
            lineH = 0.0f;
        }
    };

    auto findProperty = [&properties](const std::string& key) -> const fm::Property* {
        for (const auto& p : properties) {
            if (p.key == key) return &p;
        }
        return nullptr;
    };

    const std::string now = fm::utcNow();
    for (const auto& rule : kDefaults.rules) {
        if (!rule.show) continue;
        const fm::Property* p = findProperty(rule.key);
        if (!p) continue;

        const std::vector<fm::Format> options = fm::formats(p->kind);
        const fm::Format format =
            std::find(options.begin(), options.end(), rule.format) != options.end()
                ? rule.format
                : options.front();
        const bool large = (format == fm::Format::Large);

        if (p->kind == fm::Kind::List && format != fm::Format::Count) {
            if (rule.label) emit(toWide(p->key) + L":", false, false, textColor(false));
            const size_t count = rule.limit
                ? std::min(p->items.size(), static_cast<size_t>(rule.limit))
                : p->items.size();
            for (size_t i = 0; i < count; i++) {
                std::wstring item =
                    (format == fm::Format::Hashtags ? L"#" : L"") + toWide(p->items[i]);
                if (format == fm::Format::Comma && i + 1 < count) item += L",";
                emit(item, format == fm::Format::Chips, false, ctx.theme.accent);
            }
            if (count < p->items.size()) {
                emit(L"+" + std::to_wstring(p->items.size() - count), true, false,
                     ctx.theme.accent);
            }
        } else {
            std::wstring value = toWide(fm::formatValue(*p, format, now));
            if (rule.label) value = toWide(p->key) + L": " + value;
            emit(value, false, large, textColor(large));
        }
    }

    const float bottom = (lineH > 0.0f) ? gy + lineH : gy;
    if (bottom <= top) return y;

    D2D1_COLOR_F sep = ctx.theme.text;
    sep.a *= 0.12f;
    ctx.layoutLines.push_back({D2D1::Point2F(x, bottom + 7.0f * scale),
                               D2D1::Point2F(right, bottom + 7.0f * scale), sep, scale});
    ctx.layoutMaxWidth = std::max(ctx.layoutMaxWidth, width);
    return bottom + 22.0f * scale;
}
