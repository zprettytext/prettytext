// stdafx.h : include file for standard system include files,
// or project specific include files that are used frequently, but
// are changed infrequently
//

#pragma once
//#define VLD_FORCE_ENABLE
//#include "vld.h"
#include "targetver.h"
#define WIN32_LEAN_AND_MEAN             // �� Windows ͷ�ļ����ų�����ʹ�õ�����
// Windows ͷ�ļ�
#include <windows.h>
// C ����ʱͷ�ļ�
#include <stdlib.h>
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

#include "editor/model/EditorModel.h"
#include "ElementUI/include/ElementUI.h"
//#include "editor/SyntaxParser/syntaxparser.h"
#include "editor/app/EditorAppApi.h"
#include "editor/global/InnerDefine.h"
#include "editor/global/EditorAppDb.h"
#include "mvc/EditorApp.h"
#include "utils/EditorAppUtils.h"
#include "mvc/EditorModel.h"
#include "mvc/EditorView.h"
#include "global/AppImpl.h"


