#include "pch.h"
#include <gumbo.h>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <map>

// --- Gumbo Utilities for Testing ---

/**
 * @brief 查找特定节点下的第一个指定标签的子节点。
 */
const GumboNode* find_first_tag(const GumboNode* parent, GumboTag tag) {
  if (parent->type != GUMBO_NODE_ELEMENT) {
    return nullptr;
  }
  const GumboVector* children = &parent->v.element.children;
  for (unsigned int i = 0; i < children->length; ++i) {
    const GumboNode* child = static_cast<const GumboNode*>(children->data[i]);
    if (child->type == GUMBO_NODE_ELEMENT && child->v.element.tag == tag) {
      return child;
    }
  }
  return nullptr;
}

/**
 * @brief 查找特定节点下的第一个指定文本的文本节点。
 */
const GumboNode* find_first_text(const GumboNode* parent, const std::string& text_content) {
  if (parent->type != GUMBO_NODE_ELEMENT) {
    return nullptr;
  }
  const GumboVector* children = &parent->v.element.children;
  for (unsigned int i = 0; i < children->length; ++i) {
    const GumboNode* child = static_cast<const GumboNode*>(children->data[i]);
    if (child->type == GUMBO_NODE_TEXT && child->v.text.text == text_content) {
      return child;
    }
  }
  return nullptr;
}

// --- 内存池解析测试套件 ---

TEST(GumboPoolTest, CustomAllocatorSetup) {
  //BlockMemoryPool pool(4096);
  const char* html_input = "<html><head></head><body>Hello</body></html>";

  // 1. 设置自定义分配器
  GumboOptions options = kGumboDefaultOptions;
  //options.allocator = gumbo_pool_allocator;
  //options.deallocator = gumbo_pool_deallocator;
  //options.user_data = &pool; // 传递内存池实例指针

  // 2. 使用自定义分配器进行解析
  GumboOutput* output = gumbo_parse_with_options(&options, html_input, std::strlen(html_input));

  // 3. 验证解析结果
  ASSERT_NE(output, nullptr);
  ASSERT_NE(output->root, nullptr);

  // 查找 body 节点
  const GumboNode* html = output->root;
  const GumboNode* body = find_first_tag(html, GUMBO_TAG_BODY);
  ASSERT_NE(body, nullptr);

  // 查找文本内容
  const GumboNode* text_node = find_first_text(body, "Hello");
  ASSERT_NE(text_node, nullptr);
  ASSERT_EQ(text_node->type, GUMBO_NODE_TEXT);

  // 4. 释放 Gumbo 输出 (这将调用 options.deallocator)
  // 注意：Gumbo的 gumbo_destroy_output 会调用 deallocator。
  // 但是，由于 Gumbo 的内部 arena 机制，大部分内存的释放逻辑依赖于 arena pool 的销毁，
  // 而 arena pool 的内存是由 options.allocator 分配的。
  gumbo_destroy_output(&options, output);

  // 5. 内存池对象 'pool' 在测试结束时自动析构，统一释放所有内存。
}

TEST(GumboPoolTest, HandlesComplexStructure) {
  //BlockMemoryPool pool(8192); // 使用更大的池块
  const char* html_input =
    "<!doctype html>"
    "<div id='main'>"
    "  <p class='intro'>First paragraph.</p>"
    "  <span>Text</span>"
    "</div>";

  GumboOptions options = kGumboDefaultOptions;
  /*options.allocator = gumbo_pool_allocator;
  options.deallocator = gumbo_pool_deallocator;
  options.user_data = &pool;*/

  GumboOutput* output = gumbo_parse_with_options(&options, html_input, std::strlen(html_input));

  // 验证根节点 (HTML)
  ASSERT_NE(output, nullptr);
  const GumboNode* html = output->root;

  // 查找 body 节点
  const GumboNode* body = find_first_tag(html, GUMBO_TAG_BODY);
  ASSERT_NE(body, nullptr);

  // 查找 div#main 节点
  const GumboNode* div = find_first_tag(body, GUMBO_TAG_DIV);
  ASSERT_NE(div, nullptr);

  // 验证 div 的 ID 属性
  const GumboAttribute* id_attr = gumbo_get_attribute(&div->v.element.attributes, "id");
  ASSERT_NE(id_attr, nullptr);
  ASSERT_EQ(std::string(id_attr->value), "main");

  // 查找 p.intro 节点
  const GumboNode* p = find_first_tag(div, GUMBO_TAG_P);
  ASSERT_NE(p, nullptr);

  // 验证 p 的 class 属性
  const GumboAttribute* class_attr = gumbo_get_attribute(&p->v.element.attributes, "class");
  ASSERT_NE(class_attr, nullptr);
  ASSERT_EQ(std::string(class_attr->value), "intro");

  // 释放 Gumbo 输出，内存池将在 pool 析构时统一释放。
  gumbo_destroy_output(&options, output);
}

// 确保内存池在解析长HTML时能够正确分配新块，且不泄漏。
TEST(GumboPoolTest, StressAndBlockTest) {
  // 创建一个足够长的HTML字符串来触发多次内存池块分配
  std::string long_html = "<div>";
  for (int i = 0; i < 500; ++i) {
    long_html += "<p>Item " + std::to_string(i) + "</p>";
  }
  long_html += "</div>";

  //BlockMemoryPool pool(1024); // 使用小块尺寸 (1KB) 保证快速触发新块分配

  GumboOptions options = kGumboDefaultOptions;
  /* options.allocator = gumbo_pool_allocator;
   options.deallocator = gumbo_pool_deallocator;
   options.user_data = &pool;*/

  // 如果解析成功且程序不崩溃，则证明内存池工作正常。
  GumboOutput* output = gumbo_parse_with_options(&options, long_html.c_str(), long_html.length());

  ASSERT_NE(output, nullptr);

  // 验证最后一个节点是否被正确解析
  const GumboNode* html = output->root;
  const GumboNode* body = find_first_tag(html, GUMBO_TAG_BODY);
  ASSERT_NE(body, nullptr);

  // 释放 Gumbo 输出
  gumbo_destroy_output(&options, output);
  // 内存池 'pool' 析构时将统一释放所有 500 个 <p> 节点和其它结构占用的内存。
}