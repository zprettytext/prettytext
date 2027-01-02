#ifndef CSS_LEXER_V2_H
#define CSS_LEXER_V2_H

#include <string>
#include <vector>
#include <sstream>
#include <cctype>

namespace cssp {
enum class TokenType {
  IDENT,       // Identifier (e.g., width, block, em)
  HASH,        // '#' symbol (e.g., #main, #FFF). Lexer does not distinguish colors.
  DOT,         // '.' symbol for Class selectors
  COMMA,       // ',' symbol
  COLON,       // ':' symbol
  SEMICOLON,   // ';' symbol
  LBRACE,      // '{' symbol
  RBRACE,      // '}' symbol
  LPAREN,      // '(' symbol
  RPAREN,      // ')' symbol
  NUMBER,      // A numeric value without unit
  PERCENTAGE,  // A percentage value (e.g., 50%)
  STRING,      // A quoted string literal
  FUNCTION,    // A function name followed by '(' (e.g., rgb)
  DELIM,       // Delimiter: Any other single special character (e.g., +, -, /, *)
  END_OF_FILE, // End of input
};

// 2. Token Structure
struct Token
{
  TokenType type;
  std::string text;
  int line;
  int column;

  // Helper for printing/testing
  std::string toString() const;
};

// 3. CSS Lexer Class
class CSSLexer
{
public:
  explicit CSSLexer(const std::string &input) : input_(input), current_pos_(0), line_(1), column_(1) {}

  // Main tokenization method
  std::vector<Token> tokenize();

private:
  const std::string input_;
  size_t current_pos_;
  int line_;
  int column_;

  // Core internal methods
  char peek() const;
  char next();
  void skipWhitespaceAndComments();
  Token createToken(TokenType type, const std::string &text);

  // Token-specific helper methods
  Token scanNextToken();
  Token scanIdentifierOrFunction();
  Token scanNumberOrPercentage();
  Token scanString();
};
}

#endif // CSS_LEXER_V2_H