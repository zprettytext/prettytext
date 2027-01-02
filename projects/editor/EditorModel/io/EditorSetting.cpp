#include "stdafx.h"
#include "nlohmann/json.hpp"
#include "EditorSetting.h"
#include <sstream>
#include <vector>
#define JSON_USE_IMPLICIT_CONVERSIONS 0

namespace editor_model {
using json = nlohmann::json;
void from_json(const json &j, Font &p)
{
  ZwStringA text;
  j.get_to(text);

  int pos = text.find(",");
  if (pos > 0) {
    p.name = text.substr(0,pos);
    p._size = std::stoi(text.substr(pos + 1));
  }
}

void to_json(json &j, const Font &p)
{
  j = p.name + "," + std::to_string(p._size);
}

void from_json(const json &j, Color &p)
{
  std::string strColor;
  j.get_to(strColor);
  unsigned R, G, B;

  sscanf_s(strColor.c_str(), "#%02x%02x%02x", &R, &G, &B);
  p.color = RGB(R, G, B);
}

void to_json(json &j, const Color &p)
{
  throw "to_json";
}

int ParserTraitString(const char *lpszTrait)
{
  if (!lpszTrait)
    return 0;

  int ret           = 0;
  const char *split = "|";
  char *p;
  char *buffer     = _strdup(lpszTrait);
  char *next_token = nullptr;
  p                = strtok_s(buffer, split, &next_token);

  while (p != nullptr) {
    if (strcmp(p, "NOCASEVAR_TOPREDEF") == 0) {
      ret |= ZW_LANG_ATTRI_No_CaseVarToPredef;
    } else if (strcmp(p, "NO_FileType") == 0) {
      ret |= ZW_LANG_ATTRI_NO_FileType;
    } else if (strcmp(p, "SoftTab") == 0) {
      ret |= ZW_LANG_ATTRI_SoftTab;
    }
    p = strtok_s(nullptr, split, &next_token);
  }

  free(buffer);

  return ret;
}

void from_json(const json &j, Language &p)
{
  j.at("name").get_to(p.name);
  j.at("trait").get_to(p.trait);

  if (j.contains("ext"))
    j.at("ext").get_to(p.ext);
  if (j.contains("allExt"))
    j.at("allExt").get_to(p.allExt);
  if (j.contains("setEnvironment"))
    j.at("setEnvironment").get_to(p.setEnvironment);
  if (j.contains("compileCommand"))
    j.at("compileCommand").get_to(p.compileCommand);
  if (j.contains("runCommand"))
    j.at("runCommand").get_to(p.runCommand);
  if (j.contains("formatCommand"))
    j.at("formatCommand").get_to(p.formatCommand);
  if (j.contains("syntaxFile"))
    j.at("syntaxFile").get_to(p.syntaxFile);
  if (j.contains("lineNote"))
    j.at("lineNote").get_to(p.lineNote);
  if (j.contains("blockNote"))
    j.at("blockNote").get_to(p.blockNote);
  if (j.contains("trait")) 
  {
    p.flags = ParserTraitString(std::string(j["trait"]).c_str());
  }
   
}

void to_json(json &j, const Language &p)
{
  throw "to_json";
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(NameValue, name, value)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AppCmd, items)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(NoteConfig, dbsrv, dbuser, dbpassword, softTab, tabLen)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ClipConfig, softTab, tabLen)

json g_setting ;

namespace {

Language MakeLanguage(const char* name, const char* all_ext, const char* ext) {
  Language language;
  language.name   = name;
  language.allExt = all_ext;
  language.ext    = ext;
  return language;
}

// Built-in language table: the single source of truth for extension detection
// and the language menus. Only name/allExt/ext are consumed at runtime.
const std::vector<Language>& BuiltinLanguages() {
  static const std::vector<Language> languages = {
      MakeLanguage("Text",          "*.txt",                                ".txt"),
      MakeLanguage("C/C++",         "*.c;*.cpp;*.cxx;*.h;*.cc;*.hpp;*.rc", ".cpp"),
      MakeLanguage("CMake",         "CMakeLists.txt;*.cmake",               ".cmake"),
      MakeLanguage("Rust",          "*.rs",                                 ".rs"),
      MakeLanguage("Python",        "*.py",                                 ".py"),
      MakeLanguage("XML",           "*.xml",                                ".xml"),
      MakeLanguage("YAML",          "*.yaml;*.yml",                         ".yml"),
      MakeLanguage("PHP",           "*.php",                                ".php"),
      MakeLanguage("SQL",           "*.sql",                                ".sql"),
      MakeLanguage("Protobuf",      "*.proto",                              ".proto"),
      MakeLanguage("PowerShell",    "*.ps1;*.psm1;*.psd1",                  ".ps1"),
      MakeLanguage("Batch",         "*.bat;*.cmd",                          ".bat"),
      MakeLanguage("BASH",          "*.sh",                                 ".sh"),
      MakeLanguage("HTML",          "*.htm;*.html",                         ".html"),
      MakeLanguage("JAVA",          "*.java",                               ".java"),
      MakeLanguage("JAVASCRIPT",    "*.js;*.jsx;*.mjs;*.cjs",               ".js"),
      MakeLanguage("TypeScript",    "*.ts;*.mts;*.cts",                     ".ts"),
      MakeLanguage("TSX",           "*.tsx",                                ".tsx"),
      MakeLanguage("Vue",           "*.vue",                                ".vue"),
      MakeLanguage("JSON",          "*.json",                               ".json"),
      MakeLanguage("Markdown",      "*.md;*.markdown;*.mdown;*.mkd",        ".md"),
      MakeLanguage("CSS",           "*.css",                                "*.css"),
      MakeLanguage("MAKEFILE",      "*.mk",                                 ".mk"),
      MakeLanguage("GO",            "*.go",                                 ".go"),
      MakeLanguage("CSHARP",        "*.cs",                                 ".cs"),
      MakeLanguage("GN",            "*.gn;*.gni",                           ".gn"),
      MakeLanguage("htmlplaintext", "",                                     ""),
  };
  return languages;
}

}  // namespace

void EditorSetting::LoadSettingCache()
{
    if (_jsonSettingReferCount > 0)
    {
        _jsonSettingReferCount++;
        return;
    }

    auto path = GetAppDataFolderPath() + L"\\setting\\setting_new.json";
    std::ifstream file(path);
    g_setting = std::move(json::parse(file, nullptr, false));
    _jsonSettingReferCount++;
}
void EditorSetting::ReleaseSettingCache()
{
    if (_jsonSettingReferCount > 0) {
        _jsonSettingReferCount--;
        if (_jsonSettingReferCount == 0)
        {
            g_setting = {};
        }
    }
}

bool EditorSetting::LoadSettingFromJson(const std::wstring &path)
{
  try {
    std::ifstream file(path);
    json data = std::move(json::parse(file, nullptr, false));
    if (data.is_null())
    {
        return false;
    }
    ReadSetting(&data);
    return true;
  } catch (...) {
    return false;
  }
}

void EditorSetting::ReadSetting(void *pdata)
{
    json& data = *(json*)pdata;
    _sidebarCollapsed   = data["sidebar_collapsed"];
    _bottombarCollapsed = data["bottombar_collapsed"];

    _customCmds = data["custom_cmds"];
    _languages  = BuiltinLanguages();

    // Development-only switches; no UI exposes these.
    _keepRawDump = false;
    if (data.contains("debug") && data["debug"].is_object()) {
      const json& debug = data["debug"];
      if (debug.contains("keep_raw_dump") && debug["keep_raw_dump"].is_boolean()) {
        _keepRawDump = debug["keep_raw_dump"].get<bool>();
      }
    }

    // Terminal commands moved to the top-level "cmd" key; keep reading the
    // legacy "editor.terminal" (and a plain "terminal") so existing settings
    // files still populate the Console menu and the terminal app.
    if (data.contains("cmd")) {
      _cmd = data["cmd"];
    } else if (data.contains("editor") && data["editor"].contains("terminal")) {
      _cmd = data["editor"]["terminal"];
    } else if (data.contains("terminal")) {
      _cmd = data["terminal"];
    }
    if (data.contains("theme") && data["theme"].is_string()) {
      _themeName = data["theme"].get<std::string>();
    }
    if (data.contains("language") && data["language"].is_string()) {
      _language = data["language"].get<std::string>();
    }
    // ConPTY backend chosen in the settings page. The settings webapp writes
    // "terminal.backend"; keep the old env var as an override in CmdApp.
    if (data.contains("terminal") && data["terminal"].is_object() &&
        data["terminal"].contains("backend") && data["terminal"]["backend"].is_string()) {
      _terminalBackend = data["terminal"]["backend"].get<std::string>();
    }
    if (data.contains("shortcut"))
    {
        auto &shortcut = data["shortcut"];
        if (shortcut.contains("pick_color"))
        {
            _pickColorShortcut = shortcut["pick_color"];
        }
        if (shortcut.contains("screenshot"))
        {
            _screenshotColorShortcut = shortcut["screenshot"];
        }
    }
}

void EditorSetting::LoadCodePagesFromJson()
{
  if (!_codePages.empty())
    return;

  //std::ifstream file("setting/codepage.json");

  int resSize = 0;
  void* resData = nullptr;
  if (!PrettyRes_GetRes(IDR_JSON_CODE_PAGE, _T("JSON"), resData, resSize))
    return;

  std::string jsonData((char*)resData,resSize);

  auto json = nlohmann::json::parse(jsonData, nullptr, false);
  do {
    auto &items = json["items"];
    if (items.is_array()) {

      for (size_t i = 0; i < items.size(); ++i) {

        auto &v = items[i];
        ZWASSERT(v.is_object());

        CodepageInfo codepage;
        codepage.codePage = v["codePage"].get<int>();
        codepage.name =  ZW_UTF2W(v["name"].get<std::string>());
        _codePages.push_back(codepage);
      }
    }
  } while (false);
}

void EditorSetting::UpdateSetting() 
{
   ReadSetting(&g_setting);
}

Language *EditorSetting::GetLanguage(const std::string &name)
{
  for (auto & language : _languages)
  {
    if (language.name == name)
    {
      return &language;
    }
  }
  return nullptr;
}

std::vector<NameValue> EditorSetting::GetAllLanguageFileTypes()
{
  std::vector<NameValue> ret;
  ret.reserve(_languages.size());
  for (auto &it : _languages) {
    if (it.allExt.empty())
    {
      continue;
    }

    NameValue languageFileType;
    languageFileType.name = it.name;
    languageFileType.value  = it.allExt;
    ret.push_back(languageFileType);
  }
  return ret;
}

std::string EditorSetting::DetectFileLanguageFromPath(ZwStringW &filePath)
{
  const std::wstring &path = filePath.ConstString();
  const size_t slash = path.find_last_of(L"\\/");
  const std::wstring fileName = slash == std::wstring::npos ? path : path.substr(slash + 1);

  // Exact file names (e.g. "CMakeLists.txt" or legacy "*CMakeLists.txt") must win
  // over generic wildcard entries such as "*.txt" regardless of the order in the
  // settings file, otherwise CMakeLists.txt is detected as plain Text.
  for (const auto &it : _languages) {
    if (it.allExt.empty()) continue;
    auto v = StringSplitW(ZW_UTF2W(it.allExt), L";");
    for (auto ext : v) {
      if (!ext.empty() && ext[0] == L'*') ext.erase(0, 1);
      if (ext.empty() || ext.find_first_of(L"*?") != std::wstring::npos) continue;
      if (0 == rk_fnmatch(ext.c_str(), fileName.c_str(), 0)) return it.name;
    }
  }

  for (const auto &it : _languages) {
    if (!it.allExt.empty()) {
      auto v = StringSplitW(ZW_UTF2W(it.allExt), L";");
      for (const auto &ext : v) {
        if (0 == rk_fnmatch(ext.c_str(), filePath.c_str(), 0)) {
          return it.name;
        }
      }
    }
  }
   return "";
}


bool EditorSetting::GetKey(const std::string& key, void *res)
{
    json* jres = (json*)res;
    std::vector<std::string> keys;
    SplitString(key, ".", keys);
    json current = g_setting;

    if (key.find("shortcut") != std::string::npos)
    {
        printf("GetKey: %s\n", key.c_str());
    }

    for (size_t i = 0; i < keys.size(); ++i) {
        if (!current.contains(keys[i])) {
            return false;
        }
        if (i == keys.size() - 1) {
            *jres = current[keys[i]];
            return true;
        } else {
            current = current[keys[i]];
        }
    }
    return false;
}

bool EditorSetting::SetKey(const std::string& key, const void* value)
{
    const json* jvalue = (const json*)value;
    std::vector<std::string> keys;
    SplitString(key, ".", keys);

    // Load the on-disk settings before mutating g_setting: loading after the
    // assignment would overwrite the value being written.
    if (_upSettingFileTask < 0)
    {
        LoadSettingCache();
    }

    json *current = &g_setting;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (i == keys.size() - 1) {
            (*current)[keys[i]] = *jvalue;

            _upSettingFileTask = TaskManager::Singleton().UpdateOrCreateDelayUITask(
                _upSettingFileTask, 500,
                [this] {
                    std::ofstream file(GetAppDataFolderPath() + L"\\setting\\setting_new.json");
                      file << g_setting.dump(4);
                      _upSettingFileTask = -1;
                      UpdateSetting();
                      if (_settingChangeFn) {
                          _settingChangeFn();
                      }
                      ReleaseSettingCache();
                });

            return true;
        } else {
            // Create missing parent objects on demand. The settings webapp uses
            // dotted keys (terminal.backend, editor.font, extensions.autoUpdate,
            // ...) but the shipped setting_new.json only has flat keys, so
            // refusing to create parents made every such save fail silently.
            if (!current->contains(keys[i]) || !(*current)[keys[i]].is_object()) {
                (*current)[keys[i]] = json::object();
            }
            current = &(*current)[keys[i]];
        }
    }
    return false;
}

} // namespace editor::setting
