#include "stdafx.h"
#include "QueryRegistry.h"

#include "EmbeddedQueries.h"
#include "TreeSitterLanguageLoader.h"
#include "TreeSitterParser.h"
#include "plugin/LanguagePluginManager.h"

#include <cctype>
#include <filesystem>
#include <fstream>

namespace syntax {

namespace {
namespace fs = std::filesystem;

bool ReadQueryFile(const std::wstring& path, std::string& out) {
  std::ifstream file(fs::path(path), std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return true;
}

// Prefers the queries shipped with an installed plugin (download) and falls back
// to the queries compiled into the binary.
std::string PreferInstalledHighlights(const std::string& language, const std::string& embedded) {
  const std::vector<std::wstring> files =
      LanguagePluginManager::Instance().InstalledHighlightQueries(language);
  if (files.empty()) return embedded;
  std::string joined;
  for (const std::wstring& file : files) {
    std::string text;
    if (!ReadQueryFile(file, text)) return embedded;
    joined += text;
    joined += '\n';
  }
  return joined;
}

std::string PreferInstalledFold(const std::string& language, const std::string& embedded) {
  const std::wstring file = LanguagePluginManager::Instance().InstalledFoldQuery(language);
  if (file.empty()) return embedded;
  std::string text;
  if (!ReadQueryFile(file, text)) return embedded;
  return text;
}

}  // namespace

QueryRegistry::QueryRegistry() = default;
QueryRegistry::~QueryRegistry() = default;

std::string QueryRegistry::NormalizeLanguage(const std::string& language) {
  std::string lower;
  lower.reserve(language.size());
  for (const char c : language) {
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }

  if (lower == "cpp" || lower == "c++" || lower == "cxx" || lower == "c/c++") return "cpp";
  if (lower == "c") return "c";
  if (lower == "cmake") return "cmake";
  if (lower == "rust" || lower == "rs") return "rust";
  if (lower == "json" || lower == "jsonc" || lower == "json5") return "json";
  if (lower == "xml" || lower == "svg" || lower == "xsd" || lower == "xslt" ||
      lower == "xsl" || lower == "rng") {
    return "xml";
  }
  if (lower == "yaml" || lower == "yml") return "yaml";
  if (lower == "javascript" || lower == "js" || lower == "jsx" || lower == "mjs" ||
      lower == "cjs") {
    return "javascript";
  }
  if (lower == "typescript" || lower == "ts" || lower == "mts" || lower == "cts") {
    return "typescript";
  }
  if (lower == "tsx") return "tsx";
  if (lower == "vue") return "vue";
  if (lower == "html" || lower == "htm" || lower == "xhtml") return "html";
  if (lower == "css") return "css";
  if (lower == "python" || lower == "py" || lower == "pyi" || lower == "python3") {
    return "python";
  }
  if (lower == "bash" || lower == "sh" || lower == "shell") return "bash";
  if (lower == "sql") return "sql";
  if (lower == "batch" || lower == "bat" || lower == "cmd") return "batch";
  if (lower == "powershell" || lower == "pwsh" || lower == "ps1" || lower == "psm1" ||
      lower == "psd1") {
    return "powershell";
  }
  if (lower == "markdown" || lower == "md" || lower == "mdown" || lower == "mkd") {
    return "markdown";
  }
  if (lower == "proto" || lower == "protobuf" || lower == "proto3") return "proto";

  // Plugin-provided languages are declared by the manifest's `languages` field.
  // Resolving them here is what lets a new grammar ship without a client build.
  if (LanguagePluginManager::Instance().HasPluginLanguage(lower)) return lower;
  return {};
}

bool QueryRegistry::IsSupported(const std::string& language) {
  return !NormalizeLanguage(language).empty();
}

bool QueryRegistry::Initialize() {
  return LoadCoreRuntime();
}

void QueryRegistry::Shutdown() {
  std::lock_guard<std::mutex> lock(mutex_);
  languages_.clear();
}

TreeSitterParser* QueryRegistry::EnsureLanguage(const std::string& normalized_language) {
  const auto existing = languages_.find(normalized_language);
  if (existing != languages_.end()) return existing->second.get();

  const TSLanguage* language = LoadLanguageModule(normalized_language);
  if (language == nullptr) {
    languages_.emplace(normalized_language, nullptr);  // Remember the failure.
    return nullptr;
  }

  auto parser = std::make_unique<TreeSitterParser>();
  const auto init_parser = [&](const std::string& query, const std::string& fold) {
    return parser->Init(language, PreferInstalledHighlights(normalized_language, query),
                        PreferInstalledFold(normalized_language, fold));
  };
  bool initialized = false;
  if (normalized_language == "cpp") {
    // C++ highlighting is the C query, a namespace capture, then the C++
    // additions. The C query supplies comments/numbers/strings/preprocessor. The
    // namespace pattern is placed before the C++ query on purpose: lowercase
    // namespaces like `std` only reach @namespace, while capitalized scopes are
    // upgraded to @type by the later pattern.
    const std::string cpp_query = std::string(embedded::kQueryC) + "\n" +
                                  "(namespace_identifier) @namespace\n" +
                                  embedded::kQueryCpp;
    initialized = init_parser(cpp_query, embedded::kFoldCpp);
  } else if (normalized_language == "rust") {
    initialized = init_parser(embedded::kQueryRust, embedded::kFoldRust);
  } else if (normalized_language == "c") {
    initialized = init_parser(embedded::kQueryC, embedded::kFoldC);
  } else if (normalized_language == "cmake") {
    initialized = init_parser(embedded::kQueryCmake, embedded::kFoldCmake);
  } else if (normalized_language == "json") {
    initialized = init_parser(embedded::kQueryJson, embedded::kFoldJson);
  } else if (normalized_language == "xml") {
    initialized = init_parser(embedded::kQueryXml, embedded::kFoldXml);
  } else if (normalized_language == "yaml") {
    initialized = init_parser(embedded::kQueryYaml, embedded::kFoldYaml);
  } else if (normalized_language == "javascript") {
    // Upstream splits the highlights across three query files; concatenate them
    // in the upstream order so later patterns keep priority.
    const std::string js_query = std::string(embedded::kQueryJavascript) + "\n" +
                                 embedded::kQueryJavascriptJsx + "\n" +
                                 embedded::kQueryJavascriptParams;
    initialized = init_parser(js_query, embedded::kFoldJavascript);
  } else if (normalized_language == "typescript") {
    // TypeScript extends JavaScript, so the generic JS rules run first and the
    // TS-specific rules (types/keywords/parameters) come last to win. The JS
    // highlights-params query is deliberately omitted: the TS grammar wraps
    // parameters in required_parameter/optional_parameter, so
    // `(formal_parameters (identifier) ...)` is a structural error and would
    // make ts_query_new reject the whole query. TS has its own
    // required/optional parameter rules instead.
    const std::string ts_query = std::string(embedded::kQueryJavascript) + "\n" +
                                 embedded::kQueryTypescript;
    initialized = init_parser(ts_query, embedded::kFoldTypescript);
  } else if (normalized_language == "tsx") {
    // TSX is the TypeScript grammar with JSX; JS generics/JSX first and the
    // TS-specific rules last so they win.
    const std::string tsx_query = std::string(embedded::kQueryJavascript) + "\n" +
                                  embedded::kQueryJavascriptJsx + "\n" +
                                  embedded::kQueryTypescript;
    initialized = init_parser(tsx_query, embedded::kFoldTypescript);
  } else if (normalized_language == "vue") {
    // Vue single-file components. `kQueryVue` starts with `; inherits: html_tags`,
    // so the shared tag rules come first (this is the bundled fallback; the
    // downloaded plugin supplies the same files).
    const std::string vue_query = std::string(embedded::kQueryVueHtmlTags) + "\n" +
                                  embedded::kQueryVue;
    initialized = init_parser(vue_query, embedded::kFoldVue);
    if (initialized) {
      // <script> is TS/JS by default, <style> is CSS, and {{ ... }} / directive
      // values are TS expressions. A second, later layer selects the TSX grammar
      // for <script lang="tsx"> / lang="jsx"> (see below).
      const TSLanguage* ts_language = LoadLanguageModule("typescript");
      if (ts_language != nullptr) {
        const std::string ts_query = std::string(embedded::kQueryJavascript) + "\n" +
                                     embedded::kQueryTypescript;
        parser->AddInjection(ts_language, ts_query,
                             "(script_element (raw_text) @content)");
        parser->AddInjection(ts_language, ts_query,
                             "(interpolation (raw_text) @content)");
        parser->AddInjection(
            ts_language, ts_query,
            "(directive_attribute (quoted_attribute_value (attribute_value) @content))");
      }
      // <script lang="tsx"> / <script lang="jsx"> uses the TSX grammar. Added
      // after the typescript layer so its captures win for those scripts (the
      // range predicate selects the grammar by the `lang` attribute).
      const TSLanguage* tsx_language = LoadLanguageModule("tsx");
      if (tsx_language != nullptr) {
        const std::string tsx_query = std::string(embedded::kQueryJavascript) + "\n" +
                                      embedded::kQueryJavascriptJsx + "\n" +
                                      embedded::kQueryTypescript;
        const std::string tsx_range =
            "(script_element (start_tag (tag_name) @_tag "
            "(attribute (attribute_name) @_attr "
            "(quoted_attribute_value (attribute_value) @lang))) "
            "(raw_text) @content) "
            "(#eq? @_attr \"lang\") (#any-of? @lang \"tsx\" \"jsx\")";
        parser->AddInjection(tsx_language, tsx_query, tsx_range);
      }
      const TSLanguage* css_language = LoadLanguageModule("css");
      if (css_language != nullptr) {
        parser->AddInjection(css_language, embedded::kQueryCss,
                             "(style_element (raw_text) @content)");
      }
    }
  } else if (normalized_language == "html") {
    initialized = init_parser(embedded::kQueryHtml, embedded::kFoldHtml);
    if (initialized) {
      // <script> content is JavaScript, <style> content is CSS. The injected
      // grammar's captures are painted as later layers, overriding HTML.
      const TSLanguage* js_language = LoadLanguageModule("javascript");
      if (js_language != nullptr) {
        const std::string js_query = std::string(embedded::kQueryJavascript) + "\n" +
                                     embedded::kQueryJavascriptParams;
        parser->AddInjection(js_language, js_query,
                             "(script_element (raw_text) @content)");
      }
      const TSLanguage* css_language = LoadLanguageModule("css");
      if (css_language != nullptr) {
        parser->AddInjection(css_language, embedded::kQueryCss,
                             "(style_element (raw_text) @content)");
      }
    }
  } else if (normalized_language == "css") {
    initialized = init_parser(embedded::kQueryCss, embedded::kFoldCss);
  } else if (normalized_language == "python") {
    initialized = init_parser(embedded::kQueryPython, embedded::kFoldPython);
  } else if (normalized_language == "bash") {
    initialized = init_parser(embedded::kQueryBash, embedded::kFoldBash);
  } else if (normalized_language == "sql") {
    initialized = init_parser(embedded::kQuerySql, embedded::kFoldSql);
  } else if (normalized_language == "batch") {
    initialized = init_parser(embedded::kQueryBatch, embedded::kFoldBatch);
  } else if (normalized_language == "powershell") {
    initialized = init_parser(embedded::kQueryPowershell, embedded::kFoldPowershell);
  } else if (normalized_language == "proto") {
    // Upstream highlights first; the local extras add the field/enum/oneof names
    // and `stream` that the upstream query leaves uncaptured.
    const std::string proto_query = std::string(embedded::kQueryProto) + "\n" +
                                    embedded::kQueryProtoExtra;
    initialized = init_parser(proto_query, embedded::kFoldProto);
  } else if (normalized_language == "markdown") {
    // Markdown is a two-grammar setup: the block grammar produces (inline) nodes
    // that a second parser re-parses with the inline grammar.
    const TSLanguage* inline_language = LoadLanguageModule("markdown_inline");
    initialized =
        inline_language != nullptr &&
        init_parser(embedded::kQueryMarkdown, embedded::kFoldMarkdown) &&
        parser->AddInjection(inline_language, embedded::kQueryMarkdownInline,
                             "(inline) @content");
  } else {
    // Generic plugin-provided language: no client-side query table is needed.
    // PreferInstalledHighlights/Fold supply the package's own query files.
    initialized = init_parser("", "");
  }

  if (!initialized) {
    languages_.emplace(normalized_language, nullptr);  // Remember the failure.
    return nullptr;
  }

  return languages_.emplace(normalized_language, std::move(parser)).first->second.get();
}

TreeSitterParser* QueryRegistry::Find(const std::string& normalized_language) {
  std::lock_guard<std::mutex> lock(mutex_);
  return EnsureLanguage(normalized_language);
}

void QueryRegistry::Invalidate(const std::string& normalized_language) {
  std::lock_guard<std::mutex> lock(mutex_);
  languages_.erase(normalized_language);
}

}  // namespace syntax
