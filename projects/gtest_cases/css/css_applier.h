#ifndef CSS_APPLIER_H
#define CSS_APPLIER_H

#include "css_parser.h"
#include <gumbo.h>
#include <map>
#include <string>
#include <algorithm>
#include <cmath>

namespace cssp {
/**
 * @brief CSS优先级结构：(ID, Class/Attr, Tag/Element)
 * A: ID数量, B: Class/Attr数量, C: Tag/Element数量
 */
struct Specificity {
  int a = 0; // IDs
  int b = 0; // Classes, Attributes, Pseudo-classes
  int c = 0; // Tags, Pseudo-elements

  // 优先级比较操作符：用于确定哪个选择器胜出
  bool operator<(const Specificity& other) const {
    if (a != other.a) return a < other.a;
    if (b != other.b) return b < other.b;
    return c < other.c;
  }

  bool operator==(const Specificity& other) const {
    return a == other.a && b == other.b && c == other.c;
  }
};

/**
 * @brief 计算后的最终样式结构（节点的最终CSS属性集合）
 * 键是属性名 (e.g., "color"), 值是最终解析的 Value
 */
using ComputedStyle = std::map<std::string, Value>;


// --- II. CSS Applier 类 ---

class CSSApplier {
public:
  /**
   * @brief 构造函数，传入整个CSS样式表 (AST)。
   */
  explicit CSSApplier(const StyleSheet& sheet) : stylesheet_(sheet) {}

  /**
   * @brief 从根节点开始计算整个DOM树的样式。
   * @param root_node Gumbo DOM树的根节点。
   * @return 存储所有节点计算后样式的映射表。
   */
  std::map<const GumboNode*, ComputedStyle> applyStyles(const GumboNode* root_node);

private:
  const StyleSheet& stylesheet_;

  /**
   * @brief 递归遍历DOM树并计算节点的样式。
   */
  void computeStylesRecursive(
    const GumboNode* node,
    std::map<const GumboNode*, ComputedStyle>& styles_map
  );

  /**
   * @brief 查找匹配给定节点的所有CSS声明。
   * @return 包含 (Declaration, Specificity) 对的列表。
   */
  std::vector<std::pair<const Declaration*, Specificity>> findMatchingDeclarations(
    const GumboNode* node
  ) const;

  /**
   * @brief 计算给定选择器组件列表的优先级。
   */
  Specificity calculateSpecificity(const std::vector<Selector>& selectors) const;

  /**
   * @brief 检查一个复合选择器是否匹配给定的Gumbo节点。
   */
  bool selectorMatchesNode(const GumboNode* node, const std::vector<Selector>& selectors) const;

  /**
   * @brief 检查一个选择器组件（TAG, ID, CLASS）是否匹配节点。
   */
  bool componentMatchesNode(const GumboNode* node, const Selector& selector) const;

  /**
   * @brief 将所有匹配的声明根据级联和优先级合并为一个最终样式集。
   */
  ComputedStyle cascadeAndCompute(
    const std::vector<std::pair<const Declaration*, Specificity>>& matched_declarations
  ) const;

  /**
   * @brief Gumbo辅助函数：获取节点的ID或Class属性值。
   */
  std::string getAttributeValue(const GumboNode* node, const std::string& key) const;
};
}

#endif // CSS_APPLIER_H