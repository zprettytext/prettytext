#include "pch.h"
#include "css_parser.h"
#include <stdexcept>
#include <cstdlib>
#include <cstdio>
#include <cctype>

namespace cssp {
  std::string TokenTypeToString(TokenType type);
float CSSParser::textToFloat(const std::string &text) const
{
  try {
    return std::stof(text);
  }
  catch (const std::exception &e) {
    // Handle conversion error robustly
    std::cerr << "Warning: Failed to convert '" << text << "' to float. " << e.what() << std::endl;
    return 0.0f;
  }
}

// Helper to convert 2 hex characters to a byte
unsigned char hexToByte(const std::string &hex)
{
  return static_cast<unsigned char>(std::stoul(hex, nullptr, 16));
}

// NEW: Parses a Hash token text into a Color structure
Color CSSParser::parseHexColor(const std::string &hash_text)
{
  Color c;
  std::string hex = hash_text.substr(1); // remove '#'

  if (hex.length() == 3) {
    // #RGB -> #RRGGBB
    c.r = hexToByte(std::string(2, hex[0]));
    c.g = hexToByte(std::string(2, hex[1]));
    c.b = hexToByte(std::string(2, hex[2]));
  }
  else if (hex.length() == 6) {
    // #RRGGBB
    c.r = hexToByte(hex.substr(0, 2));
    c.g = hexToByte(hex.substr(2, 2));
    c.b = hexToByte(hex.substr(4, 2));
  }
  else {
    // Not a standard hex color length (return black or error)
    std::cerr << "Warning: Invalid hex color format: " << hash_text << std::endl;
  }
  return c;
}

// --- Parser Core Utilities (Same as V2) ---

const Token &CSSParser::peek(size_t offset) const
{
  if (current_index_ + offset >= tokens_.size()) {
    return tokens_.back();
  }
  return tokens_[current_index_ + offset];
}

Token CSSParser::consume()
{
  if (current_index_ < tokens_.size()) {
    return tokens_[current_index_++];
  }
  return tokens_.back();
}

Token CSSParser::expect(TokenType type, const std::string &message)
{
  if (peek().type != type) {
    throw std::runtime_error("Parsing Error: Expected " + message + ", but found "
                             + TokenTypeToString(peek().type) + " at " + std::to_string(peek().line) + ":"
                             + std::to_string(peek().column));
  }
  return consume();
}

// --- AST Node Parsers (Modified) ---

StyleSheet CSSParser::parseStyleSheet()
{
  StyleSheet sheet;
  while (!isEndOfInput()) {
    if (peek().type == TokenType::IDENT || peek().type == TokenType::DOT || peek().type == TokenType::HASH) {
      sheet.rules.push_back(parseRule());
    }
    else if (isEndOfInput()) {
      break;
    }
    else {
      // Error recovery: consume the unexpected token and try again
      consume();
    }
  }
  return sheet;
}

Rule CSSParser::parseRule()
{
  Rule rule;

  // 1. Selector List
  rule.selectors = parseSelectorList();

  // 2. Declaration Block
  expect(TokenType::LBRACE, "Opening brace '{' for rule block");

  while (peek().type != TokenType::RBRACE && !isEndOfInput()) {
    if (peek().type == TokenType::IDENT) {
      rule.declarations.push_back(parseDeclaration());
    }
    else if (peek().type == TokenType::SEMICOLON) {
      // Skip redundant semicolons
      consume();
    }
    else {
      // Error recovery: consume the unexpected token
      std::cerr << "Warning: Unexpected token in declaration block: " << peek().toString() << std::endl;
      consume();
    }
  }

  expect(TokenType::RBRACE, "Closing brace '}' for rule block");
  return rule;
}

std::vector<Selector> CSSParser::parseSelectorList()
{
  std::vector<Selector> selector_lists;

  while (peek().type != TokenType::LBRACE && !isEndOfInput()) {
    selector_lists = parseCompoundSelector(selector_lists);

    // Check for comma separator for the next selector
    if (peek().type == TokenType::COMMA) {
      consume();
    }
    else if (peek().type == TokenType::LBRACE) {
      break; // End of list
    }
    else {
      // Reached an unexpected token or an implicit combinator (which we don't support).
      // Stop parsing selectors here to prevent consuming the rule body.
      throw std::runtime_error("Parsing Error: Expected ',' or '{' after selector component.");
    }
  }
  return selector_lists;
}

std::vector<Selector> CSSParser::parseCompoundSelector(std::vector<Selector> & components)
{
  if (peek().type != TokenType::LBRACE && peek().type != TokenType::COMMA && !isEndOfInput()) {
    const Token &current = peek();

    if (current.type == TokenType::IDENT) {
      // Tag name (e.g., div, p)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                        
      std::string val = consume().text;
      // Note: If '*' was an IDENT (which it usually isn't in simple lexers), this is correct.
      components.push_back({SelectorType::TAG, val});
    }
    else if (current.type == TokenType::HASH) {
      // ID selector (e.g., #main)
      // ... (HASH logic remains the same) ...
      std::string val = consume().text.substr(1);
      components.push_back({SelectorType::ID, val});
    }
    else if (current.type == TokenType::DOT) {
      // Class selector (e.g., .box)
      // ... (DOT logic remains the same) ...
      consume();
      std::string val = expect(TokenType::IDENT, "class name after '.'").text;
      components.push_back({SelectorType::CLASS, val});
    }
    // --- START OF MODIFICATION ---
    else if (current.type == TokenType::DELIM && current.text == "*") {
      // Handle the universal selector '*' which is tokenized as DELIM in V2 lexer
      consume(); // Consume '*'
      components.push_back({SelectorType::UNIVERSAL, ""});
    }
  }

  // Check if we didn't consume any tokens, which implies an empty/invalid selector.
  if (components.empty()) {
    throw std::runtime_error("Parsing Error: Expected selector component (IDENT, HASH, DOT, or '*').");
  }

  return components;
}


Declaration CSSParser::parseDeclaration()
{
  Declaration decl;

  // 1. Property Name (IDENT)
  decl.property = expect(TokenType::IDENT, "property name").text;

  // 2. Colon
  expect(TokenType::COLON, "':' after property name");

  // 3. Value List
  decl.values = parseValueList();

  // 4. Semicolon (optional for the last declaration)
  if (peek().type == TokenType::SEMICOLON) {
    consume();
  }

  return decl;
}

std::vector<Value> CSSParser::parseValueList()
{
  std::vector<Value> values;

  while (peek().type != TokenType::SEMICOLON && peek().type != TokenType::RBRACE && !isEndOfInput()) {
    // 1. Parse a single value component
    values.push_back(parseSingleValue());

    // 2. Consume comma separator if present
    if (peek().type == TokenType::COMMA) {
      consume();
    }
    else if (peek().type == TokenType::RBRACE || peek().type == TokenType::SEMICOLON) {
      break;
    }
  }
  return values;
}

// MODIFIED: Handles the new Color variant type
Value CSSParser::parseSingleValue()
{
  const Token &current = peek();

  switch (current.type) {
  case TokenType::STRING: {
    return consume().text;
  }
  case TokenType::IDENT: {
    return consume().text; // Keyword or general IDENT
  }
  case TokenType::NUMBER: {
    float num_val = textToFloat(current.text);
    consume();

    // Lookahead: Check if this number is followed by an IDENT (unit)
    if (peek().type == TokenType::IDENT) {
      std::string unit = consume().text;
      return Length{num_val, unit};
    }
    return num_val; // Unitless number
  }
  case TokenType::PERCENTAGE: {
    std::string text = consume().text;
    float val        = textToFloat(text.substr(0, text.length() - 1));
    return Percentage{val};
  }
  case TokenType::HASH: {
    // NEW: Parse HASH into a Color struct
    std::string hash_text = consume().text;
    // A simple lexer should only give us the # value; the parser determines if it's a Color.
    // We assume here that any 3 or 6 digit hash is a color.
    if (hash_text.length() == 4 || hash_text.length() == 7) {
      return parseHexColor(hash_text);
    }
    // If it's not a color (e.g., #main-id), return it as a string or a dedicated Hash struct
    // For now, we fall back to string or a dedicated Hash structure (keeping it simple).
    // We use the simpler Color type which is the requested enhancement.
    // The parser should decide if it is a color:
    return parseHexColor(hash_text);
  }
  case TokenType::FUNCTION: {
    Function func;
    func.name = consume().text;
    expect(TokenType::LPAREN, "'(' after function name");
    func.args = parseFunctionArgs();
    expect(TokenType::RPAREN, "')' to close function");
    return func;
  }
  case TokenType::DELIM: {
    return consume().text;
  }
  default:
    throw std::runtime_error(
      "Parsing Error: Unexpected token type in value: " + TokenTypeToString(current.type));
  }
}

// ... parseFunctionArgs remains the same, but note it uses the new Value type ...
std::vector<std::vector<Value>> CSSParser::parseFunctionArgs()
{
  std::vector<std::vector<Value>> arg_lists;

  while (peek().type != TokenType::RPAREN && !isEndOfInput()) {
    std::vector<Value> current_arg;

    // Loop to consume a single argument (which can contain space-separated values and DELIMs)
    while (peek().type != TokenType::COMMA && peek().type != TokenType::RPAREN && !isEndOfInput()) {
      current_arg.push_back(parseSingleValue());
    }

    if (!current_arg.empty()) {
      arg_lists.push_back(current_arg);
    }

    // Check for comma separator for the next argument
    if (peek().type == TokenType::COMMA) {
      consume();
    }
    else if (peek().type != TokenType::RPAREN) {
      break;
    }
  }
  return arg_lists;
}


} // namespace cssp