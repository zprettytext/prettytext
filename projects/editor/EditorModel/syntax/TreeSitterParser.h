#pragma once

#include "SyntaxTypes.h"
#include "TextSource.h"

#include "tree_sitter/api.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <regex>
#include <string>
#include <unordered_map>
#include <vector>

namespace syntax {

// Cancellation and time limit for one parse. The owner may set `cancel` from any
// thread; the parser sets `timed_out` when `budget_ms` expired, so the caller can
// tell a timeout from a plain cancellation. Some inputs (a multi-megabyte single
// token, for example) make tree-sitter run for minutes, so a parse must be
// interruptible.
struct ParseControl {
  std::atomic<bool> cancel{false};
  std::atomic<bool> timed_out{false};
  uint32_t budget_ms = 0;  // 0 = no limit
};

namespace detail {
// tree-sitter handles are opaque, so ownership is RAII via a custom deleter
// (unique_ptr<incomplete type, D> only ever calls the C delete function).
struct TSParserDeleter {
  void operator()(TSParser* parser) const {
    if (parser != nullptr) ts_parser_delete(parser);
  }
};
struct TSQueryDeleter {
  void operator()(TSQuery* query) const {
    if (query != nullptr) ts_query_delete(query);
  }
};
}  // namespace detail

using ParserPtr = std::unique_ptr<TSParser, detail::TSParserDeleter>;
using QueryPtr = std::unique_ptr<TSQuery, detail::TSQueryDeleter>;

// Owns a TSParser and a compiled highlight/fold query for one language.
//
// Not thread-safe: parsing and querying share the compiled queries and the
// regex/predicate caches, so callers must serialize them (TreeSitterParser is
// only used from the service with that guarantee).
class TreeSitterParser {
public:
  TreeSitterParser();
  ~TreeSitterParser();
  TreeSitterParser(const TreeSitterParser&) = delete;
  TreeSitterParser& operator=(const TreeSitterParser&) = delete;

  // `language` and the query sources must outlive this instance. Returns false
  // when the parser language is rejected (ABI mismatch) or the highlight query
  // fails to compile. An empty or invalid fold query disables folding without
  // failing initialization.
  bool Init(const TSLanguage* language, const std::string& query_source,
            const std::string& fold_query_source = std::string());
  bool IsValid() const { return parser_ != nullptr && query_ != nullptr; }
  bool HasFoldQuery() const { return fold_query_ != nullptr; }

  // Adds a secondary grammar layer (markdown inline, HTML script/style, ...).
  // `range_query_source` is compiled against the *primary* grammar and yields the
  // byte ranges to reparse (e.g. "(inline) @content" or
  // "(script_element (raw_text) @content)"); `query_source` is compiled against
  // `language`. Layers are painted in the order added, so later layers override
  // earlier ones. Returns false when the parser/query cannot be created; a failed
  // layer is not added and already-added layers stay usable.
  bool AddInjection(const TSLanguage* language, const std::string& query_source,
                    const std::string& range_query_source);
  bool HasInjections() const { return !injections_.empty(); }

  // Full parse via a TSInput reading from `source`; caller owns the returned
  // tree (ts_tree_delete). With `control`, the parse stops when the token is
  // cancelled or its time budget expires and returns nullptr; the parser is then
  // reset so the next parse starts from scratch.
  TSTree* Parse(const TextSource& source);
  TSTree* Parse(const TextSource& source, ParseControl* control);

  // Applies `edit` to `old_tree` (which is consumed) and reparses from `source`;
  // caller owns the returned tree.
  TSTree* ParseIncremental(const TextSource& source, TSTree* old_tree, const TSInputEdit& edit);
  TSTree* ParseIncremental(const TextSource& source, TSTree* old_tree, const TSInputEdit& edit,
                           ParseControl* control);

  // Builds one tree per injection layer from the ranges matched on `main_tree`.
  // `out` and `out_ranges` are cleared and receive one owned tree (nullptr when
  // that layer matched no ranges) plus the sorted, disjoint byte ranges the tree
  // was parsed from (used to clip gap-spanning captures). Caller owns the trees.
  void ParseInjections(TSTree* main_tree, const TextSource& source,
                       std::vector<TSTree*>& out,
                       std::vector<std::vector<TSRange>>& out_ranges,
                       ParseControl* control = nullptr);

  // Finds the bracket pair around `byte_offset`: the bracket under the offset
  // (or immediately before it) and its match. Only brackets that are real
  // single-character tokens in the tree count, so brackets inside strings or
  // comments are ignored. `tree` may be null (plain text scan). The scan is
  // bounded in each direction.
  BracketMatch FindBracketMatch(TSTree* tree, const TextSource& source, uint32_t byte_offset);

  // True when the tree's root contains an ERROR or MISSING node.
  bool TreeHasError(TSTree* tree) const;

  // Executes the highlight query over [start_byte, end_byte) and resolves
  // capture precedence into per-line spans sorted by start byte. `start_line`
  // is the line number of `start_byte`; emitted spans are limited to that range.
  // Pass 0..source.Size() and 0 for the whole document. `source` must be the
  // text the tree was parsed from.
  void Highlight(TSTree* tree, const TextSource& source, uint32_t start_byte,
                 uint32_t end_byte, uint32_t start_line, std::vector<HighlightSpan>& out);

  // Same, but additionally runs each injection layer's highlight query over its
  // tree and lets later layers override earlier ones (layer precedence).
  // `injection_ranges[i]` are the byte ranges tree i was parsed from; injected
  // captures are clipped to them so a node spanning the gaps between ranges
  // cannot paint over the primary grammar.
  void Highlight(TSTree* tree, const std::vector<TSTree*>& injection_trees,
                 const std::vector<std::vector<TSRange>>& injection_ranges,
                 const TextSource& source, uint32_t start_byte, uint32_t end_byte,
                 uint32_t start_line, std::vector<HighlightSpan>& out);

  // Executes the fold query over [start_byte, end_byte); returns line ranges
  // sorted by start line. Nodes that intersect the range are returned, so a
  // fold starting inside the range has a correct end line even when it extends
  // past it.
  void QueryFolds(TSTree* tree, uint32_t start_byte, uint32_t end_byte,
                  std::vector<FoldRegion>& out);

private:
  // Shared parse body: `control` may be null (uninterruptible).
  TSTree* RunParse(TSParser* parser, const TextSource& source, TSTree* old_tree,
                   ParseControl* control);

  ParserPtr parser_;
  QueryPtr query_;
  QueryPtr fold_query_;
  // Borrowed from the loaded grammar module; never freed here.
  const TSLanguage* language_ = nullptr;

  // Optional secondary layers (markdown inline, HTML script/style, ...).
  struct InjectionLayer {
    ParserPtr parser;
    QueryPtr query;
    QueryPtr range_query;
    const TSLanguage* language = nullptr;
  };
  std::vector<InjectionLayer> injections_;

  // Regexes from #match? predicates, keyed by their literal pattern.
  std::unordered_map<std::string, std::regex> regex_cache_;
  // Memoized predicate results: (query, pattern index, referenced capture texts)
  // -> the match passes its predicates. Removes the per-match regex/compare cost
  // for repeated command names while scrolling.
  std::unordered_map<std::string, bool> predicate_cache_;
  // Reused per-byte color buffer for Highlight(); keeps a scrolling frame from
  // allocating a fresh vector for every block.
  std::vector<TokenType> color_scratch_;
};

}  // namespace syntax
