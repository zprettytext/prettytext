// File: include/ast.h
#ifndef CSSP_AST_H
#define CSSP_AST_H

#include <string>
#include <vector>

namespace cssp {

struct Selector
{
  std::string tag;
  std::string id;
  std::vector<std::string> classes;
  std::string toString() const;
};

struct Color
{
  int r = 0, g = 0, b = 0, a = 255;
  std::string toString() const;
};

enum class ValueType { Keyword, Number, Length, Percentage, Color, String, Function };

struct CSSValue
{
  ValueType type;
  std::string keyword;
  double number = 0.0;
  std::string unit;
  Color color;
  std::string str;
  std::string funcName;
  std::vector<CSSValue> funcArgs;

  std::string toString() const;
};

struct Declaration
{
  std::string property;
  std::vector<CSSValue> values;
  std::string toString() const;
};
struct Rule
{
  std::vector<Selector> selectors;
  std::vector<Declaration> declarations;
  std::string toString() const;
};
struct Stylesheet
{
  std::vector<Rule> rules;
  std::string toString() const;
};

} // namespace cssp

#endif // CSSP_AST_H