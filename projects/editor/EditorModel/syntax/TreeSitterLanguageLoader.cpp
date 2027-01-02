#include "stdafx.h"
#include "TreeSitterLanguageLoader.h"

#include "tree_sitter/api.h"

#include "plugin/LanguagePluginManager.h"

#include <map>
#include <mutex>

namespace syntax {
namespace {

struct ModuleSpec {
  const wchar_t* file_name;
  const char* entry_point;
};

struct LanguageModule {
  HMODULE module = nullptr;
  const TSLanguage* language = nullptr;
};

using LanguageEntry = const TSLanguage* (*)();

const ModuleSpec* SpecFor(const std::string& language) {
  // One grammar per DLL; the DLLs live in the `tree-sitter-plugin` subdirectory
  // of the module directory (see SyntaxPluginRoot).
  static const ModuleSpec kC{L"TreeSitterC.dll", "tree_sitter_c"};
  static const ModuleSpec kCmake{L"TreeSitterCmake.dll", "tree_sitter_cmake"};
  static const ModuleSpec kCpp{L"TreeSitterCpp.dll", "tree_sitter_cpp"};
  static const ModuleSpec kRust{L"TreeSitterRust.dll", "tree_sitter_rust"};
  static const ModuleSpec kJson{L"TreeSitterJson.dll", "tree_sitter_json"};
  static const ModuleSpec kXml{L"TreeSitterXml.dll", "tree_sitter_xml"};
  static const ModuleSpec kYaml{L"TreeSitterYaml.dll", "tree_sitter_yaml"};
  static const ModuleSpec kJavascript{L"TreeSitterJavascript.dll", "tree_sitter_javascript"};
  static const ModuleSpec kTypescript{L"TreeSitterTypescript.dll", "tree_sitter_typescript"};
  static const ModuleSpec kTsx{L"TreeSitterTsx.dll", "tree_sitter_tsx"};
  static const ModuleSpec kVue{L"TreeSitterVue.dll", "tree_sitter_vue"};
  static const ModuleSpec kHtml{L"TreeSitterHtml.dll", "tree_sitter_html"};
  static const ModuleSpec kCss{L"TreeSitterCss.dll", "tree_sitter_css"};
  static const ModuleSpec kPython{L"TreeSitterPython.dll", "tree_sitter_python"};
  static const ModuleSpec kBash{L"TreeSitterBash.dll", "tree_sitter_bash"};
  static const ModuleSpec kSql{L"TreeSitterSql.dll", "tree_sitter_sql"};
  static const ModuleSpec kBatch{L"TreeSitterBatch.dll", "tree_sitter_batch"};
  static const ModuleSpec kPowershell{L"TreeSitterPowershell.dll", "tree_sitter_powershell"};
  static const ModuleSpec kProto{L"TreeSitterProto.dll", "tree_sitter_proto"};
  // Markdown is a two-grammar setup (block + inline) shipped in one DLL.
  static const ModuleSpec kMarkdown{L"TreeSitterMarkdown.dll", "tree_sitter_markdown"};
  static const ModuleSpec kMarkdownInline{L"TreeSitterMarkdown.dll", "tree_sitter_markdown_inline"};
  if (language == "c") return &kC;
  if (language == "cmake") return &kCmake;
  if (language == "cpp") return &kCpp;
  if (language == "rust") return &kRust;
  if (language == "json") return &kJson;
  if (language == "xml") return &kXml;
  if (language == "yaml") return &kYaml;
  if (language == "javascript") return &kJavascript;
  if (language == "typescript") return &kTypescript;
  if (language == "tsx") return &kTsx;
  if (language == "vue") return &kVue;
  if (language == "html") return &kHtml;
  if (language == "css") return &kCss;
  if (language == "python") return &kPython;
  if (language == "bash") return &kBash;
  if (language == "sql") return &kSql;
  if (language == "batch") return &kBatch;
  if (language == "powershell") return &kPowershell;
  if (language == "proto") return &kProto;
  if (language == "markdown") return &kMarkdown;
  if (language == "markdown_inline") return &kMarkdownInline;
  return nullptr;
}

// Grammar DLLs are built into this subdirectory of the module directory; the
// tree-sitter runtime core stays next to the module. Keep the name in sync with
// scripts/syntax_plugins.py (PLUGIN_DIR_NAME) and the installer layout.
constexpr wchar_t kPluginDirName[] = L"tree-sitter-plugin";

HMODULE LoadFromModuleDirectory(const wchar_t* file_name) {
  const std::wstring directory = SyntaxModuleDirectory();
  if (!directory.empty()) {
    HMODULE module = ::LoadLibraryW((directory + file_name).c_str());
    if (module != nullptr) return module;
    // Transitional: grammar DLLs live in the plugin subdirectory (the packaged
    // plugin layout); the current grammar bundles still sit next to the module.
    module =
        ::LoadLibraryW((directory + kPluginDirName + L"\\" + file_name).c_str());
    if (module != nullptr) return module;
  }
  return ::LoadLibraryW(file_name);  // Fall back to the default search order.
}

std::mutex g_mutex;
std::map<std::string, LanguageModule> g_modules;
std::map<std::wstring, LanguageModule> g_path_modules;

}  // namespace

std::wstring SyntaxModuleDirectory() {
  HMODULE self = nullptr;
  if (!::GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          reinterpret_cast<LPCWSTR>(&SyntaxModuleDirectory), &self)) {
    return {};
  }

  wchar_t path[MAX_PATH] = {};
  const DWORD length = ::GetModuleFileNameW(self, path, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) return {};

  std::wstring directory(path, length);
  const size_t slash = directory.find_last_of(L"\\/");
  if (slash == std::wstring::npos) return {};
  return directory.substr(0, slash + 1);
}

std::wstring SyntaxPluginRoot() {
  const std::wstring directory = SyntaxModuleDirectory();
  if (directory.empty()) return {};
  return directory + kPluginDirName + L"\\";
}

bool LoadCoreRuntime() {
  // Load once; repeated Initialize() cycles must not keep bumping the refcount.
  static const bool loaded = LoadFromModuleDirectory(L"TreeSitterCore.dll") != nullptr;
  return loaded;
}

const TSLanguage* LoadLanguageModule(const std::string& normalized_language) {
  std::lock_guard<std::mutex> lock(g_mutex);
  const auto it = g_modules.find(normalized_language);
  if (it != g_modules.end()) return it->second.language;

  const ModuleSpec* spec = SpecFor(normalized_language);
  HMODULE module = nullptr;
  if (spec != nullptr) {
    module = LoadFromModuleDirectory(spec->file_name);
  }

  if (module == nullptr) {
    // Not bundled: a downloaded plugin may provide this language. Its DLL and
    // entry point come from the installed plugin's manifest.
    const LanguagePluginManager& manager = LanguagePluginManager::Instance();
    const std::wstring dll_path = manager.InstalledDllPath(normalized_language);
    const std::string entry_name = manager.InstalledEntry(normalized_language);
    if (dll_path.empty() || entry_name.empty()) return nullptr;

    module = ::LoadLibraryW(dll_path.c_str());
    if (module == nullptr) return nullptr;
    const LanguageEntry entry =
        reinterpret_cast<LanguageEntry>(::GetProcAddress(module, entry_name.c_str()));
    const TSLanguage* language = entry != nullptr ? entry() : nullptr;
    if (language == nullptr) {
      ::FreeLibrary(module);
      return nullptr;
    }
    LanguageModule& stored = g_modules[normalized_language];
    stored.module = module;
    stored.language = language;
    return language;
  }

  const LanguageEntry entry =
      reinterpret_cast<LanguageEntry>(::GetProcAddress(module, spec->entry_point));
  const TSLanguage* language = entry != nullptr ? entry() : nullptr;
  if (language == nullptr) {
    ::FreeLibrary(module);
    return nullptr;
  }

  LanguageModule& stored = g_modules[normalized_language];
  stored.module = module;
  stored.language = language;
  return language;
}

const TSLanguage* LoadLanguageFromPath(const std::wstring& dll_path, const char* entry_point) {
  if (dll_path.empty() || entry_point == nullptr) return nullptr;

  std::lock_guard<std::mutex> lock(g_mutex);
  const auto cached = g_path_modules.find(dll_path);
  if (cached != g_path_modules.end()) return cached->second.language;

  HMODULE module = ::LoadLibraryW(dll_path.c_str());
  if (module == nullptr) return nullptr;

  const LanguageEntry entry =
      reinterpret_cast<LanguageEntry>(::GetProcAddress(module, entry_point));
  const TSLanguage* language = entry != nullptr ? entry() : nullptr;
  if (language == nullptr) {
    ::FreeLibrary(module);
    return nullptr;
  }

  LanguageModule& stored = g_path_modules[dll_path];
  stored.module = module;
  stored.language = language;
  return language;
}

}  // namespace syntax
