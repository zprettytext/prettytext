#pragma once 
#ifndef RC_INVOKED
#include <string>
#include <vector>
#endif
#ifdef  PRETTYTEXTRES_EXPORTS
#define PRETTYTEXTRES_API		extern "C"  __declspec(dllexport)
#define PRETTYTEXTRES_CLASS	__declspec(dllexport)
#else
#define PRETTYTEXTRES_API    extern "C"  __declspec(dllimport)
#define PRETTYTEXTRES_CLASS   __declspec(dllimport)
#endif

#define IDR_TTF_TEXTICO               1
#define IDR_TTF_DROID_SANS_MONO       2
#define IDR_TTF_ELEMENTS              3




#define IDR_JSON_CODE_PAGE                5000
#define IDR_JSON_SETTING                  5001
#define IDR_JSON_LANGUAGE_CPP             5002
#define IDR_JSON_LANGUAGE_CPP_TEMPLATE    5003
#define IDR_JSON_LANGUAGE_BASH            5004
#define IDR_JSON_LANGUAGE_CSS             5005
#define IDR_JSON_LANGUAGE_GN              5006
#define IDR_JSON_LANGUAGE_HTML            5007
#define IDR_JSON_LANGUAGE_HTML_TEMPLATE   5008
#define IDR_JSON_LANGUAGE_JAVASCRIPT      5009
#define IDR_JSON_LANGUAGE_JSON            5010
#define IDR_JSON_LANGUAGE_PHP             5011
#define IDR_JSON_LANGUAGE_PYTHON          5012
#define IDR_JSON_LANGUAGE_SQL             5013
#define IDR_JSON_LANGUAGE_XML             5014
#define IDR_JSON_LANGUAGE_HTML_PLAINTTEXT 5015
#define IDR_JS_TAURI_BRIDGE               5019
#define IDR_JSON_THEME_DARK               5020
#define IDR_JSON_WEBAPP_VERSION           5021
#define IDR_JSON_THEME_AMOYLY             5022
#define IDR_JSON_THEME_CUSTOM_DARK        5023
#define IDR_JSON_THEME_DARK_AND_SMOOTH    5024

#define IDR_SVG_LOADING_SPINNER           6000
#define IDR_PNG_NOVA_32  6001
#define IDR_PNG_NOVA_64  6002
#define IDR_PNG_NOVA_96  6003
#define IDR_PNG_NOVA_128 6004
#define IDR_PNG_NOVA_192 6005
#define IDR_PNG_NOVA_256 6006
#define IDR_PNG_NOVA_512 6007
#define IDR_PNG_NOVA_NAME_ZH              6008
#define IDR_PNG_NOVA_NAME_EN              6009


#define  IDR_ZIP_PRETTY_WEBAPP   2002
#define  PRETTY_LOC_DOMAIN    L"pretty.loc"


#define IDR_HOTKEY_SCREEN_SHOT          4002
#define IDR_HOTKEY_COLOR_PICKER         4003

PRETTYTEXTRES_CLASS bool PrettyRes_GetRes(int resId, const std::wstring resType, void*& resBuffer, int& resSize);
PRETTYTEXTRES_CLASS bool ExtractRes_ExtractRes(int resId, const std::wstring resType, const std::wstring& asvePath);
PRETTYTEXTRES_CLASS bool PrettyRes_InstallFont(int fontResId);

// ---------------------------------------------------------------------------
// Localization
// ---------------------------------------------------------------------------
#ifndef RC_INVOKED
enum PrettyResLanguage {
  PRETTYRES_LANG_EN = 0,
  PRETTYRES_LANG_ZH = 1,
};

// String ids are generated from PrettyResStringId.def (ASCII only).
// The English/Chinese texts live in LangStringList.def inside PrettyRes and are
// compiled with /utf-8, so public headers never pull in non-ASCII source.
enum PrettyResStringId {
#define PR_STR_ID(id) id,
#include "PrettyUtils/PrettyResStringId.def"
#undef PR_STR_ID
  PR_STR_COUNT
};

// Selects the active language. Call once at startup, before any UI string is read.
PRETTYTEXTRES_CLASS void PrettyRes_SetLanguage(int lang);
PRETTYTEXTRES_CLASS int  PrettyRes_GetLanguage();

// Returns a static UTF-8 string owned by PrettyRes; an out of range id returns "".
PRETTYTEXTRES_CLASS const char* PrettyRes_GetString(int stringId);
// Formats a string, replacing {0}, {1}, ... with the given arguments.
PRETTYTEXTRES_CLASS std::string PrettyRes_Format(int stringId, const std::vector<std::string>& args);

#define PR_STR(id) PrettyRes_GetString(id)
#endif // RC_INVOKED

