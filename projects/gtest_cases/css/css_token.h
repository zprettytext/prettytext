#ifndef CSSP_TOKEN_H
#define CSSP_TOKEN_H

#include <string>
namespace cssp {
enum class TokenType {
  IDENT, // Identifier: Used for property names (e.g., width), units (e.g., px, em), and keywords (e.g., solid, block, auto).
  HASH,  // '#' symbol (Hash): Typically used for ID selectors (e.g., #main) or as the start of a hash value.
  DOT,   // '.' symbol (Dot): Used for Class selectors (e.g., .header).
  COMMA, // ',' symbol (Comma): Used to separate items in a list, like selectors or function arguments.
  COLON, // ':' symbol (Colon): Separates a property name from its value (e.g., width: 100px).
  SEMICOLON,  // ';' symbol (Semicolon): Used to terminate a declaration (a property-value pair).
  LBRACE,     // '{' symbol (Left Brace): Marks the start of a rule block or declaration block.
  RBRACE,     // '}' symbol (Right Brace): Marks the end of a rule block.
  LPAREN,     // '(' symbol (Left Parenthesis): Marks the start of a function's argument list (e.g., rgb().
  RPAREN,     // ')' symbol (Right Parenthesis): Marks the end of a function's argument list.
  NUMBER,     // A numeric value without a unit (e.g., 10, 3.14).
  PERCENTAGE, // A percentage value (e.g., 50%).
  STRING,     // A quoted string literal (e.g., "Helvetica").
  FUNCTION,   // A function name, immediately followed by an opening parenthesis (e.g., calc, url, rgb).
  HASHCOLOR, // A color value that starts with '#' (e.g., #FFFFFF, #FFF), often distinguished from a generic HASH token.
  DELIM, // Delimiter: Any single character that doesn't fit into the other token types (e.g., '+', '/', '<').
  END_OF_FILE, // Marks the end of the input stream or file.
};

struct Token
{
  TokenType type = TokenType::END_OF_FILE;
  std::string text;
  size_t pos = 0;
};

} // namespace cssp

#endif // CSSP_TOKEN_H