#include "pch.h"
/*
#include "css_parser.h"
#include "css_lexer.h"
#include "css_token.h"
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <gtest/gtest.h>
#include "css/css_ast.h"
#include "layout/FlexBoxNode.h"
#include "css/css_applier.h"
#include "yoga/Yoga.h"


class YogaLayoutTest : public ::testing::Test {
protected:
    std::unique_ptr<FlexBoxNode> root;

    void SetUp() override {
        root = std::make_unique<FlexBoxNode>();
        YGNodeStyleSetWidth(root->yogaNode(), 500);
        YGNodeStyleSetHeight(root->yogaNode(), 300);
    }
};

TEST_F(YogaLayoutTest, ApplyFlexDirection) {
    std::string css = "flex-direction: row-reverse;";
    CssApplier applier;
    applier.apply(root->yogaNode(), css);
    YGNodeCalculateLayout(root->yogaNode(), YGUndefined, YGUndefined, YGDirectionLTR);
    ASSERT_EQ(root->yogaNode()->getStyle().flexDirection(), YGFlexDirectionRowReverse);
}

TEST_F(YogaLayoutTest, ApplyJustifyContent) {
    std::string css = "justify-content: center;";
    CssApplier applier;
    applier.apply(root->yogaNode(), css);
    YGNodeCalculateLayout(root->yogaNode(), YGUndefined, YGUndefined, YGDirectionLTR);
    ASSERT_EQ(root->yogaNode()->getStyle().justifyContent(), YGJustifyCenter);
}
*/
