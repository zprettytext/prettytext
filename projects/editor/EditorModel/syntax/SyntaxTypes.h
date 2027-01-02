#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Public data types for the EditorModel tree-sitter syntax service.
//
// This header is intentionally free of any tree-sitter include: the editor
// integration layer only sees these types, and tree-sitter stays an
// implementation detail of SyntaxService.
namespace syntax {

// A normalized highlight category. The editor maps these onto pretty_theme
// ColorId palette tokens; see DESIGN.md section 11.
enum class TokenType : uint8_t {
  Text = 0,
  Keyword,
  Function,
  FunctionMethod,
  Constructor,
  Variable,
  VariableMember,
  VariableParameter,
  Type,
  TypeQualifier,
  Namespace,
  Number,
  String,
  StringEscape,
  Comment,
  Operator,
  Punctuation,
  Preprocessor,
  Constant,
  Attribute,
  Error,
  Unknown,
  Count,
};

inline const char* TokenTypeName(TokenType type) {
  switch (type) {
    case TokenType::Text: return "Text";
    case TokenType::Keyword: return "Keyword";
    case TokenType::Function: return "Function";
    case TokenType::FunctionMethod: return "FunctionMethod";
    case TokenType::Constructor: return "Constructor";
    case TokenType::Variable: return "Variable";
    case TokenType::VariableMember: return "VariableMember";
    case TokenType::VariableParameter: return "VariableParameter";
    case TokenType::Type: return "Type";
    case TokenType::TypeQualifier: return "TypeQualifier";
    case TokenType::Namespace: return "Namespace";
    case TokenType::Number: return "Number";
    case TokenType::String: return "String";
    case TokenType::StringEscape: return "StringEscape";
    case TokenType::Comment: return "Comment";
    case TokenType::Operator: return "Operator";
    case TokenType::Punctuation: return "Punctuation";
    case TokenType::Preprocessor: return "Preprocessor";
    case TokenType::Constant: return "Constant";
    case TokenType::Attribute: return "Attribute";
    case TokenType::Error: return "Error";
    case TokenType::Unknown: return "Unknown";
    default: return "Invalid";
  }
}

// A highlighted range in tree-sitter's native coordinates: absolute UTF-8 byte
// offsets plus 0-based line numbers. Spans produced by the service never cross
// a line boundary, so start_line == end_line for every returned span.
struct HighlightSpan {
  uint32_t start_byte = 0;  // inclusive
  uint32_t end_byte = 0;    // exclusive
  uint32_t start_line = 0;  // 0-based
  uint32_t end_line = 0;
  TokenType type = TokenType::Text;
};

// A color run in character columns, ready for the editor renderer. Produced
// lazily for a requested line range; start_char/end_char are 0-based code-point
// columns within `line`.
struct HighlightRun {
  uint32_t line = 0;
  uint32_t start_char = 0;  // inclusive
  uint32_t end_char = 0;    // exclusive
  TokenType type = TokenType::Text;
};

// A foldable line range from the language's fold query. Lines are 0-based and
// inclusive; a region is only meaningful when end_line > start_line + 1.
struct FoldRegion {
  uint32_t start_line = 0;
  uint32_t end_line = 0;
};

// A matching bracket pair in absolute UTF-8 byte offsets. `valid` is false when
// no code bracket is at the position or no match was found.
struct BracketMatch {
  bool valid = false;
  uint32_t open_byte = 0;   // inclusive
  uint32_t close_byte = 0;  // inclusive
};

// Result metadata for the last parse of a document.
struct ParseStats {
  bool has_error = false;
  uint32_t line_count = 0;
  uint64_t version = 0;
  uint64_t parse_micros = 0;
};

}  // namespace syntax
