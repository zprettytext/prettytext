#include "pch.h"
#include <yoga/Yoga.h>
#include <iostream>
#include <string>
#include <algorithm>

// 一个简单的文本测量函数，模拟测量文字宽度
// 假设每个字符宽度固定为 8 像素，高度固定为 16 像素
static YGSize FixedMeasureFunc(YGNodeConstRef node, float width, YGMeasureMode widthMode, float height,
  YGMeasureMode heightMode)
{
  // 从节点中取出文本指针
  const std::string *text = static_cast<const std::string *>(YGNodeGetContext(node));

  // 模拟字体测量
  const float charWidth  = 8.0f;
  const float charHeight = 16.0f;
  float textWidth        = text ? text->size() * charWidth : 0.0f;

  // 根据 widthMode 决定最终宽度
  float finalWidth = 0.0f;
  switch (widthMode) {
  case YGMeasureModeUndefined:
    finalWidth = textWidth; // 不限制，直接使用文本自然宽度
    break;
  case YGMeasureModeAtMost:
    finalWidth = (std::min)(width, textWidth); // 不超过父容器给定的最大宽度
    break;
  case YGMeasureModeExactly:
    finalWidth = width; // 必须等于父容器指定的宽度
    break;
  }

  // 高度类似逻辑
  float finalHeight = charHeight;

  return {finalWidth, finalHeight};
}

int test_main()
{
  // 创建配置对象
  YGConfigRef config = YGConfigNew();

  // 1. 创建根节点 (容器)
  YGNodeRef root = YGNodeNewWithConfig(config);
  YGNodeStyleSetFlexDirection(root, YGFlexDirectionRow);
  YGNodeStyleSetWidth(root, 300);  // 父容器宽度固定为 300
  YGNodeStyleSetHeight(root, 100); // 父容器高度固定为 100
  YGNodeStyleSetJustifyContent(root, YGJustifyFlexStart);

  // 2. 创建文本节点
  YGNodeRef textNode = YGNodeNewWithConfig(config);

  // 设置文本内容，并通过 context 传给 MeasureFunc
  auto text = std::string("Hello Yoga!");
  YGNodeSetContext(textNode, &text);

  // 绑定测量函数
  YGNodeSetMeasureFunc(textNode, FixedMeasureFunc);

  // 添加到父容器
  YGNodeInsertChild(root, textNode, 0);

  // 3. 计算布局
  YGNodeCalculateLayout(root, YGUndefined, YGUndefined, YGDirectionLTR);

  // 4. 输出结果
  std::cout << "Root Layout: "
            << "width=" << YGNodeLayoutGetWidth(root) << ", height=" << YGNodeLayoutGetHeight(root)
            << std::endl;

  std::cout << "Text Layout: "
            << "x=" << YGNodeLayoutGetLeft(textNode) << ", y=" << YGNodeLayoutGetTop(textNode)
            << ", width=" << YGNodeLayoutGetWidth(textNode) << ", height=" << YGNodeLayoutGetHeight(textNode)
            << std::endl;

  // 5. 释放内存
  YGNodeFreeRecursive(root);
  YGConfigFree(config);

  return 0;
}

TEST(YogaTest01, YogaTest) {

  test_main();

}