// header.h: 标准系统包含文件的包含文件，
// 或特定于项目的包含文件
//

#pragma once

#include "targetver.h"
#define WIN32_LEAN_AND_MEAN             // 从 Windows 头文件中排除极少使用的内容
// Windows 头文件
#include <windows.h>
// C 运行时头文件
#include <cstdlib>
#include <malloc.h>
#include <memory.h>
#include <tchar.h>
#include <objbase.h>
#include <Shellapi.h>
#include <Shlwapi.h>
#include <memory>
#include <functional>
#include <map>
#include <string>
#include <list>
#include <queue>
#include <stack>
#include <set>
#include "thirdparty/chromebase.h"
#include "PrettyUtils/PrettyUtils.h"
#include <elements/elementui.hpp>
using namespace cycfi::elements;

#include "editor/app/EditorAppApi.h"
#include "PrettyTextDefine.h"

