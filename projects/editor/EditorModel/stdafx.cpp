// stdafx.cpp : source file that includes just the standard includes
// EditorView.pch will be the pre-compiled header
// stdafx.obj will contain the pre-compiled type information

#include "stdafx.h"

#if 1

#pragma comment(lib,"version.lib")
#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"Netapi32.lib")
#pragma comment(lib,"comctl32.lib ")
#pragma comment(lib,"Psapi.lib")
#pragma comment(lib,"gdiplus.lib") 
#pragma comment(lib,"Msimg32.lib")
#pragma comment(lib,"Shlwapi.lib")
#pragma comment(lib,"Imm32.lib") 
#pragma comment(lib,"User32.lib")
#pragma comment(lib,"usp10.lib")

#if _MSC_VER < 1500
#pragma comment(linker,"\"/manifestdependency:type='win32'\
name='Microsoft.Windows.Common-Controls' version='6.0.0.0'\
processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")  
#endif

#endif
std::basic_ostream<char,struct std::char_traits<char> > * logging::g_swallow_stream; //fix compile error