#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace syntax {

class TreeSitterParser;

// Maps a normalized language key to its compiled tree-sitter parser + query.
// Parsers are created lazily: the first request for a language loads its
// grammar DLL (TreeSitterC.dll / TreeSitterCpp.dll / ...) and compiles the
// embedded queries. A language whose DLL or query is unavailable is remembered
// as unavailable so later requests do not retry the load.
class QueryRegistry {
public:
  QueryRegistry();
  ~QueryRegistry();
  QueryRegistry(const QueryRegistry&) = delete;
  QueryRegistry& operator=(const QueryRegistry&) = delete;

  // Loads the tree-sitter runtime (TreeSitterCore.dll). Grammars load lazily.
  bool Initialize();
  void Shutdown();

  // "C/C++" / "cpp" / "c++" / "cxx" -> "cpp"; "c" -> "c"; anything else empty.
  static std::string NormalizeLanguage(const std::string& language);
  static bool IsSupported(const std::string& language);

  // Returns the parser for a normalized language, creating it on first use.
  // nullptr when the language is unsupported or its grammar DLL is missing.
  TreeSitterParser* Find(const std::string& normalized_language);

  // Drops the cached parser for a language so the next Find() retries the load
  // (used after a plugin is installed).
  void Invalidate(const std::string& normalized_language);

private:
  TreeSitterParser* EnsureLanguage(const std::string& normalized_language);

  std::mutex mutex_;
  std::map<std::string, std::unique_ptr<TreeSitterParser>> languages_;
};

}  // namespace syntax
