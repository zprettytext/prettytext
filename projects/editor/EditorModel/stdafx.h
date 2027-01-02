// stdafx.h : include file for standard system include files,
// or project specific include files that are used frequently, but
// are changed infrequently
//

#pragma once
//#define VLD_FORCE_ENABLE
//#include "./vld/vld.h"
#include "targetver.h"

#define WIN32_LEAN_AND_MEAN             // Exclude rarely-used stuff from Windows headers
// Windows Header Files:
#include <windows.h>
#include <objbase.h>
#include <tchar.h>
#include <memory>
#include <functional>
#include <map>
#include <stack>
#include <string>
#include <any>

#include "thirdparty/chromebase.h"
#include "PrettyUtils\PrettyUtils.h"
#include <elements/elementui.hpp>
using namespace cycfi::elements;


#include "editor/model/EditorModel.h"
#include "utils/EditorModelUtils.h"
