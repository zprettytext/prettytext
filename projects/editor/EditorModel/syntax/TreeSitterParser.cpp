#include "stdafx.h"
#include "TreeSitterParser.h"

#include "tree_sitter/api.h"

#include <algorithm>
#include <chrono>
#include <string_view>

namespace syntax {
namespace {

// TSInput.read trampoline reading from a TextSource.
const char* TextSourceRead(void* payload, uint32_t byte_index, TSPoint position,
                           uint32_t* bytes_read) {
  const TextSource* source = static_cast<const TextSource*>(payload);
  return source->ReadChunk(byte_index, position.row, position.column, bytes_read);
}

TSInput MakeInput(const TextSource* source) {
  TSInput input;
  input.payload = const_cast<TextSource*>(source);
  input.read = TextSourceRead;
  input.encoding = TSInputEncodingUTF8;
  input.decode = nullptr;
  return input;
}

// State behind the tree-sitter progress callback: honours a cancel request from
// another thread and the per-parse time budget.
struct ParseProgress {
  ParseControl* control = nullptr;
  std::chrono::steady_clock::time_point start;
  bool has_budget = false;
};

bool ParseProgressCallback(TSParseState* state) {
  ParseProgress* progress = static_cast<ParseProgress*>(state->payload);
  ParseControl* control = progress->control;
  if (control->cancel.load(std::memory_order_relaxed)) return true;
  if (progress->has_budget) {
    const auto elapsed = std::chrono::steady_clock::now() - progress->start;
    if (elapsed >= std::chrono::milliseconds(control->budget_ms)) {
      control->timed_out.store(true, std::memory_order_relaxed);
      return true;
    }
  }
  return false;
}

TokenType MapCapture(const char* name, uint32_t length) {
  const std::string_view capture(name, length);
  const auto starts_with = [&capture](std::string_view prefix) {
    return capture.size() >= prefix.size() &&
           capture.substr(0, prefix.size()) == prefix;
  };

  // More specific captures must be tested before their prefixes.
  if (starts_with("keyword.directive") || starts_with("preproc")) return TokenType::Preprocessor;
  if (starts_with("keyword.storage")) return TokenType::Keyword;
  if (starts_with("keyword")) return TokenType::Keyword;

  if (starts_with("function.special")) return TokenType::Function;
  if (starts_with("function.method")) return TokenType::FunctionMethod;
  if (starts_with("function.macro")) return TokenType::Function;
  if (starts_with("function")) return TokenType::Function;
  if (starts_with("constructor")) return TokenType::Constructor;

  if (starts_with("type.qualifier")) return TokenType::TypeQualifier;
  if (starts_with("type")) return TokenType::Type;

  if (starts_with("variable.parameter")) return TokenType::VariableParameter;
  if (starts_with("variable.member")) return TokenType::VariableMember;
  if (starts_with("variable.builtin")) return TokenType::Variable;
  if (starts_with("variable")) return TokenType::Variable;
  if (starts_with("property")) return TokenType::VariableMember;

  if (starts_with("namespace")) return TokenType::Namespace;
  if (starts_with("module")) return TokenType::Namespace;

  if (starts_with("string.special.key")) return TokenType::VariableMember;  // JSON keys
  if (starts_with("string.escape") || starts_with("escape")) return TokenType::StringEscape;
  if (starts_with("string")) return TokenType::String;

  // markdown (nvim-treesitter style capture names).
  if (starts_with("text.title")) return TokenType::Keyword;
  if (starts_with("text.strong")) return TokenType::Constructor;
  if (starts_with("text.emphasis")) return TokenType::FunctionMethod;
  if (starts_with("text.literal")) return TokenType::String;
  if (starts_with("text.uri")) return TokenType::Attribute;
  if (starts_with("text.reference")) return TokenType::Variable;
  if (starts_with("text")) return TokenType::Text;
  if (starts_with("punctuation.special")) return TokenType::Constant;

  if (starts_with("number")) return TokenType::Number;
  if (starts_with("comment")) return TokenType::Comment;
  if (starts_with("operator")) return TokenType::Operator;
  if (starts_with("delimiter") || starts_with("punctuation")) return TokenType::Punctuation;
  if (starts_with("constant")) return TokenType::Constant;
  if (starts_with("attribute")) return TokenType::Attribute;

  // XML / SQL (nvim-treesitter style) captures with no earlier match.
  if (starts_with("tag")) return TokenType::Type;
  if (starts_with("boolean")) return TokenType::Constant;
  if (starts_with("label")) return TokenType::Constant;
  if (starts_with("float")) return TokenType::Number;
  if (starts_with("conditional")) return TokenType::Keyword;
  if (starts_with("storageclass")) return TokenType::Keyword;
  if (starts_with("field")) return TokenType::VariableMember;
  if (starts_with("parameter")) return TokenType::VariableParameter;

  // Any remaining / unknown capture contributes no color.
  return TokenType::Text;
}

bool CaptureText(const TSQuery* query, const TSQueryMatch& match, uint32_t capture_id,
                 const TextSource& text, std::string& out) {
  for (uint16_t i = 0; i < match.capture_count; ++i) {
    const TSQueryCapture& capture = match.captures[i];
    if (capture.index != capture_id) continue;

    const uint32_t start = ts_node_start_byte(capture.node);
    const uint32_t end = ts_node_end_byte(capture.node);
    if (start <= end && end <= text.Size()) {
      text.Copy(start, end - start, out);
      return true;
    }
    return false;
  }
  return false;
}

const std::regex* GetOrCreateRegex(const std::string& pattern,
                                   std::unordered_map<std::string, std::regex>& cache) {
  auto it = cache.find(pattern);
  if (it != cache.end()) return &it->second;

  std::regex compiled;
  try {
    compiled = std::regex(pattern, std::regex::ECMAScript | std::regex::optimize);
  } catch (const std::regex_error&) {
    return nullptr;
  }
  return &cache.emplace(pattern, std::move(compiled)).first->second;
}

// Predicate results are bounded: a document only ever produces a limited set of
// captured texts per pattern. When the cap is hit the cache is dropped wholesale,
// which simply costs one re-evaluation per entry.
constexpr size_t kMaxPredicateCacheEntries = 8192;

// Length-prefixed so capture texts that contain any character cannot make two
// different keys collide.
void AppendKeyPart(std::string& key, const std::string& value) {
  const uint32_t size = static_cast<uint32_t>(value.size());
  key.append(reinterpret_cast<const char*>(&size), sizeof(size));
  key.append(value);
}

bool IsBooleanPredicate(const std::string& predicate) {
  return predicate == "match?" || predicate == "not-match?" ||
         predicate == "any-match?" || predicate == "not-any-match?" ||
         predicate == "eq?" || predicate == "not-eq?" ||
         predicate == "any-of?" || predicate == "not-any-of?";
}

// Evaluates the predicates attached to one match. Unrecognized predicates are
// ignored rather than dropping the match.
//
// The result only depends on the pattern and the text of the captures it
// references, so it is memoized. This matters for grammars whose queries use
// large #match?/#any-of? predicates (the CMake query has ~30 of them, including a
// 100+ branch regex for builtin commands): the same command names recur on every
// line and re-running std::regex_search for each of them dominated scrolling.
bool EvaluatePredicates(const TSQuery* query, const TSQueryMatch& match,
                        const TextSource& text,
                        std::unordered_map<std::string, std::regex>& regex_cache,
                        std::unordered_map<std::string, bool>& predicate_cache) {
  uint32_t step_count = 0;
  const TSQueryPredicateStep* steps =
      ts_query_predicates_for_pattern(query, match.pattern_index, &step_count);
  if (step_count == 0 || steps == nullptr) return true;

  // Capture texts referenced by predicates, resolved once per match.
  std::vector<std::pair<uint32_t, std::string>> captures;
  const auto capture_text = [&](uint32_t capture_id) -> const std::string* {
    for (const auto& entry : captures) {
      if (entry.first == capture_id) return &entry.second;
    }
    std::string value;
    const bool valid = CaptureText(query, match, capture_id, text, value);
    captures.emplace_back(capture_id, valid ? std::move(value) : std::string());
    return valid ? &captures.back().second : nullptr;
  };

  // Pass 1: build the cache key from the query, the pattern index and the texts
  // that the boolean predicates reference. Literal arguments are constant per
  // pattern, so they are not part of the key. The query pointer is included so
  // the primary query and injection layers cannot share an entry.
  std::string key;
  {
    const std::uintptr_t query_id = reinterpret_cast<std::uintptr_t>(query);
    key.append(reinterpret_cast<const char*>(&query_id), sizeof(query_id));
    const uint32_t pattern = match.pattern_index;
    key.append(reinterpret_cast<const char*>(&pattern), sizeof(pattern));
  }
  uint32_t i = 0;
  while (i < step_count) {
    if (steps[i].type != TSQueryPredicateStepTypeString) {
      ++i;
      continue;
    }
    uint32_t name_length = 0;
    const char* name = ts_query_string_value_for_id(query, steps[i].value_id, &name_length);
    const bool is_boolean = IsBooleanPredicate(std::string(name, name_length));
    ++i;
    while (i < step_count && steps[i].type != TSQueryPredicateStepTypeDone) {
      if (is_boolean && steps[i].type == TSQueryPredicateStepTypeCapture) {
        const std::string* value = capture_text(steps[i].value_id);
        if (value != nullptr) {
          AppendKeyPart(key, *value);
        } else {
          const uint32_t missing = 0xFFFFFFFFu;
          key.append(reinterpret_cast<const char*>(&missing), sizeof(missing));
        }
      }
      ++i;
    }
    if (i < step_count) ++i;  // Skip the Done step.
  }

  if (const auto cached = predicate_cache.find(key); cached != predicate_cache.end()) {
    return cached->second;
  }

  // Pass 2: evaluate. The key is fully built by now, so a failing predicate only
  // marks the result false instead of aborting the walk.
  bool result = true;
  i = 0;
  while (i < step_count) {
    if (steps[i].type != TSQueryPredicateStepTypeString) {
      ++i;
      continue;
    }

    uint32_t name_length = 0;
    const char* name = ts_query_string_value_for_id(query, steps[i].value_id, &name_length);
    const std::string predicate(name, name_length);
    ++i;

    std::vector<std::string> args;
    bool missing_capture = false;
    while (i < step_count && steps[i].type != TSQueryPredicateStepTypeDone) {
      if (steps[i].type == TSQueryPredicateStepTypeCapture) {
        const std::string* value = capture_text(steps[i].value_id);
        if (value == nullptr) missing_capture = true;
        args.push_back(value != nullptr ? *value : std::string());
      } else {
        uint32_t value_length = 0;
        const char* value =
            ts_query_string_value_for_id(query, steps[i].value_id, &value_length);
        args.emplace_back(value, value_length);
      }
      ++i;
    }
    if (i < step_count) ++i;  // Skip the Done step.

    if (predicate == "set!" || !IsBooleanPredicate(predicate)) continue;
    if (!result) continue;
    if (missing_capture) {
      result = false;
      continue;
    }
    if (args.size() < 2) continue;

    const bool negated = predicate.rfind("not-", 0) == 0;
    const bool is_match =
        predicate == "match?" || predicate == "not-match?" ||
        predicate == "any-match?" || predicate == "not-any-match?";

    bool satisfied = false;
    if (is_match) {
      const std::regex* regex = GetOrCreateRegex(args[1], regex_cache);
      if (regex != nullptr) satisfied = std::regex_search(args[0], *regex);
    } else {
      for (size_t k = 1; k < args.size(); ++k) {
        if (args[k] == args[0]) {
          satisfied = true;
          break;
        }
      }
    }
    if (satisfied == negated) result = false;
  }

  if (predicate_cache.size() >= kMaxPredicateCacheEntries) predicate_cache.clear();
  predicate_cache.emplace(std::move(key), result);
  return result;
}

struct RawCapture {
  uint32_t start = 0;
  uint32_t end = 0;
  TokenType type = TokenType::Text;
  uint16_t pattern_index = 0;
  uint8_t layer = 0;  // 0 = primary grammar, 1 = inline grammar
};

// Emits `[start, end)` clipped to `clip` (the layer's included ranges). A single
// capture can span several disjoint ranges because `included_ranges` lets the
// parser build nodes across the gaps between them; painting the whole span would
// wipe out the primary grammar's colors for everything in between.
void EmitClippedCapture(uint32_t start, uint32_t end, TokenType type,
                        uint16_t pattern_index, uint8_t layer,
                        const std::vector<TSRange>* clip,
                        std::vector<RawCapture>& out) {
  if (clip == nullptr) {
    out.push_back(RawCapture{start, end, type, pattern_index, layer});
    return;
  }
  if (clip->empty()) return;  // a layer tree with no ranges highlights nothing
  auto it = std::lower_bound(clip->begin(), clip->end(), start,
                             [](const TSRange& range, uint32_t value) {
                               return range.end_byte <= value;
                             });
  for (; it != clip->end() && it->start_byte < end; ++it) {
    const uint32_t clipped_start = start > it->start_byte ? start : it->start_byte;
    const uint32_t clipped_end = end < it->end_byte ? end : it->end_byte;
    if (clipped_end > clipped_start) {
      out.push_back(RawCapture{clipped_start, clipped_end, type, pattern_index, layer});
    }
  }
}

// Collects the captures of `query` over [start_byte, end_byte) into `out`.
// `layer` establishes the paint precedence between the primary and inline
// grammars; `@none` is kept so it can clear an earlier color.
void CollectCaptures(const TSQuery* query, TSTree* tree, const TextSource& text,
                     uint32_t start_byte, uint32_t end_byte, uint8_t layer,
                     std::vector<RawCapture>& out,
                     std::unordered_map<std::string, std::regex>& regex_cache,
                     std::unordered_map<std::string, bool>& predicate_cache,
                     const std::vector<TSRange>* clip = nullptr) {
  TSQueryCursor* cursor = ts_query_cursor_new();
  if (cursor == nullptr) return;

  // Only matches intersecting the requested byte range are returned, so a
  // multi-line node that starts above the range is still captured.
  ts_query_cursor_set_byte_range(cursor, start_byte, end_byte);
  ts_query_cursor_exec(cursor, query, ts_tree_root_node(tree));

  TSQueryMatch match;
  while (ts_query_cursor_next_match(cursor, &match)) {
    if (!EvaluatePredicates(query, match, text, regex_cache, predicate_cache)) continue;

    for (uint16_t i = 0; i < match.capture_count; ++i) {
      const TSQueryCapture& capture = match.captures[i];

      uint32_t name_length = 0;
      const char* name = ts_query_capture_name_for_id(query, capture.index, &name_length);
      const std::string_view capture_name(name, name_length);
      const TokenType type = MapCapture(name, name_length);
      const bool is_clear = capture_name == "none";
      if (type == TokenType::Text && !is_clear) continue;

      uint32_t start = ts_node_start_byte(capture.node);
      uint32_t end = ts_node_end_byte(capture.node);
      if (start < start_byte) start = start_byte;
      if (end > end_byte) end = end_byte;
      if (end <= start) continue;
      EmitClippedCapture(start, end, type, match.pattern_index, layer, clip, out);
    }
  }
  ts_query_cursor_delete(cursor);
}

// True when `byte` is a real single-character token in the tree (and not part of
// a string/comment node, which would make it a larger named node).
bool IsRealBracket(TSNode root, uint32_t byte) {
  if (ts_node_is_null(root)) return false;
  const TSNode node = ts_node_descendant_for_byte_range(root, byte, byte + 1);
  if (ts_node_is_null(node) || ts_node_is_named(node)) return false;
  const char* type = ts_node_type(node);
  return type != nullptr && type[0] != '\0' && type[1] == '\0' &&
         ts_node_start_byte(node) == byte && ts_node_end_byte(node) == byte + 1;
}

}  // namespace

TreeSitterParser::TreeSitterParser() = default;

TreeSitterParser::~TreeSitterParser() = default;

bool TreeSitterParser::Init(const TSLanguage* language, const std::string& query_source,
                            const std::string& fold_query_source) {
  if (language == nullptr || query_source.empty()) return false;
  if (parser_ != nullptr || query_ != nullptr) return false;

  parser_.reset(ts_parser_new());
  if (parser_ == nullptr) return false;

  // ts_parser_set_language fails when the grammar's ABI is unsupported, which is
  // exactly the mismatch we want to surface instead of crashing later.
  if (!ts_parser_set_language(parser_.get(), language)) {
    parser_.reset();
    return false;
  }

  uint32_t error_offset = 0;
  TSQueryError error_type = TSQueryErrorNone;
  query_.reset(ts_query_new(language, query_source.c_str(),
                            static_cast<uint32_t>(query_source.size()), &error_offset,
                            &error_type));
  if (query_ == nullptr) {
    parser_.reset();
    return false;
  }

  // The fold query is optional: a missing or invalid one simply disables folding
  // instead of taking down highlighting.
  if (!fold_query_source.empty()) {
    uint32_t fold_error_offset = 0;
    TSQueryError fold_error_type = TSQueryErrorNone;
    fold_query_.reset(ts_query_new(language, fold_query_source.c_str(),
                                   static_cast<uint32_t>(fold_query_source.size()),
                                   &fold_error_offset, &fold_error_type));
  }

  language_ = language;
  return true;
}

TSTree* TreeSitterParser::RunParse(TSParser* parser, const TextSource& source,
                                  TSTree* old_tree, ParseControl* control) {
  TSInput input = MakeInput(&source);
  if (control == nullptr) return ts_parser_parse(parser, old_tree, input);

  ParseProgress progress;
  progress.control = control;
  progress.start = std::chrono::steady_clock::now();
  progress.has_budget = control->budget_ms > 0;

  TSParseOptions options{};
  options.payload = &progress;
  options.progress_callback = &ParseProgressCallback;

  TSTree* tree = ts_parser_parse_with_options(parser, old_tree, input, options);
  if (tree == nullptr) {
    // A cancelled parse leaves a partial parse inside the parser; drop it so the
    // next parse starts from the new input instead of resuming the aborted one.
    ts_parser_reset(parser);
  }
  return tree;
}

TSTree* TreeSitterParser::Parse(const TextSource& source) {
  return Parse(source, nullptr);
}

TSTree* TreeSitterParser::Parse(const TextSource& source, ParseControl* control) {
  if (parser_ == nullptr) return nullptr;
  return RunParse(parser_.get(), source, nullptr, control);
}

TSTree* TreeSitterParser::ParseIncremental(const TextSource& source, TSTree* old_tree,
                                           const TSInputEdit& edit) {
  return ParseIncremental(source, old_tree, edit, nullptr);
}

TSTree* TreeSitterParser::ParseIncremental(const TextSource& source, TSTree* old_tree,
                                           const TSInputEdit& edit, ParseControl* control) {
  if (parser_ == nullptr || old_tree == nullptr) {
    if (old_tree != nullptr) ts_tree_delete(old_tree);
    return Parse(source, control);
  }

  ts_tree_edit(old_tree, &edit);
  TSTree* new_tree = RunParse(parser_.get(), source, old_tree, control);
  ts_tree_delete(old_tree);
  return new_tree;
}

bool TreeSitterParser::AddInjection(const TSLanguage* language,
                                    const std::string& query_source,
                                    const std::string& range_query_source) {
  if (language == nullptr || query_source.empty() || range_query_source.empty()) return false;
  if (language_ == nullptr) return false;  // Init() must have run first

  InjectionLayer layer;
  layer.language = language;
  layer.parser.reset(ts_parser_new());
  if (layer.parser == nullptr) return false;
  if (!ts_parser_set_language(layer.parser.get(), language)) {
    return false;  // unique_ptr releases the parser
  }

  uint32_t error_offset = 0;
  TSQueryError error_type = TSQueryErrorNone;
  layer.query.reset(ts_query_new(language, query_source.c_str(),
                                 static_cast<uint32_t>(query_source.size()),
                                 &error_offset, &error_type));
  if (layer.query == nullptr) return false;

  // The range query runs on the primary tree, so it compiles against the primary
  // language, not the injected grammar.
  uint32_t range_error_offset = 0;
  TSQueryError range_error_type = TSQueryErrorNone;
  layer.range_query.reset(ts_query_new(language_, range_query_source.c_str(),
                                       static_cast<uint32_t>(range_query_source.size()),
                                       &range_error_offset, &range_error_type));
  if (layer.range_query == nullptr) return false;

  injections_.push_back(std::move(layer));
  return true;
}

void TreeSitterParser::ParseInjections(TSTree* main_tree, const TextSource& source,
                                       std::vector<TSTree*>& out,
                                       std::vector<std::vector<TSRange>>& out_ranges,
                                       ParseControl* control) {
  out.clear();
  out_ranges.clear();
  if (main_tree == nullptr) return;

  // Predicates on a range query select which injection grammar applies (e.g.
  // <script lang="tsx">). Use a local regex cache so this (worker-thread) call
  // never touches the cache that Highlight() uses on the UI thread.
  std::unordered_map<std::string, std::regex> local_regex_cache;
  std::unordered_map<std::string, bool> local_predicate_cache;

  for (InjectionLayer& layer : injections_) {
    if (layer.parser == nullptr || layer.range_query == nullptr) {
      out.push_back(nullptr);
      out_ranges.emplace_back();
      continue;
    }

    std::vector<TSRange> ranges;
    TSQueryCursor* cursor = ts_query_cursor_new();
    if (cursor == nullptr) {
      out.push_back(nullptr);
      out_ranges.emplace_back();
      continue;
    }

    ts_query_cursor_exec(cursor, layer.range_query.get(), ts_tree_root_node(main_tree));
    TSQueryMatch match;
    while (ts_query_cursor_next_match(cursor, &match)) {
      if (!EvaluatePredicates(layer.range_query.get(), match, source, local_regex_cache,
                              local_predicate_cache)) {
        continue;
      }
      for (uint16_t i = 0; i < match.capture_count; ++i) {
        // Only the `@content` capture marks injected text. A range query may also
        // carry helper captures for its predicates (e.g. `@_tag`/`@_attr`/`@lang`
        // in `<script lang="tsx">`); those must not become injection ranges or the
        // injected grammar would parse and recolor the tag/attribute bytes.
        uint32_t name_length = 0;
        const char* name = ts_query_capture_name_for_id(layer.range_query.get(),
                                                        match.captures[i].index, &name_length);
        if (name == nullptr || name_length != 7 ||
            std::string_view(name, name_length) != "content") {
          continue;
        }
        const TSNode node = match.captures[i].node;
        const uint32_t start = ts_node_start_byte(node);
        const uint32_t end = ts_node_end_byte(node);
        if (end <= start) continue;
        TSRange range;
        range.start_point = ts_node_start_point(node);
        range.end_point = ts_node_end_point(node);
        range.start_byte = start;
        range.end_byte = end;
        ranges.push_back(range);
      }
    }
    ts_query_cursor_delete(cursor);

    if (ranges.empty()) {
      out.push_back(nullptr);
      out_ranges.emplace_back();
      continue;
    }

    std::sort(ranges.begin(), ranges.end(),
              [](const TSRange& a, const TSRange& b) { return a.start_byte < b.start_byte; });

    // tree-sitter requires ordered, non-overlapping ranges; the captured nodes are
    // disjoint, but merge defensively.
    std::vector<TSRange> merged;
    for (const TSRange& range : ranges) {
      if (!merged.empty() && range.start_byte <= merged.back().end_byte) {
        if (range.end_byte > merged.back().end_byte) {
          merged.back().end_byte = range.end_byte;
          merged.back().end_point = range.end_point;
        }
      } else {
        merged.push_back(range);
      }
    }

    ts_parser_set_included_ranges(layer.parser.get(), merged.data(),
                                  static_cast<uint32_t>(merged.size()));
    TSTree* tree = RunParse(layer.parser.get(), source, nullptr, control);
    ts_parser_set_included_ranges(layer.parser.get(), nullptr, 0);
    out.push_back(tree);
    out_ranges.push_back(std::move(merged));
  }
}

BracketMatch TreeSitterParser::FindBracketMatch(TSTree* tree, const TextSource& text,
                                                uint32_t byte_offset) {
  BracketMatch match;
  const uint32_t size = text.Size();
  if (size == 0) return match;
  if (byte_offset > size) byte_offset = size;

  const auto is_bracket = [](char c) {
    return c == '(' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}';
  };
  const auto is_open = [](char c) { return c == '(' || c == '[' || c == '{'; };
  const auto close_of = [](char c) -> char {
    return c == '(' ? ')' : c == '[' ? ']' : '}';
  };

  const TSNode root = tree != nullptr ? ts_tree_root_node(tree) : TSNode{};
  const bool has_tree = tree != nullptr;
  const auto is_code = [&](uint32_t p) { return !has_tree || IsRealBracket(root, p); };

  // 1) Bracket under the caret (or immediately before it) and its match.
  uint32_t pos = size;
  if (byte_offset < size && is_bracket(text.ByteAt(byte_offset))) {
    pos = byte_offset;
  } else if (byte_offset > 0 && is_bracket(text.ByteAt(byte_offset - 1))) {
    pos = byte_offset - 1;
  }

  if (pos < size && is_code(pos)) {
    const char c = text.ByteAt(pos);
    const char open_c = is_open(c) ? c : static_cast<char>(c == ')' ? '(' : c == ']' ? '[' : '{');
    const char close_c = close_of(open_c);
    const bool forward = (c == open_c);

    constexpr uint32_t kMaxScanBytes = 1024u * 1024u;
    int depth = 0;
    if (forward) {
      uint32_t end = pos + kMaxScanBytes;
      if (end > size) end = size;
      for (uint32_t i = pos; i < end; ++i) {
        const char ch = text.ByteAt(i);
        if (ch != open_c && ch != close_c) continue;
        if (!is_code(i)) continue;
        if (ch == open_c) {
          ++depth;
        } else if (--depth == 0) {
          match.valid = true;
          match.open_byte = pos;
          match.close_byte = i;
          return match;
        }
      }
    } else {
      const uint32_t begin = pos > kMaxScanBytes ? pos - kMaxScanBytes : 0;
      for (uint32_t i = pos + 1; i-- > begin;) {
        const char ch = text.ByteAt(i);
        if (ch != open_c && ch != close_c) continue;
        if (!is_code(i)) continue;
        if (ch == close_c) {
          ++depth;
        } else if (--depth == 0) {
          match.valid = true;
          match.open_byte = i;
          match.close_byte = pos;
          return match;
        }
      }
    }
  }

  // 2) The caret is not on a bracket: highlight the innermost bracket pair that
  // encloses it (walk up the syntax tree). This matches the old token-tree
  // behaviour, where a non-bracket token was resolved to its bracketing ancestor.
  if (has_tree) {
    const uint32_t probe = byte_offset < size ? byte_offset : size - 1;
    for (TSNode node = ts_node_descendant_for_byte_range(root, probe, probe + 1);
         !ts_node_is_null(node); node = ts_node_parent(node)) {
      const uint32_t start = ts_node_start_byte(node);
      const uint32_t end = ts_node_end_byte(node);
      if (end <= start + 1) continue;
      const char first = text.ByteAt(start);
      const char last = text.ByteAt(end - 1);
      if (!is_open(first) || close_of(first) != last) continue;
      if (!IsRealBracket(root, start) || !IsRealBracket(root, end - 1)) continue;
      match.valid = true;
      match.open_byte = start;
      match.close_byte = end - 1;
      return match;
    }
  }

  return match;
}

bool TreeSitterParser::TreeHasError(TSTree* tree) const {
  if (tree == nullptr) return true;
  return ts_node_has_error(ts_tree_root_node(tree));
}

void TreeSitterParser::QueryFolds(TSTree* tree, uint32_t start_byte, uint32_t end_byte,
                                  std::vector<FoldRegion>& out) {
  out.clear();
  if (fold_query_ == nullptr || tree == nullptr || end_byte <= start_byte) return;

  TSQueryCursor* cursor = ts_query_cursor_new();
  if (cursor == nullptr) return;

  ts_query_cursor_set_byte_range(cursor, start_byte, end_byte);
  ts_query_cursor_exec(cursor, fold_query_.get(), ts_tree_root_node(tree));
  TSQueryMatch match;
  while (ts_query_cursor_next_match(cursor, &match)) {
    for (uint16_t i = 0; i < match.capture_count; ++i) {
      const TSNode node = match.captures[i].node;
      const uint32_t start = ts_node_start_point(node).row;
      const uint32_t end = ts_node_end_point(node).row;
      if (end > start + 1) out.push_back(FoldRegion{start, end});
    }
  }
  ts_query_cursor_delete(cursor);

  // Widest region first for a given start line; the editor keeps the outer fold.
  std::sort(out.begin(), out.end(), [](const FoldRegion& a, const FoldRegion& b) {
    if (a.start_line != b.start_line) return a.start_line < b.start_line;
    return a.end_line > b.end_line;
  });
}

void TreeSitterParser::Highlight(TSTree* tree, const TextSource& text,
                                 uint32_t start_byte, uint32_t end_byte,
                                 uint32_t start_line, std::vector<HighlightSpan>& out) {
  static const std::vector<TSTree*> kNoInjections;
  static const std::vector<std::vector<TSRange>> kNoRanges;
  Highlight(tree, kNoInjections, kNoRanges, text, start_byte, end_byte, start_line, out);
}

void TreeSitterParser::Highlight(TSTree* tree, const std::vector<TSTree*>& injection_trees,
                                 const std::vector<std::vector<TSRange>>& injection_ranges,
                                 const TextSource& text, uint32_t start_byte,
                                 uint32_t end_byte, uint32_t start_line,
                                 std::vector<HighlightSpan>& out) {
  out.clear();
  if (query_ == nullptr || tree == nullptr || text.Size() == 0) return;

  const uint32_t text_size = text.Size();
  if (start_byte >= text_size) return;
  if (end_byte > text_size) end_byte = text_size;
  if (end_byte <= start_byte) return;

  std::vector<RawCapture> captures;
  CollectCaptures(query_.get(), tree, text, start_byte, end_byte, /*layer=*/0, captures,
                  regex_cache_, predicate_cache_);
  const size_t layer_count = std::min(injections_.size(), injection_trees.size());
  for (size_t i = 0; i < layer_count; ++i) {
    const InjectionLayer& layer = injections_[i];
    if (layer.query == nullptr || injection_trees[i] == nullptr) continue;
    const std::vector<TSRange>* clip =
        i < injection_ranges.size() ? &injection_ranges[i] : nullptr;
    CollectCaptures(layer.query.get(), injection_trees[i], text, start_byte, end_byte,
                    static_cast<uint8_t>(i + 1), captures, regex_cache_, predicate_cache_, clip);
  }
  if (captures.empty()) return;

  // Precedence: primary layer first, then injection layers in order; within one
  // query, later patterns win (the queries are written general to specific) and
  // the narrower capture wins. Painting in that order means a plain overwrite
  // yields the most specific color per byte; `@none` paints Text and clears.
  std::stable_sort(captures.begin(), captures.end(),
                   [](const RawCapture& a, const RawCapture& b) {
                     if (a.layer != b.layer) return a.layer < b.layer;
                     if (a.pattern_index != b.pattern_index) {
                       return a.pattern_index < b.pattern_index;
                     }
                     return (a.end - a.start) > (b.end - b.start);
                   });

  const uint32_t range = end_byte - start_byte;
  std::vector<TokenType>& colors = color_scratch_;
  colors.assign(range, TokenType::Text);
  for (const RawCapture& capture : captures) {
    for (uint32_t byte = capture.start; byte < capture.end; ++byte) {
      colors[byte - start_byte] = capture.type;
    }
  }

  // Emit one span per colored run, split at line boundaries.
  uint32_t line = start_line;
  uint32_t position = start_byte;
  while (position < end_byte) {
    uint32_t line_end = position;
    while (line_end < end_byte && text.ByteAt(line_end) != '\n') ++line_end;

    uint32_t run = position;
    while (run < line_end) {
      const TokenType type = colors[run - start_byte];
      uint32_t run_end = run + 1;
      while (run_end < line_end && colors[run_end - start_byte] == type) ++run_end;
      if (type != TokenType::Text) {
        out.push_back(HighlightSpan{run, run_end, line, line, type});
      }
      run = run_end;
    }

    ++line;
    position = (line_end < end_byte) ? line_end + 1 : line_end;
  }
}

}  // namespace syntax
