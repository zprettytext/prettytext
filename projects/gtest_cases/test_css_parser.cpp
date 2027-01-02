#include "pch.h"
#include <iostream>
#include "css/css_lexer.h"
#include "css/css_parser.h"


using namespace cssp;

//TEST(CssLexerParser, BasicRule)
//{
//  std::string css = R"(
//div#main.content, span.highlight {
//color: #f00;
//background-color: rgb(10,20,30);
//font-size: 14px;
//margin: 10px 20px;
//padding: 5px 6px 7px 8px;
//}
//)";
//  Lexer lx(css);
//  auto toks = lx.tokenize();
//  Parser p(toks);
//  Stylesheet s = p.parseStylesheet();
//  ASSERT_EQ(s.rules.size(), 1);
//  ASSERT_EQ(s.rules[0].selectors.size(), 2);
//  ASSERT_EQ(s.rules[0].declarations.size(), 5);
//}

// Helper to convert TokenType to string for clearer assertion failure messages
std::string tokenTypeToString(cssp::TokenType type)
{
  switch (type) {
  case TokenType::IDENT: return "IDENT";
  case TokenType::HASH: return "HASH";
  case TokenType::DOT: return "DOT";
  case TokenType::COMMA: return "COMMA";
  case TokenType::COLON: return "COLON";
  case TokenType::SEMICOLON: return "SEMICOLON";
  case TokenType::LBRACE: return "LBRACE";
  case TokenType::RBRACE: return "RBRACE";
  case TokenType::LPAREN: return "LPAREN";
  case TokenType::RPAREN: return "RPAREN";
  case TokenType::NUMBER: return "NUMBER";
  case TokenType::PERCENTAGE: return "PERCENTAGE";
  case TokenType::STRING: return "STRING";
  case TokenType::FUNCTION: return "FUNCTION";
  case TokenType::DELIM: return "DELIM";
  case TokenType::END_OF_FILE: return "END_OF_FILE";
  default: return "UNKNOWN";
  }
}

// Custom assertion macro for easier token checking
#define ASSERT_TOKEN_EQ(token, expected_type, expected_text)                                                 \
  ASSERT_EQ(token.type, expected_type)                                                                       \
    << "Expected type: " << tokenTypeToString(expected_type)                                                 \
    << ", Actual type: " << tokenTypeToString(token.type) << ", Text: " << token.text;                       \
  ASSERT_EQ(token.text, expected_text)                                                                       \
    << "Expected text: \"" << expected_text << "\", Actual text: \"" << token.text << "\"";

// Test suite for single-character structural tokens
TEST(CSSLexerV2Test, StructuralTokens)
{
  std::map<std::string, cssp::TokenType> tokens
    = {{".", TokenType::DOT}, {",", TokenType::COMMA}, {":", TokenType::COLON}, {";", TokenType::SEMICOLON},
      {"{", TokenType::LBRACE}, {"}", TokenType::RBRACE}, {"(", TokenType::LPAREN}, {")", TokenType::RPAREN},
      {"+", TokenType::DELIM}, {"*", TokenType::DELIM}, {"/", TokenType::DELIM}, {"[", TokenType::DELIM}};

  for (const auto &pair : tokens) {
    CSSLexer lexer(pair.first);
    auto result = lexer.tokenize();
    ASSERT_EQ(result.size(), 2);
    ASSERT_TOKEN_EQ(result[0], pair.second, pair.first);
    ASSERT_TOKEN_EQ(result[1], TokenType::END_OF_FILE, "");
  }
}

// Test suite for Identifiers and Functions
TEST(CSSLexerV2Test, IdentifiersAndFunctions)
{
  // Identifier
  CSSLexer lexer1("font-size");
  auto tokens1 = lexer1.tokenize();
  ASSERT_TOKEN_EQ(tokens1[0], TokenType::IDENT, "font-size");

  // Function
  CSSLexer lexer2("linear-gradient(");
  auto tokens2 = lexer2.tokenize();
  ASSERT_TOKEN_EQ(tokens2[0], TokenType::FUNCTION, "linear-gradient");

  // Identifier with numbers
  CSSLexer lexer3("grid-col-2");
  auto tokens3 = lexer3.tokenize();
  ASSERT_TOKEN_EQ(tokens3[0], TokenType::IDENT, "grid-col-2");
}

// Test suite for Numbers and Percentages
TEST(CSSLexerV2Test, NumbersAndPercentages)
{
  // Decimal
  CSSLexer lexer1("-3.14");
  auto tokens1 = lexer1.tokenize();
  ASSERT_TOKEN_EQ(tokens1[0], TokenType::NUMBER, "-3.14");

  // Percentage
  CSSLexer lexer2("99.9%");
  auto tokens2 = lexer2.tokenize();
  ASSERT_TOKEN_EQ(tokens2[0], TokenType::PERCENTAGE, "99.9%");

  // Signed number
  CSSLexer lexer3("+100");
  auto tokens3 = lexer3.tokenize();
  ASSERT_TOKEN_EQ(tokens3[0], TokenType::NUMBER, "+100");
}

// Test suite for HASH (generic)
TEST(CSSLexerV2Test, Hashes)
{
  // Color hash (now HASH)
  CSSLexer lexer1("#AABBCC");
  auto tokens1 = lexer1.tokenize();
  ASSERT_TOKEN_EQ(tokens1[0], TokenType::HASH, "#AABBCC");

  // ID hash (now HASH)
  CSSLexer lexer2("#some-id");
  auto tokens2 = lexer2.tokenize();
  ASSERT_TOKEN_EQ(tokens2[0], TokenType::HASH, "#some-id");

  // Hash followed by a delimiter/structural element
  CSSLexer lexer3("#main{");
  auto tokens3 = lexer3.tokenize();
  ASSERT_TOKEN_EQ(tokens3[0], TokenType::HASH, "#main");
  ASSERT_TOKEN_EQ(tokens3[1], TokenType::LBRACE, "{");
}

// Test suite for comments and whitespace
TEST(CSSLexerV2Test, WhitespaceAndComments)
{
  const std::string css = " a /* comment */\n b ";
  CSSLexer lexer(css);
  auto tokens = lexer.tokenize();

  ASSERT_EQ(tokens.size(), 3);
  ASSERT_TOKEN_EQ(tokens[0], TokenType::IDENT, "a");
  ASSERT_TOKEN_EQ(tokens[1], TokenType::IDENT, "b");
  ASSERT_TOKEN_EQ(tokens[2], TokenType::END_OF_FILE, "");
}

// Test suite for calc() expression
TEST(CSSLexerV2Test, CalcExpression)
{
  const std::string css = "calc(100% - 20px)";
  CSSLexer lexer(css);
  auto tokens = lexer.tokenize();

  ASSERT_EQ(tokens.size(), 7);
  ASSERT_TOKEN_EQ(tokens[0], TokenType::FUNCTION, "calc");
  //ASSERT_TOKEN_EQ(tokens[1], TokenType::LPAREN, "(");
  ASSERT_TOKEN_EQ(tokens[1], TokenType::PERCENTAGE, "100%");
  ASSERT_TOKEN_EQ(tokens[2], TokenType::IDENT, "-");
  ASSERT_TOKEN_EQ(tokens[3], TokenType::NUMBER, "20");
  ASSERT_TOKEN_EQ(tokens[4], TokenType::IDENT, "px"); // unit treated as IDENT
  ASSERT_TOKEN_EQ(tokens[5], TokenType::RPAREN, ")");
}

// Test suite for complex CSS snippet
TEST(CSSLexerV2Test, FullSnippet)
{
  const std::string css =
    R"(
            .box#main {
                border: 2px solid #ccc; /* comment */
                transform: translate(10px, -50%);
            }
        )";

  CSSLexer lexer(css);
  auto tokens = lexer.tokenize();

  ASSERT_EQ(tokens.size(), 22); // Including EOF

  // .box#main {
  ASSERT_TOKEN_EQ(tokens[0], TokenType::DOT, ".");
  ASSERT_TOKEN_EQ(tokens[1], TokenType::IDENT, "box");
  ASSERT_TOKEN_EQ(tokens[2], TokenType::HASH, "#main");
  ASSERT_TOKEN_EQ(tokens[3], TokenType::LBRACE, "{");

  // border: 2px solid #ccc;
  ASSERT_TOKEN_EQ(tokens[4], TokenType::IDENT, "border");
  ASSERT_TOKEN_EQ(tokens[5], TokenType::COLON, ":");
  ASSERT_TOKEN_EQ(tokens[6], TokenType::NUMBER, "2");
  ASSERT_TOKEN_EQ(tokens[7], TokenType::IDENT, "px");
  ASSERT_TOKEN_EQ(tokens[8], TokenType::IDENT, "solid");
  ASSERT_TOKEN_EQ(tokens[9], TokenType::HASH, "#ccc"); // HASH (color)
  ASSERT_TOKEN_EQ(tokens[10], TokenType::SEMICOLON, ";");

  // transform: translate(10px, -50%);
  ASSERT_TOKEN_EQ(tokens[11], TokenType::IDENT, "transform");
  ASSERT_TOKEN_EQ(tokens[12], TokenType::COLON, ":");
  ASSERT_TOKEN_EQ(tokens[13], TokenType::FUNCTION, "translate");
  ASSERT_TOKEN_EQ(tokens[14], TokenType::NUMBER, "10");
  ASSERT_TOKEN_EQ(tokens[15], TokenType::IDENT, "px");
  ASSERT_TOKEN_EQ(tokens[16], TokenType::COMMA, ",");
  ASSERT_TOKEN_EQ(tokens[17], TokenType::PERCENTAGE, "-50%"); // PERCENTAGE sign
  ASSERT_TOKEN_EQ(tokens[18], TokenType::RPAREN, ")");
  ASSERT_TOKEN_EQ(tokens[19], TokenType::SEMICOLON, ";");

  // }
  ASSERT_TOKEN_EQ(tokens[20], TokenType::RBRACE, "}");
  ASSERT_TOKEN_EQ(tokens[21], TokenType::END_OF_FILE, "");
}






bool compareValues(const Value &v1, const Value &v2)
{
  if (v1.index() != v2.index())
    return false;

  return std::visit(
    [&v2](const auto &arg1) {
      using T = std::decay_t<decltype(arg1)>;
      if constexpr (std::is_same_v<T, std::string>) {
        return arg1 == std::get<std::string>(v2);
      }
      else if constexpr (std::is_same_v<T, float>) {
        return std::abs(arg1 - std::get<float>(v2)) < 0.001f;
      }
      else if constexpr (std::is_same_v<T, Length>) {
        return arg1.unit == std::get<Length>(v2).unit
               && std::abs(arg1.value - std::get<Length>(v2).value) < 0.001f;
      }
      else if constexpr (std::is_same_v<T, Percentage>) {
        return std::abs(arg1.value - std::get<Percentage>(v2).value) < 0.001f;
      }
      else if constexpr (std::is_same_v<T, Color>) {
        return arg1 == std::get<Color>(v2);
      }
      else if constexpr (std::is_same_v<T, Function>) {
        return arg1.name == std::get<Function>(v2).name;
      }
      else {
        return false;
      }
    },
    v1);
}

#define ASSERT_DECL_VALUE_EQ(decl, index, expected_value)                                                    \
  ASSERT_LT(index, decl.values.size()) << "Declaration has too few values.";                                 \
  ASSERT_TRUE(compareValues(decl.values[index], expected_value))                                             \
    << "Value at index " << index << " mismatch.";

// --- Test Suite for V4 ---

TEST(CSSParserV4Test, SimpleSelectorList)
{
  const std::string css = "h1, .header, #main, * { font-size: 20px; }";
  CSSLexer lexer(css);
  CSSParser parser(lexer.tokenize());
  StyleSheet sheet = parser.parseStyleSheet();

  ASSERT_EQ(sheet.rules.size(), 1);
  Rule rule = sheet.rules[0];
  ASSERT_EQ(rule.selectors.size(), 4); // h1, .header, #main, *

  // Selector 1: h1 (TAG)
 
  ASSERT_EQ(rule.selectors[0].type, SelectorType::TAG);
  ASSERT_EQ(rule.selectors[0].val, "h1");

  // Selector 2: .header (CLASS)
  ASSERT_EQ(rule.selectors[1].type, SelectorType::CLASS);
  ASSERT_EQ(rule.selectors[1].val, "header");

  // Selector 3: #main (ID)
  ASSERT_EQ(rule.selectors[2].type, SelectorType::ID);
  ASSERT_EQ(rule.selectors[2].val, "main"); // Value stored WITHOUT '#'

  // Selector 4: * (UNIVERSAL)
  ASSERT_EQ(rule.selectors[3].type, SelectorType::UNIVERSAL);
  ASSERT_EQ(rule.selectors[3].val, "");
}

TEST(CSSParserV4Test, CompoundSelector)
{
  // Single compound selector: div#modal.active
  const std::string css = "div,modal,active { opacity: 1; }";
  CSSLexer lexer(css);
  CSSParser parser(lexer.tokenize());
  StyleSheet sheet = parser.parseStyleSheet();

  ASSERT_EQ(sheet.rules.size(), 1);
  Rule rule = sheet.rules[0];
  ASSERT_EQ(rule.selectors.size(), 3); 

  // Components list: [TAG: div, ID: modal, CLASS: active]
  std::vector<Selector> components = rule.selectors;
  ASSERT_EQ(components.size(), 3);

  // Component 1: div (TAG)
  ASSERT_EQ(components[0].type, SelectorType::TAG);
  ASSERT_EQ(components[0].val, "div");

  // Component 2: #modal (ID)
  ASSERT_EQ(components[1].type, SelectorType::TAG);
  ASSERT_EQ(components[1].val, "modal");

  // Component 3: .active (CLASS)
  ASSERT_EQ(components[2].type, SelectorType::TAG);
  ASSERT_EQ(components[2].val, "active");
}

TEST(CSSParserV4Test, NoDescendantSelectorSupport)
{
  // This input would cause an error or incomplete parsing due to the unsupported space delimiter.
  const std::string css = "div #main { color: red; }";
  CSSLexer lexer(css);
  CSSParser parser(lexer.tokenize());

  // Expecting a runtime error as ' ' (DELIM) is encountered after 'div'
  // and is not a ',' or '{'.
  ASSERT_THROW({ parser.parseStyleSheet(); }, std::runtime_error);
}

TEST(CSSParserV4Test, ColorParsingAndValues)
{
  const std::string css = ".btn { background: #369; margin: 10px; }";
  CSSLexer lexer(css);
  CSSParser parser(lexer.tokenize());
  StyleSheet sheet = parser.parseStyleSheet();

  Rule rule = sheet.rules[0];

  // Selector check (CLASS: btn)
  ASSERT_EQ(rule.selectors.size(), 1);
  ASSERT_EQ(rule.selectors[0].type, SelectorType::CLASS);

  // Declaration 1: background (Color)
  Declaration bg_decl = rule.declarations[0];
  // #369 -> R:51, G:102, B:153 (33, 66, 99 in hex)
  Color expected_color = {0x33, 0x66, 0x99, 255};
  ASSERT_DECL_VALUE_EQ(bg_decl, 0, Value(expected_color));

  // Declaration 2: margin (Length)
  Declaration margin_decl = rule.declarations[1];
  ASSERT_DECL_VALUE_EQ(margin_decl, 0, Value(Length{10.0f, "px"}));
}