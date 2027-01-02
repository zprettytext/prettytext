#include "pch.h"
#include "css_applier.h"
#include <iostream>

namespace cssp {

std::string CSSApplier::getAttributeValue(const GumboNode *node, const std::string &key) const
{
  if (node->type != GUMBO_NODE_ELEMENT)
    return "";

  const GumboAttribute *attr = gumbo_get_attribute(&node->v.element.attributes, key.c_str());
  if (attr) {
    return attr->value;
  }
  return "";
}

// --- Specificity 计算 ---

Specificity CSSApplier::calculateSpecificity(const std::vector<Selector> &selectors) const
{
  Specificity s;
  for (const auto &sel : selectors) {
    switch (sel.type) {
    case SelectorType::ID: s.a++; break;
    case SelectorType::CLASS:
    case SelectorType::UNIVERSAL: // Universal selector has 0, but since we map to Class/ID, we use B for now
                                  // if we want it to count (typically 0).
      s.b++;
      break;
    case SelectorType::TAG: s.c++; break;
    }
  }
  return s;
}

bool CSSApplier::componentMatchesNode(const GumboNode *node, const Selector &selector) const
{
  if (node->type != GUMBO_NODE_ELEMENT)
    return false;

  const std::string tag_name = gumbo_normalized_tagname(node->v.element.tag);

  switch (selector.type) {
  case SelectorType::TAG:
    return tag_name == selector.val;

  case SelectorType::ID: {
    std::string id_value = getAttributeValue(node, "id");
    return id_value == selector.val;
  }

  case SelectorType::CLASS: {
    std::string class_attr = getAttributeValue(node, "class");
    return class_attr.find(selector.val) != std::string::npos;
  }

  case SelectorType::UNIVERSAL:
    return true;
  }
  return false;
}

bool CSSApplier::selectorMatchesNode(const GumboNode *node, const std::vector<Selector> &selectors) const
{
  for (const auto &selector_component : selectors) {
    if (!componentMatchesNode(node, selector_component)) {
      return false;
    }
  }
  return true;
}

std::vector<std::pair<const Declaration *, Specificity>> CSSApplier::findMatchingDeclarations(
  const GumboNode *node) const
{
  std::vector<std::pair<const Declaration *, Specificity>> matches;

  for (const auto &rule : stylesheet_.rules) {
      if (selectorMatchesNode(node, rule.selectors)) {
        Specificity s = calculateSpecificity(rule.selectors);
        for (const auto &decl : rule.declarations) {
          matches.push_back({&decl, s});
        }
    }
  }
  return matches;
}

ComputedStyle CSSApplier::cascadeAndCompute(
  const std::vector<std::pair<const Declaration *, Specificity>> &matched_declarations) const
{
  ComputedStyle final_style;

  auto sorted_declarations = matched_declarations;
  std::sort(sorted_declarations.begin(), sorted_declarations.end(), [](const auto &a, const auto &b) {
    return a.second < b.second;
  });

  for (const auto &pair : sorted_declarations) {
    const Declaration *decl = pair.first;
    if (!decl->values.empty()) {
      final_style[decl->property] = decl->values[0];
    }
  }

  return final_style;
}


std::map<const GumboNode *, ComputedStyle> CSSApplier::applyStyles(const GumboNode *root_node)
{
  std::map<const GumboNode *, ComputedStyle> styles_map;
  computeStylesRecursive(root_node, styles_map);
  return styles_map;
}

void CSSApplier::computeStylesRecursive(const GumboNode *node,
  std::map<const GumboNode *, ComputedStyle> &styles_map)
{
  if (!node)
    return;

  if (node->type == GUMBO_NODE_ELEMENT) {
    auto matched_decls = findMatchingDeclarations(node);

    ComputedStyle style = cascadeAndCompute(matched_decls);

    styles_map[node] = std::move(style);

    const GumboVector *children = &node->v.element.children;
    for (unsigned int i = 0; i < children->length; ++i) {
      const GumboNode *child = static_cast<const GumboNode *>(children->data[i]);
      computeStylesRecursive(child, styles_map);
    }
  }
  else if (node->type == GUMBO_NODE_DOCUMENT) {
    const GumboVector *children = &node->v.document.children;
    for (unsigned int i = 0; i < children->length; ++i) {
      const GumboNode *child = static_cast<const GumboNode *>(children->data[i]);
      computeStylesRecursive(child, styles_map);
    }
  }
}
}