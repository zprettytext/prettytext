#include "pch.h"
#include "css_lexer.h"
#include <algorithm>
#include <iostream>

namespace cssp {

std::string TokenTypeToString(TokenType type)
{
  // Helper function (implementation details omitted for brevity in the final code block)
  // ... (This function is identical to the previous version but omits HASHCOLOR)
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

std::string Token::toString() const
{
  std::stringstream ss;
  ss << "[" << TokenTypeToString(type) << ", \"" << text << "\"]";
  return ss.str();
}

// --- Lexer Implementation ---

char CSSLexer::peek() const
{
  if (current_pos_ >= input_.length()) {
    return '\0';
  }
  return input_[current_pos_];
}

char CSSLexer::next()
{
  if (current_pos_ >= input_.length()) {
    return '\0';
  }
  char c = input_[current_pos_++];
  if (c == '\n') {
    line_++;
    column_ = 1;
  }
  else {
    column_++;
  }
  return c;
}

Token CSSLexer::createToken(TokenType type, const std::string &text)
{
  return {type, text, line_, column_ - (int)text.length()};
}

void CSSLexer::skipWhitespaceAndComments()
{
  while (true) {
    size_t start_pos = current_pos_;

    // Skip whitespace
    while (std::isspace(peek())) {
      next();
    }

    // Skip comment
    if (peek() == '/' && input_.length() > current_pos_ + 1 && input_[current_pos_ + 1] == '*') {
      next(); // consume '/'
      next(); // consume '*'

      while (current_pos_ < input_.length()) {
        if (peek() == '*' && input_.length() > current_pos_ + 1 && input_[current_pos_ + 1] == '/') {
          next(); // consume '*'
          next(); // consume '/'
          break;
        }
        next();
      }
    }

    // If we didn't move the position, we're done skipping
    if (current_pos_ == start_pos) {
      break;
    }
  }
}

Token CSSLexer::scanIdentifierOrFunction()
{
  size_t start_pos = current_pos_;

  // Identifiers can start with a letter, an underscore, or a hyphen
  if (std::isalpha(peek()) || peek() == '_' || peek() == '-') {
    next();
  }
  else {
    // Should not be reached if called correctly
    return createToken(TokenType::DELIM, std::string(1, next()));
  }

  // Subsequent characters
  while (std::isalnum(peek()) || peek() == '-' || peek() == '_') {
    next();
  }

  std::string text = input_.substr(start_pos, current_pos_ - start_pos);

  // Check for function: Identifier followed immediately by '('
  if (peek() == '(') {
    next();                                        // consume '('
    return createToken(TokenType::FUNCTION, text); // Token text is just the function name
  }

  return createToken(TokenType::IDENT, text);
}

Token CSSLexer::scanNumberOrPercentage()
{
  size_t start_pos = current_pos_;

  // Handle optional leading sign
  if (peek() == '+' || peek() == '-') {
    next();
  }

  // Scan integer part
  while (std::isdigit(peek())) {
    next();
  }

  // Scan fractional part
  if (peek() == '.') {
    next();
    while (std::isdigit(peek())) {
      next();
    }
  }

  std::string number_text = input_.substr(start_pos, current_pos_ - start_pos);

  // Check for percentage sign
  if (peek() == '%') {
    next();
    std::string text = input_.substr(start_pos, current_pos_ - start_pos);
    return createToken(TokenType::PERCENTAGE, text);
  }

  return createToken(TokenType::NUMBER, number_text);
}

Token CSSLexer::scanString()
{
  char quote       = next(); // consume '"' or "'"
  size_t start_pos = current_pos_;

  while (peek() != '\0' && peek() != quote) {
    if (peek() == '\\') {
      next(); // Handle escape sequence (consume both '\' and the next char)
    }
    next();
  }

  if (peek() != quote) {
    // Error: Unclosed string (return what was read, let parser handle the error)
    std::string text = input_.substr(start_pos - 1, current_pos_ - start_pos + 1);
    return createToken(TokenType::STRING, text);
  }

  next(); // consume closing quote
  std::string text = input_.substr(start_pos - 1, current_pos_ - (start_pos - 1));
  return createToken(TokenType::STRING, text);
}

Token CSSLexer::scanNextToken()
{
  skipWhitespaceAndComments();

  char current_char = peek();

  if (current_char == '\0') {
    return createToken(TokenType::END_OF_FILE, "");
  }

  // Handle one-character tokens
  switch (current_char) {
  case '{': next(); return createToken(TokenType::LBRACE, "{");
  case '}': next(); return createToken(TokenType::RBRACE, "}");
  case '(': next(); return createToken(TokenType::LPAREN, "(");
  case ')': next(); return createToken(TokenType::RPAREN, ")");
  case ';': next(); return createToken(TokenType::SEMICOLON, ";");
  case ',': next(); return createToken(TokenType::COMMA, ",");
  case ':': next(); return createToken(TokenType::COLON, ":");
  case '.': next(); return createToken(TokenType::DOT, ".");
  case '#': {
    next(); // consume '#'
    size_t start_pos = current_pos_ - 1;

    // HASH content can be almost anything, reading until a whitespace or structural char
    while (peek() != '\0' && !std::isspace(peek()) && peek() != '{' && peek() != '}' && peek() != '('
           && peek() != ')' && peek() != ';' && peek() != ',') {
      next();
    }
    std::string text = input_.substr(start_pos, current_pos_ - start_pos);
    return createToken(TokenType::HASH, text);
  }
  case '"':
  case '\'': return scanString();
  }

  // Handle number/percentage (starts with digit, '+', '-', or a dot followed by a digit)
  // We check for numbers here, the logic inside scanNumberOrPercentage handles the rest.
  if (std::isdigit(current_char) || (current_char == '.' && std::isdigit(input_[current_pos_ + 1]))
      || (current_char == '+' || current_char == '-')
           && (std::isdigit(input_[current_pos_ + 1]) || input_[current_pos_ + 1] == '.')) {
    return scanNumberOrPercentage();
  }

  // Handle Identifiers and Functions
  if (std::isalpha(current_char) || current_char == '_' || current_char == '-') {
    return scanIdentifierOrFunction();
  }

  // Default to DELIM for any other single character
  return createToken(TokenType::DELIM, std::string(1, next()));
}

std::vector<Token> CSSLexer::tokenize()
{
  std::vector<Token> tokens;
  while (true) {
    Token t = scanNextToken();
    tokens.push_back(t);
    if (t.type == TokenType::END_OF_FILE) {
      break;
    }
  }
  return tokens;
}
} // namespace cssp