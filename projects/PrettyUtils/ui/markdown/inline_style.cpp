#include "inline_style.h"
#include "link_target.h"

#include <cctype>
#include <filesystem>

namespace {

// Local converters keep this file free of editor.cpp for the test target
std::wstring refToWide(const std::string& str) {
    if (str.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, 0, str.c_str(),
                                     (int)str.size(), nullptr, 0);
    std::wstring out(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), &out[0],
                        length);
    return out;
}

std::string refToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                     (int)wide.size(), nullptr, 0, nullptr,
                                     nullptr);
    std::string out(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), &out[0],
                        length, nullptr, nullptr);
    return out;
}

// A real [text](target) whose target is a local text-file path gets the
// same live/broken treatment as a plain-text reference - any extension
// the plain-path scanner recognizes, not just markdown (#162)
bool isLocalFileRefUrl(const std::string& url) {
    if (url.empty()) return false;
    if (url.find("://") != std::string::npos) return false;
    if (url.rfind("//", 0) == 0 || url.rfind("\\\\", 0) == 0) return false;
    for (size_t i = 0; i < url.size(); i++) {
        if (url[i] == ':' &&
            !(i == 1 && std::isalpha(static_cast<unsigned char>(url[0])))) {
            return false;  // wiki:, mailto:, and other schemes
        }
    }
    return qmd::fileRefKnownExtension(url);
}

// Resolves against the current file's folder and checks the disk, cached
// per resolved path until the next full relayout
bool resolveFileRef(MarkdownContext& ctx, const std::string& raw, std::string& absOut) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path path(refToWide(raw));
    if (path.is_relative()) {
        if (ctx.currentFile.empty()) {
            absOut = raw;
            return false;  // unsaved buffer: nothing to resolve against
        }
        path = fs::path(refToWide(ctx.currentFile)).parent_path() / path;
    }
    path = path.lexically_normal();
    absOut = refToUtf8(path.wstring());
    auto found = ctx.fileRefCache.find(absOut);
    if (found != ctx.fileRefCache.end()) return found->second;
    bool exists = fs::exists(path, ec) && !fs::is_directory(path, ec);
    ctx.fileRefCache[absOut] = exists;
    return exists;
}

}  // namespace

IDWriteTextFormat* emphasisFormat(MarkdownContext& ctx, IDWriteTextFormat* base, bool bold, bool italic) {
    IDWriteTextFormat* fmt = nullptr;
    if (bold && italic) fmt = ctx.boldItalicFormat ? ctx.boldItalicFormat : ctx.boldFormat;
    else if (bold) fmt = ctx.boldFormat;
    else if (italic) fmt = ctx.italicFormat;
    return fmt ? fmt : base;
}

IDWriteTextFormat* inlineCodeFormat(MarkdownContext& ctx, bool bold, bool italic) {
    IDWriteTextFormat* fmt = nullptr;
    if (bold && italic) fmt = ctx.codeBoldItalicFormat;
    else if (bold) fmt = ctx.codeBoldFormat;
    else if (italic) fmt = ctx.codeItalicFormat;
    return fmt ? fmt : ctx.codeFormat;
}

void flattenInline(MarkdownContext& ctx, const std::vector<ElementPtr>& elements,
                   const InlineStyle& inherited, float lineHeight,
                   std::vector<StyledRun>& out) {
    for (const auto& elem : elements) {
        InlineStyle st = inherited;
        switch (elem->type) {
            case ElementType::Text:
            case ElementType::Code:
            case ElementType::Image:
            case ElementType::Ruby:
            case ElementType::SoftBreak:
            case ElementType::HardBreak:
            case ElementType::MathInline:
            case ElementType::MathDisplay:
                out.push_back({elem, st});
                continue;

            case ElementType::Strong:
            case ElementType::Emphasis:
                st.bold = st.bold || elem->type == ElementType::Strong;
                st.italic = st.italic || elem->type == ElementType::Emphasis;
                if (!st.fixedSize) st.format = emphasisFormat(ctx, st.format, st.bold, st.italic);
                break;

            case ElementType::Strikethrough:
                st.hasStrike = true;
                break;

            case ElementType::Highlight:
                // ==text== renders on a marker-pen background
                st.hasBg = true;
                st.bgColor = themeHighlightBackground(ctx.theme);
                if (ctx.theme.highlightText) st.color = *ctx.theme.highlightText;
                break;

            case ElementType::Superscript:
            case ElementType::Subscript:
                // Small text; NEAR alignment already sits sup at the top of the line
                if (ctx.supSubFormat) {
                    st.format = ctx.supSubFormat;
                    st.fixedSize = true;
                }
                if (elem->type == ElementType::Subscript) st.drawYOffset = lineHeight * 0.38f;
                break;

            case ElementType::FootnoteReference:
                st.anchorId = elem->title;
                if (ctx.supSubFormat) { st.format = ctx.supSubFormat; st.fixedSize = true; }
                [[fallthrough]];
            case ElementType::FootnoteBacklink:
            case ElementType::Link: {
                st.color = ctx.theme.link;
                st.linkUrl = elem->url;
                st.isLink = true;
                qmd::LinkTarget target;
                if (elem->url.rfind("fileref:", 0) == 0) {
                    target.path = qmd::decodeLinkComponent(elem->url.substr(8));
                } else {
                    auto parsed = qmd::splitLinkTarget(elem->url);
                    if (isLocalFileRefUrl(parsed.path) &&
                        (!parsed.hasFragment || qmd::fileRefIsMarkdown(parsed.path))) {
                        target = std::move(parsed);
                    }
                }
                if (!target.path.empty()) {
                    std::string resolved;
                    bool exists = resolveFileRef(ctx, target.path, resolved);
                    target.path = std::move(resolved);
                    st.linkUrl = (exists ? "fileref-ok:" : "fileref-missing:") +
                                 qmd::encodeLinkTarget(target);
                    if (!exists) st.color.a *= 0.45f;
                }
                break;
            }

            default:
                break;  // unknown wrapper: keep the style and descend
        }
        flattenInline(ctx, elem->children, st, lineHeight, out);
    }
}
