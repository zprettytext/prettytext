#include "pch.h"

#include "css/css_applier.h"
#include "css/css_lexer.h"
#include "css/css_parser.h"

using namespace cssp;

StyleSheet parse_css(const std::string &css)
{
  CSSLexer lexer(css);
  CSSParser parser(lexer.tokenize());
  return parser.parseStyleSheet();
}

// 辅助函数：解析 HTML 并返回根节点 (需要 Gumbo)
GumboNode *parse_html(const std::string &html)
{
  GumboOptions options = kGumboDefaultOptions;

  GumboOutput *output = gumbo_parse_with_options(&options, html.c_str(), html.length());
  return output ? output->root : nullptr;
}

// 辅助函数：查找特定标签节点 (简化查找)
const GumboNode *find_tag(const GumboNode *root, GumboTag tag)
{
  if (!root)
    return nullptr;
  if (root->type == GUMBO_NODE_ELEMENT && root->v.element.tag == tag)
    return root;

  if (root->type == GUMBO_NODE_ELEMENT || root->type == GUMBO_NODE_DOCUMENT) {
    const GumboVector *children
      = (root->type == GUMBO_NODE_ELEMENT) ? &root->v.element.children : &root->v.document.children;
    for (unsigned int i = 0; i < children->length; ++i) {
      const GumboNode *found = find_tag(static_cast<const GumboNode *>(children->data[i]), tag);
      if (found)
        return found;
    }
  }
  return nullptr;
}

// 辅助函数：从 ComputedStyle 中提取 Value (假设 Value 存储为 string)
#define GET_STYLE_VALUE_AS_STRING(styles_map, node, prop)                                                    \
  (styles_map.count(node) && styles_map[node].count(prop)                                                    \
    && std::holds_alternative<std::string>(styles_map[node][prop]))                                          \
    ? std::get<std::string>(styles_map[node][prop])                                                          \
    : ""

// --- Gtest Fixture (处理 Gumbo 内存释放) ---

struct GUMBO_PARSE_TEST_FIXTURE : public ::testing::Test
{
  GumboOutput *output  = nullptr;
  GumboOptions options = kGumboDefaultOptions;

  void SetUp() override
  {
   
  }

  void TearDown() override
  {
    if (output) {
      gumbo_destroy_output(&options, output);
    }
    // pool 在 Fixture 析构时自动清理所有内存
  }

  GumboNode *parse(const std::string &html)
  {
    output = gumbo_parse_with_options(&options, html.c_str(), html.length());
    return output ? output->root : nullptr;
  }
};

TEST_F(GUMBO_PARSE_TEST_FIXTURE, SpecificityAndCascade)
{
  // CSS 优先级：ID (A) > Class (B) > Tag (C)
  const std::string css = R"(
        div { color: red;background: yellow; }                  /* Spec: (0, 0, 1) */
        .box { color: blue; }                /* Spec: (0, 1, 0) */
        #main { color: green; }              /* Spec: (1, 0, 0) */
        #aux { background: yellow; }         /* Spec: (1, 0, 0) */
    )";

  const std::string html = R"(
        <div id="main" class="box">Content</div>
    )";

  StyleSheet sheet = parse_css(css);
  GumboNode *root  = parse(html);

  CSSApplier applier(sheet);
  auto styles = applier.applyStyles(root);

  // 查找目标节点: <div id="main" class="box">
  const GumboNode *target_div = find_tag(root, GUMBO_TAG_DIV);
  ASSERT_NE(target_div, nullptr);

  // 验证 Color 属性：
  // 匹配项及优先级：
  // 1. div           -> (0, 0, 1) : red
  // 2. .box          -> (0, 1, 0) : blue
  // 3. #main         -> (1, 0, 0) : green  <-- 优先级最高
  // 4. div.box       -> (0, 1, 1) : purple
  // 5. div#main      -> (1, 0, 1) : black  <-- 优先级更高
  // 最终 color 应该由 #main (1, 0, 0) vs div#main (1, 0, 1) 决定。
  // 在 A 相等时，B 相等时，C 越大的优先级越高。

  // 验证 Color 属性 (最高优先级应为 div#main 的声明)
  ASSERT_EQ(GET_STYLE_VALUE_AS_STRING(styles, target_div, "color"), "green");

  // 验证 Background 属性：
  // 匹配项：
  // 1. #aux          -> (1, 0, 0) : yellow (不匹配属性)
  // 2. div#main      -> (1, 0, 1) : black
  // 最终 background 应该为 black。
  ASSERT_EQ(GET_STYLE_VALUE_AS_STRING(styles, target_div, "background"), "yellow");
}

TEST_F(GUMBO_PARSE_TEST_FIXTURE, CompoundSelectorMatching)
{
  //const std::string css = R"(
  //      #fail.test { opacity: 0; }           /* 不匹配，缺少div */
  //      div.test { opacity: 0.5; }           /* 匹配 */
  //      div#test.fail { opacity: 1; }        /* 不匹配，ID不符 */
  //  )";

  //const std::string html = R"(
  //      <div id="pass" class="test">Content</div>
  //  )";

  //StyleSheet sheet = parse_css(css);
  //GumboNode *root  = parse(html);

  //CSSApplier applier(sheet);
  //auto styles = applier.applyStyles(root);

  //const GumboNode *target_div = find_tag(root, GUMBO_TAG_DIV);
  //ASSERT_NE(target_div, nullptr);

  //// 唯一匹配的选择器是 div.test (0, 1, 1)，值为 0.5
  //// 0.5 是一个 float 类型，需要特殊处理

  //ASSERT_TRUE(styles.count(target_div));
  //ASSERT_TRUE(styles[target_div].count("opacity"));

  //const Value &opacity_val = styles[target_div]["opacity"];
  //ASSERT_TRUE(std::holds_alternative<float>(opacity_val));
  //ASSERT_NEAR(std::get<float>(opacity_val), 0.5f, 0.001f);
}