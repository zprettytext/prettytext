#include "pch.h"
#include <windows.h>



void GlobalInit()
{
  CoInitializeEx(NULL, COINIT_MULTITHREADED| COINIT_DISABLE_OLE1DDE);
}

void GlobalCleanup()
{
  CoUninitialize();
}

int main(int argc, char **argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  ::testing::GTEST_FLAG(catch_exceptions) = false;

  GlobalInit(); // 在测试运行前执行初始化
  int ret = RUN_ALL_TESTS();
  GlobalCleanup(); // 测试运行结束后清理资源

  return ret;
}


TEST(DISABLED_TestCaseName, TestName) {
  EXPECT_EQ(1, 1);
  EXPECT_TRUE(true);
}