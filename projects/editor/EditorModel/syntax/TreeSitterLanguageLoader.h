#pragma once

#include <string>

struct TSLanguage;

namespace syntax {

// Directory of EditorModel.dll, with a trailing backslash. Empty on failure.
std::wstring SyntaxModuleDirectory();

// Directory that holds grammar plugins (downloaded and bundled):
// `SyntaxModuleDirectory() + L"tree-sitter-plugin\\"`. Keep the name in sync
// with scripts/syntax_plugins.py (PLUGIN_DIR_NAME) and the installer layout.
std::wstring SyntaxPluginRoot();

// Loads the tree-sitter runtime DLL (TreeSitterCore.dll) eagerly. Returns false
// when it is missing, so a broken deployment fails through SyntaxService instead
// of a delay-load exception on the first tree-sitter call.
bool LoadCoreRuntime();

// Loads the grammar DLL for a normalized language name ("c" / "cpp" / "rust" /
// "json" / "xml" / "yaml" / "javascript" / "typescript" / "html" / "css" /
// "python" / "bash" / "sql" / "powershell" / "batch" / "proto" / "cmake").
// Each language has its own module
// (one DLL per grammar) loaded from the `tree-sitter-plugin` subdirectory of the
// module directory, or from an installed plugin. Modules are kept resident for
// the process lifetime, so the returned TSLanguage and every tree/query built
// from it stay valid. Returns nullptr when the DLL or its entry point is
// unavailable.
const TSLanguage* LoadLanguageModule(const std::string& normalized_language);

// Loads a grammar DLL from an absolute path and resolves its entry point. Used
// for downloaded plugins whose module is not part of the bundled set. Modules
// stay resident for the process lifetime.
const TSLanguage* LoadLanguageFromPath(const std::wstring& dll_path, const char* entry_point);

}  // namespace syntax
