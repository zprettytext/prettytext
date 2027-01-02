#ifndef CSS_PARSER_H
#define CSS_PARSER_H
#include "css_lexer.h"
#include <variant>
#include <map>
#include <iostream>

namespace cssp {

  struct Color
{
  unsigned char r = 0;
  unsigned char g = 0;
  unsigned char b = 0;
  unsigned char a = 255;
  bool operator==(const Color &other) const
  {
    return r == other.r && g == other.g && b == other.b && a == other.a;
  }
};

struct Length
{
  float value;
  std::string unit;
  bool operator==(const Length &other) const { return value == other.value && unit == other.unit; }
};

struct Percentage
{
  float value;
  bool operator==(const Percentage &other) const { return value == other.value; }
};

struct Function
{
  std::string name;
  // For simplicity, defining Value within the Function struct for recursive use
  using ArgValue = std::variant<std::string, float, Length, Percentage, Color, Function>;
  std::vector<std::vector<ArgValue>> args;

  bool operator==(const Function &other) const
  {
    return name == other.name && args.size() == other.args.size();
  }
};

using Value = std::variant<std::string, // For Identifiers (Keywords) and Strings
  float,                                // For Unitless Numbers
  Length, Percentage, Color, Function>;

// --- II. AST Structures (Selector Refactor) ---

// NEW: Selector Component Type
enum class SelectorType {
  TAG,       // e.g., 'div'
  ID,        // e.g., '#main'
  CLASS,     // e.g., '.box'
  UNIVERSAL, // e.g., '*'
  // Combinators (like SPACE, > , +) are explicitly NOT supported in the simplified model
};

// NEW: Single Selector Component Structure
struct Selector
{
  SelectorType type;
  std::string val; // e.g., "div", "main", "box" (without # or .)

  bool operator==(const Selector &other) const { return type == other.type && val == other.val; }
};

// A CSS property declaration: e.g., width: 100px;
struct Declaration
{
  std::string property;
  std::vector<Value> values;
  bool important = false;
};

// A CSS rule: e.g., .class, #id { ... }
struct Rule
{
  // 存储的是由逗号分隔的每个独立选择器，每个独立选择器由多个组件组成。
  // e.g., [[TAG: div, CLASS: container], [ID: main]]
  std::vector<Selector> selectors;
  std::vector<Declaration> declarations;
};

// The entire parsed stylesheet
struct StyleSheet
{
  std::vector<Rule> rules;
};

// --- III. Parser Class ---

class CSSParser
{
public:
  explicit CSSParser(const std::vector<Token> &tokens) : tokens_(tokens), current_index_(0) {}

  StyleSheet parseStyleSheet();

private:
  const std::vector<Token> tokens_;
  size_t current_index_;

  // Core utilities
  const Token &peek(size_t offset = 0) const;
  Token consume();
  Token expect(TokenType type, const std::string &message);

  // AST node parsers
  Rule parseRule();
  std::vector<Selector> parseSelectorList(); // Handles comma separation
  std::vector<Selector> parseCompoundSelector(std::vector<Selector>& components); 

  Declaration parseDeclaration();
  std::vector<Value> parseValueList();
  Value parseSingleValue();
  std::vector<std::vector<Value>> parseFunctionArgs();

  // Value helpers
  Color parseHexColor(const std::string &hash_text);
  float textToFloat(const std::string &text) const;
  bool isEndOfInput() const { return peek().type == TokenType::END_OF_FILE; }
};
}

#endif // CSS_PARSER_H