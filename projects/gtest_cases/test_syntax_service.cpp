#include "pch.h"

#include "editor/EditorModel/syntax/QueryRegistry.h"
#include "editor/EditorModel/syntax/SyntaxHighlightData.h"
#include "editor/EditorModel/syntax/SyntaxService.h"
#include "editor/EditorModel/syntax/TextEditDiff.h"
#include "editor/EditorModel/syntax/plugin/LanguagePluginManager.h"
#include "editor/EditorModel/syntax/plugin/PluginVersion.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using syntax::HighlightRun;
using syntax::TokenType;

// ASCII test samples: character columns equal byte columns.
int LineStartByte(const std::string& text, uint32_t line) {
  uint32_t current = 0;
  uint32_t start = 0;
  for (uint32_t i = 0; i < text.size(); ++i) {
    if (current == line) return static_cast<int>(start);
    if (text[i] == '\n') {
      ++current;
      start = i + 1;
    }
  }
  return static_cast<int>(start);
}

bool HasRunFor(const std::string& text, const std::vector<HighlightRun>& runs,
               const std::string& token, TokenType type) {
  for (const HighlightRun& run : runs) {
    if (run.type != type) continue;
    if (run.end_char <= run.start_char) continue;
    const int line_start = LineStartByte(text, run.line);
    if (text.compare(line_start + run.start_char, run.end_char - run.start_char, token) == 0) {
      return true;
    }
  }
  return false;
}

std::vector<HighlightRun> AllRuns(const std::string& doc_id) {
  const syntax::ParseStats stats = syntax::SyntaxService::Instance().GetStats(doc_id);
  if (stats.line_count == 0) return {};
  return syntax::SyntaxService::Instance().GetHighlightRuns(doc_id, 0, stats.line_count - 1);
}

const char* const kCppSample =
    "// comment\n"
    "#include <string>\n"
    "class Widget {\n"
    " public:\n"
    "  int Add(int a, int b) { return a + b; }\n"
    "};\n"
    "int main() {\n"
    "  const char* s = \"hello\";\n"
    "  return 42;\n"
    "}\n";

const char* const kCSample =
    "/* block comment */\n"
    "#include <stdio.h>\n"
    "struct Point { int x; int y; };\n"
    "int main(void) {\n"
    "  struct Point p;\n"
    "  p.x = 7;\n"
    "  return 0;\n"
    "}\n";

// A plugin id ("go") absent from the compiled-in language table. The manifest
// alone must be enough for the client to resolve and download it.
const char* const kPluginManifest = R"json({
  "schema": 1,
  "abi": 15,
  "base_url": "https://example.invalid/tree-sitter/v15/",
  "plugins": {
    "go": {
      "version": "1.0.0-1",
      "file": "go-1.0.0-1.zip",
      "entry": "tree_sitter_go",
      "dll": "tree_sitter_go.dll",
      "languages": ["go", "golang"],
      "requires": [],
      "highlights": ["queries/highlights.scm"]
    }
  }
})json";

}  // namespace

TEST(SyntaxService, InitializeAndLanguageSupport) {
  ASSERT_TRUE(syntax::SyntaxService::Instance().Initialize());
  EXPECT_TRUE(syntax::SyntaxService::Instance().IsInitialized());

  EXPECT_EQ("cpp", syntax::SyntaxService::NormalizeLanguage("C/C++"));
  EXPECT_EQ("cpp", syntax::SyntaxService::NormalizeLanguage("c++"));
  EXPECT_EQ("c", syntax::SyntaxService::NormalizeLanguage("C"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("C/C++"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("c"));
  EXPECT_EQ("rust", syntax::SyntaxService::NormalizeLanguage("Rust"));
  EXPECT_EQ("rust", syntax::SyntaxService::NormalizeLanguage("rs"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("rust"));
  EXPECT_EQ("cmake", syntax::SyntaxService::NormalizeLanguage("CMake"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("cmake"));
  EXPECT_EQ("xml", syntax::SyntaxService::NormalizeLanguage("XML"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("xml"));
  EXPECT_EQ("yaml", syntax::SyntaxService::NormalizeLanguage("YAML"));
  EXPECT_EQ("yaml", syntax::SyntaxService::NormalizeLanguage("yml"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("yaml"));
  EXPECT_EQ("javascript", syntax::SyntaxService::NormalizeLanguage("JAVASCRIPT"));
  EXPECT_EQ("javascript", syntax::SyntaxService::NormalizeLanguage("js"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("javascript"));
  EXPECT_EQ("typescript", syntax::SyntaxService::NormalizeLanguage("TypeScript"));
  EXPECT_EQ("typescript", syntax::SyntaxService::NormalizeLanguage("ts"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("typescript"));
  EXPECT_EQ("html", syntax::SyntaxService::NormalizeLanguage("HTML"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("html"));
  EXPECT_EQ("css", syntax::SyntaxService::NormalizeLanguage("CSS"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("css"));
  EXPECT_EQ("python", syntax::SyntaxService::NormalizeLanguage("Python"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("python"));
  EXPECT_EQ("bash", syntax::SyntaxService::NormalizeLanguage("BASH"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("bash"));
  EXPECT_EQ("sql", syntax::SyntaxService::NormalizeLanguage("SQL"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("sql"));
  EXPECT_EQ("powershell", syntax::SyntaxService::NormalizeLanguage("PowerShell"));
  EXPECT_EQ("powershell", syntax::SyntaxService::NormalizeLanguage("ps1"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("powershell"));
  EXPECT_EQ("batch", syntax::SyntaxService::NormalizeLanguage("Batch"));
  EXPECT_EQ("batch", syntax::SyntaxService::NormalizeLanguage("bat"));
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("batch"));
  EXPECT_FALSE(syntax::SyntaxService::IsLanguageSupported("kotlin"));
  EXPECT_TRUE(syntax::SyntaxService::NormalizeLanguage("kotlin").empty());

  syntax::SyntaxService::Instance().Shutdown();
  EXPECT_FALSE(syntax::SyntaxService::Instance().IsInitialized());
}

TEST(SyntaxService, HighlightCppSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("cpp1", "C/C++"));

  const std::string text = kCppSample;
  const syntax::ParseStats stats = service.ParseSync("cpp1", text, 1);
  EXPECT_FALSE(stats.has_error);
  EXPECT_GT(stats.line_count, 0u);

  const std::vector<HighlightRun> runs = AllRuns("cpp1");
  EXPECT_FALSE(runs.empty());

  EXPECT_TRUE(HasRunFor(text, runs, "// comment", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "#include", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "class", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "int", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "Widget", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "Add", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "+", TokenType::Operator));
  EXPECT_TRUE(HasRunFor(text, runs, "\"hello\"", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "42", TokenType::Number));

  service.CloseDocument("cpp1");
  EXPECT_FALSE(service.IsDocumentOpen("cpp1"));
  EXPECT_TRUE(AllRuns("cpp1").empty());
  service.Shutdown();
}

TEST(SyntaxService, HighlightCSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("c1", "c"));

  const std::string text = kCSample;
  const syntax::ParseStats stats = service.ParseSync("c1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("c1");
  EXPECT_TRUE(HasRunFor(text, runs, "/* block comment */", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "#include", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "struct", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "Point", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "main", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "=", TokenType::Operator));
  EXPECT_TRUE(HasRunFor(text, runs, "7", TokenType::Number));

  service.CloseDocument("c1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightJsonSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("JSON"));
  EXPECT_EQ("json", syntax::SyntaxService::NormalizeLanguage("JSON"));
  ASSERT_TRUE(service.OpenDocument("json1", "JSON"));

  const std::string text =
      "{\n"
      "  \"name\": \"pretty\",\n"
      "  \"ok\": true,\n"
      "  \"n\": 3\n"
      "}\n";
  const syntax::ParseStats stats = service.ParseSync("json1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("json1");
  EXPECT_TRUE(HasRunFor(text, runs, "\"name\"", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "\"pretty\"", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "true", TokenType::Constant));
  EXPECT_TRUE(HasRunFor(text, runs, "3", TokenType::Number));

  service.CloseDocument("json1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightXmlSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("XML"));
  EXPECT_EQ("xml", syntax::SyntaxService::NormalizeLanguage("XML"));
  ASSERT_TRUE(service.OpenDocument("xml1", "XML"));

  const std::string text =
      "<?xml version=\"1.0\"?>\n"
      "<root id=\"1\">\n"
      "  <child>text</child>\n"
      "</root>\n";
  const syntax::ParseStats stats = service.ParseSync("xml1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("xml1");
  EXPECT_TRUE(HasRunFor(text, runs, "root", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "id", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "\"1\"", TokenType::String));

  service.CloseDocument("xml1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightYamlSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("YAML"));
  EXPECT_EQ("yaml", syntax::SyntaxService::NormalizeLanguage("YAML"));
  ASSERT_TRUE(service.OpenDocument("yaml1", "YAML"));

  const std::string text =
      "# comment\n"
      "name: pretty\n"
      "enabled: true\n"
      "count: 3\n"
      "items:\n"
      "  - one\n"
      "  - two\n";
  const syntax::ParseStats stats = service.ParseSync("yaml1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("yaml1");
  EXPECT_TRUE(HasRunFor(text, runs, "# comment", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "name", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "pretty", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "true", TokenType::Constant));
  EXPECT_TRUE(HasRunFor(text, runs, "3", TokenType::Number));

  service.CloseDocument("yaml1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightJavascriptSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("JAVASCRIPT"));
  EXPECT_EQ("javascript", syntax::SyntaxService::NormalizeLanguage("JAVASCRIPT"));
  ASSERT_TRUE(service.OpenDocument("js1", "JAVASCRIPT"));

  const std::string text =
      "// comment\n"
      "function add(a, b) {\n"
      "  return a + b;\n"
      "}\n"
      "class Widget {\n"
      "  render() {\n"
      "    console.log(\"hi\");\n"
      "  }\n"
      "}\n"
      "const x = 42;\n";
  const syntax::ParseStats stats = service.ParseSync("js1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("js1");
  EXPECT_TRUE(HasRunFor(text, runs, "function", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "add", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "class", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "Widget", TokenType::Constructor));
  EXPECT_TRUE(HasRunFor(text, runs, "console", TokenType::Variable));
  EXPECT_TRUE(HasRunFor(text, runs, "42", TokenType::Number));
  EXPECT_TRUE(HasRunFor(text, runs, "\"hi\"", TokenType::String));

  service.CloseDocument("js1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightTypescriptSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("TypeScript"));
  EXPECT_EQ("typescript", syntax::SyntaxService::NormalizeLanguage("TypeScript"));
  ASSERT_TRUE(service.OpenDocument("ts1", "TypeScript"));

  const std::string text =
      "interface Point {\n"
      "  x: number;\n"
      "  y: number;\n"
      "}\n"
      "function area(p: Point): number {\n"
      "  return 3.14 * p.x * p.x;\n"
      "}\n"
      "const c: Point = { x: 0, y: 0 };\n";
  const syntax::ParseStats stats = service.ParseSync("ts1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("ts1");
  EXPECT_TRUE(HasRunFor(text, runs, "interface", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "number", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "area", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "p", TokenType::VariableParameter));
  EXPECT_TRUE(HasRunFor(text, runs, "const", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "3.14", TokenType::Number));

  service.CloseDocument("ts1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightHtmlSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("HTML"));
  EXPECT_EQ("html", syntax::SyntaxService::NormalizeLanguage("HTML"));
  ASSERT_TRUE(service.OpenDocument("html1", "HTML"));

  const std::string text =
      "<!DOCTYPE html>\n"
      "<html>\n"
      "  <body>\n"
      "    <p id=\"x\">hello</p>\n"
      "  </body>\n"
      "</html>\n";
  const syntax::ParseStats stats = service.ParseSync("html1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("html1");
  EXPECT_TRUE(HasRunFor(text, runs, "html", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "id", TokenType::Attribute));
  EXPECT_TRUE(HasRunFor(text, runs, "x", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "<", TokenType::Punctuation));

  service.CloseDocument("html1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightHtmlInjectionSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("html2", "HTML"));

  const std::string text =
      "<html>\n"
      "<head>\n"
      "<style>\n"
      "body { color: #fff; }\n"
      "</style>\n"
      "</head>\n"
      "<body>\n"
      "<script>\n"
      "function add(a, b) { return a + b; }\n"
      "</script>\n"
      "</body>\n"
      "</html>\n";
  const syntax::ParseStats stats = service.ParseSync("html2", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("html2");
  // CSS injected into <style>.
  EXPECT_TRUE(HasRunFor(text, runs, "#fff", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "color", TokenType::VariableMember));
  // JavaScript injected into <script>.
  EXPECT_TRUE(HasRunFor(text, runs, "function", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "add", TokenType::Function));

  service.CloseDocument("html2");
  service.Shutdown();
}

TEST(SyntaxService, HighlightCssSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("CSS"));
  EXPECT_EQ("css", syntax::SyntaxService::NormalizeLanguage("CSS"));
  ASSERT_TRUE(service.OpenDocument("css1", "CSS"));

  const std::string text =
      "/* comment */\n"
      "body {\n"
      "  color: #fff;\n"
      "  margin: 4px;\n"
      "}\n"
      ".foo { color: blue; }\n";
  const syntax::ParseStats stats = service.ParseSync("css1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("css1");
  EXPECT_TRUE(HasRunFor(text, runs, "body", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "color", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "#fff", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "foo", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "/* comment */", TokenType::Comment));

  service.CloseDocument("css1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightRustSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("Rust"));
  EXPECT_EQ("rust", syntax::SyntaxService::NormalizeLanguage("Rust"));
  ASSERT_TRUE(service.OpenDocument("rs1", "Rust"));

  const std::string text =
      "// comment\n"
      "struct Point {\n"
      "    x: i32,\n"
      "    y: i32,\n"
      "}\n"
      "impl Point {\n"
      "    fn new(x: i32, y: i32) -> Self {\n"
      "        Point { x, y }\n"
      "    }\n"
      "}\n"
      "fn main() {\n"
      "    let p = Point::new(1, 2);\n"
      "    println!(\"{}\n\", p.x);\n"
      "}\n";
  const syntax::ParseStats stats = service.ParseSync("rs1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("rs1");
  EXPECT_TRUE(HasRunFor(text, runs, "struct", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "fn", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "new", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "i32", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "// comment", TokenType::Comment));

  service.CloseDocument("rs1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightSqlSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("SQL"));
  EXPECT_EQ("sql", syntax::SyntaxService::NormalizeLanguage("SQL"));
  ASSERT_TRUE(service.OpenDocument("sql1", "SQL"));

  const std::string text =
      "-- comment\n"
      "SELECT id, name\n"
      "FROM users\n"
      "WHERE id > 42;\n";
  const syntax::ParseStats stats = service.ParseSync("sql1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("sql1");
  EXPECT_TRUE(HasRunFor(text, runs, "SELECT", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "FROM", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "WHERE", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "42", TokenType::Number));
  EXPECT_TRUE(HasRunFor(text, runs, "-- comment", TokenType::Comment));

  service.CloseDocument("sql1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightPowerShellSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("PowerShell"));
  EXPECT_EQ("powershell", syntax::SyntaxService::NormalizeLanguage("PowerShell"));
  ASSERT_TRUE(service.OpenDocument("ps1", "PowerShell"));

  const std::string text =
      "# comment\n"
      "function Get-Thing {\n"
      "    param($x)\n"
      "    Write-Output $x\n"
      "}\n";
  const syntax::ParseStats stats = service.ParseSync("ps1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("ps1");
  EXPECT_TRUE(HasRunFor(text, runs, "function", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "Get-Thing", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "# comment", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "$x", TokenType::Variable));

  service.CloseDocument("ps1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightBatchSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("Batch"));
  EXPECT_EQ("batch", syntax::SyntaxService::NormalizeLanguage("Batch"));
  ASSERT_TRUE(service.OpenDocument("bat1", "Batch"));

  const std::string text =
      "@echo off\n"
      "rem comment\n"
      "if exist file.txt (\n"
      "  echo hello\n"
      ")\n";
  const syntax::ParseStats stats = service.ParseSync("bat1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("bat1");
  EXPECT_TRUE(HasRunFor(text, runs, "@echo off", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "rem comment", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "echo", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "hello", TokenType::String));

  service.CloseDocument("bat1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightPythonSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("Python"));
  EXPECT_EQ("python", syntax::SyntaxService::NormalizeLanguage("Python"));
  ASSERT_TRUE(service.OpenDocument("py1", "Python"));

  const std::string text =
      "# comment\n"
      "import os\n"
      "class Foo:\n"
      "    def bar(self, x):\n"
      "        if x > 0:\n"
      "            return [i for i in range(x)]\n"
      "        return None\n";
  const syntax::ParseStats stats = service.ParseSync("py1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("py1");
  EXPECT_TRUE(HasRunFor(text, runs, "class", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "def", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "return", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "bar", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "# comment", TokenType::Comment));

  service.CloseDocument("py1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightBashSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("BASH"));
  EXPECT_EQ("bash", syntax::SyntaxService::NormalizeLanguage("BASH"));
  ASSERT_TRUE(service.OpenDocument("bash1", "BASH"));

  const std::string text =
      "#!/bin/bash\n"
      "function greet() {\n"
      "  local name=\"$1\"\n"
      "  echo \"hello $name\"\n"
      "}\n"
      "for i in $(seq 1 3); do\n"
      "  greet \"$i\"\n"
      "done\n";
  const syntax::ParseStats stats = service.ParseSync("bash1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("bash1");
  EXPECT_TRUE(HasRunFor(text, runs, "function", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "for", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "done", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "echo", TokenType::Function));

  service.CloseDocument("bash1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightProtoSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("Protobuf"));
  EXPECT_EQ("proto", syntax::SyntaxService::NormalizeLanguage("Protobuf"));
  ASSERT_TRUE(service.OpenDocument("proto1", "Protobuf"));

  const std::string text =
      "syntax = \"proto2\";\n"
      "// comment\n"
      "option optimize_for = LITE_RUNTIME;\n"
      "message User {\n"
      "  required string name = 1;\n"
      "  repeated int32 ids = 2;\n"
      "  optional group Item = 3 {\n"
      "    optional string id = 4;\n"
      "  }\n"
      "  extensions 100 to 199;\n"
      "  reserved 5, 6 to 8;\n"
      "  reserved \"old\";\n"
      "}\n"
      "enum Status {\n"
      "  STATUS_OK = 0;\n"
      "}\n"
      "service Api {\n"
      "  rpc Get(User) returns (stream User);\n"
      "}\n";
  const syntax::ParseStats stats = service.ParseSync("proto1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("proto1");
  EXPECT_TRUE(HasRunFor(text, runs, "syntax", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "// comment", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "message", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "string", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "User", TokenType::Type));
  EXPECT_TRUE(HasRunFor(text, runs, "name", TokenType::VariableMember));
  EXPECT_TRUE(HasRunFor(text, runs, "\"proto2\"", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "required", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "optional", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "group", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "extensions", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "reserved", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "1", TokenType::Number));
  EXPECT_TRUE(HasRunFor(text, runs, "STATUS_OK", TokenType::Constant));
  EXPECT_TRUE(HasRunFor(text, runs, "rpc", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "stream", TokenType::Keyword));
  // The upstream query lists "to" as a keyword; a proto2 file must not turn the
  // "to" inside "proto2" into a keyword through error recovery.
  for (const HighlightRun& run : runs) {
    if (run.type != TokenType::Keyword || run.line != 0) continue;
    EXPECT_NE("to", text.substr(static_cast<std::string::size_type>(run.start_char),
                               static_cast<std::string::size_type>(run.end_char -
                                                                   run.start_char)));
  }

  service.CloseDocument("proto1");
  service.Shutdown();
}

TEST(SyntaxService, HighlightCmakeSample) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  EXPECT_TRUE(syntax::SyntaxService::IsLanguageSupported("CMake"));
  EXPECT_EQ("cmake", syntax::SyntaxService::NormalizeLanguage("CMake"));
  ASSERT_TRUE(service.OpenDocument("cmake1", "CMake"));

  const std::string text =
      "# build demo\n"
      "cmake_minimum_required(VERSION 3.20)\n"
      "project(Demo LANGUAGES CXX)\n"
      "\n"
      "set(SOURCES main.cpp)\n"
      "if(WIN32)\n"
      "  message(STATUS \"windows build\")\n"
      "endif()\n"
      "\n"
      "function(add_demo target)\n"
      "  add_executable(${target} ${SOURCES})\n"
      "endfunction()\n";
  const syntax::ParseStats stats = service.ParseSync("cmake1", text, 1);
  EXPECT_FALSE(stats.has_error);

  const std::vector<HighlightRun> runs = AllRuns("cmake1");
  EXPECT_TRUE(HasRunFor(text, runs, "# build demo", TokenType::Comment));
  EXPECT_TRUE(HasRunFor(text, runs, "cmake_minimum_required", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "VERSION", TokenType::Constant));
  EXPECT_TRUE(HasRunFor(text, runs, "SOURCES", TokenType::Variable));
  EXPECT_TRUE(HasRunFor(text, runs, "if", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "endif", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "message", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "\"windows build\"", TokenType::String));
  EXPECT_TRUE(HasRunFor(text, runs, "function", TokenType::Keyword));
  EXPECT_TRUE(HasRunFor(text, runs, "add_demo", TokenType::Function));
  EXPECT_TRUE(HasRunFor(text, runs, "target", TokenType::VariableParameter));

  service.CloseDocument("cmake1");
  service.Shutdown();
}

TEST(SyntaxService, ParseAsyncFiresCallback) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("async1", "cpp"));

  std::mutex mutex;
  std::condition_variable cv;
  bool called = false;
  uint64_t seen_version = 0;

  service.ParseAsync("async1", std::make_shared<syntax::StringTextSource>(kCppSample), 7,
                     [&](const std::string& doc_id, uint64_t version) {
                       std::lock_guard<std::mutex> lock(mutex);
                       if (doc_id == "async1") {
                         called = true;
                         seen_version = version;
                       }
                       cv.notify_all();
                     });

  {
    std::unique_lock<std::mutex> lock(mutex);
    const bool done = cv.wait_for(lock, std::chrono::seconds(10), [&]() { return called; });
    EXPECT_TRUE(done);
  }

  EXPECT_EQ(7u, seen_version);
  EXPECT_FALSE(AllRuns("async1").empty());

  service.CloseDocument("async1");
  service.Shutdown();
}

TEST(SyntaxService, IncrementalReparseAndLazyRuns) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("inc1", "cpp"));

  std::string text = kCppSample;
  service.ParseSync("inc1", text, 1);
  EXPECT_TRUE(HasRunFor(text, AllRuns("inc1"), "Add", TokenType::Function));

  // Simulate an edit; the second parse must reuse the previous tree.
  text += "int extra() { return 1; }\n";
  const syntax::ParseStats stats2 = service.ParseSync("inc1", text, 2);
  EXPECT_FALSE(stats2.has_error);
  EXPECT_GT(stats2.line_count, 0u);
  // The trailing newline adds an empty last line, so `extra` is the line before it.
  const std::vector<HighlightRun> runs = service.GetHighlightRuns(
      "inc1", stats2.line_count - 2, stats2.line_count - 1);
  EXPECT_FALSE(runs.empty());
  EXPECT_TRUE(HasRunFor(text, runs, "extra", TokenType::Function));

  service.CloseDocument("inc1");
  service.Shutdown();
}

TEST(SyntaxService, OversizedDocumentIsSkipped) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("big1", "cpp"));

  const std::string text(17u * 1024u * 1024u, 'a');
  const syntax::ParseStats stats = service.ParseSync("big1", text, 1);
  EXPECT_GT(stats.line_count, 0u);
  EXPECT_TRUE(service.GetHighlightRuns("big1", 0, 0).empty());

  service.CloseDocument("big1");
  service.Shutdown();
}

TEST(SyntaxService, CloseDocumentDoesNotWaitForSlowParse) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("slow1", "xml"));

  // One huge attribute value makes tree-sitter spend seconds rebalancing the
  // tree (measured: ~15 s for 10 MB). Closing the document must abort that parse
  // instead of blocking the caller (the UI thread) for its whole duration.
  std::string text = "<myFile><attack value=\"";
  text.append(6u * 1024u * 1024u, 'a');
  text.append("\"></attack></myFile>");

  service.ParseAsync("slow1", std::make_shared<syntax::StringTextSource>(text), 1, nullptr);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));  // let the worker start

  const auto start = std::chrono::steady_clock::now();
  service.CloseDocument("slow1");
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - start)
                              .count();
  EXPECT_LT(elapsed_ms, 2000);
  EXPECT_FALSE(service.IsDocumentOpen("slow1"));

  service.Shutdown();
}

TEST(SyntaxService, IncrementalReparseAfterMidLineEdits) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("inc2", "cpp"));

  std::string text = kCppSample;
  service.ParseSync("inc2", text, 1);

  // Insert a comment in the middle of an existing line, then remove it again.
  // Both parses reuse the previous tree, so the incremental edit must be exact.
  const std::string needle = "\"hello\"";
  const size_t pos = text.find(needle);
  ASSERT_NE(std::string::npos, pos);
  const std::string inserted = "/* mid */ ";

  text.insert(pos, inserted);
  syntax::ParseStats stats = service.ParseSync("inc2", text, 2);
  EXPECT_FALSE(stats.has_error);
  EXPECT_TRUE(HasRunFor(text, AllRuns("inc2"), "/* mid */", TokenType::Comment));

  text.erase(pos, inserted.size());
  stats = service.ParseSync("inc2", text, 3);
  EXPECT_FALSE(stats.has_error);
  EXPECT_EQ(kCppSample, text);
  EXPECT_TRUE(HasRunFor(text, AllRuns("inc2"), "main", TokenType::Function));

  service.CloseDocument("inc2");
  service.Shutdown();
}

TEST(SyntaxService, ReleaseMemoryDropsCachedState) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("rel1", "cpp"));

  const std::string text = kCppSample;
  const syntax::ParseStats stats = service.ParseSync("rel1", text, 1);
  EXPECT_FALSE(stats.has_error);
  EXPECT_FALSE(AllRuns("rel1").empty());
  // The cached version is what TextModel::SetForeground compares against
  // `_modifyIndex` to decide whether a foreground switch can skip the reparse.
  EXPECT_EQ(1u, service.GetStats("rel1").version);
  EXPECT_EQ(stats.line_count, service.GetStats("rel1").line_count);

  // Background release: tree, per-line runs and stats are dropped, but the
  // document stays open so the next parse does not need OpenDocument again.
  service.ReleaseMemory("rel1");
  EXPECT_TRUE(service.IsDocumentOpen("rel1"));
  EXPECT_EQ(0u, service.GetStats("rel1").line_count);
  EXPECT_EQ(0u, service.GetStats("rel1").version);
  EXPECT_TRUE(service.GetHighlightRuns("rel1", 0, 10).empty());

  const syntax::ParseStats reparsed = service.ParseSync("rel1", text, 2);
  EXPECT_FALSE(reparsed.has_error);
  EXPECT_TRUE(HasRunFor(text, AllRuns("rel1"), "main", TokenType::Function));

  service.CloseDocument("rel1");
  service.Shutdown();
}

TEST(SyntaxHighlightData, ReleaseMemoryFreesRowState) {
  editor_model::SyntaxHighlightData data;
  data.Reset(10);
  ASSERT_EQ(10, data.LineCount());

  std::vector<editor_model::SyntaxHighlightRun> runs;
  runs.push_back(editor_model::SyntaxHighlightRun{0, 4});
  data.SetLine(2, runs, 0, 32);
  ASSERT_TRUE(data.IsLineKnown(2));
  ASSERT_EQ(1u, data.Line(2).size());

  data.ReleaseMemory();
  EXPECT_EQ(0, data.LineCount());
  EXPECT_FALSE(data.IsLineKnown(2));
  EXPECT_TRUE(data.Line(2).empty());

  // The table is rebuilt by Reset after the release.
  data.Reset(10);
  EXPECT_FALSE(data.IsLineKnown(2));
  data.SetLine(2, runs, 0, 32);
  EXPECT_TRUE(data.IsLineKnown(2));
  EXPECT_EQ(1u, data.Line(2).size());
}

TEST(SyntaxService, BracketMatchFindsPairAtCaret) {
  auto& service = syntax::SyntaxService::Instance();
  ASSERT_TRUE(service.Initialize());
  ASSERT_TRUE(service.OpenDocument("br1", "cpp"));

  const std::string text =
      "int main() {\n"
      "  int a[3];\n"
      "}\n";
  service.ParseSync("br1", text, 1);

  // Caret on the '(' on line 0.
  const syntax::BracketMatch paren = service.GetBracketMatch("br1", 0, 8);
  ASSERT_TRUE(paren.valid);
  EXPECT_EQ('(', text[paren.open_byte]);
  EXPECT_EQ(')', text[paren.close_byte]);

  // Caret on the '[' on line 1.
  const syntax::BracketMatch square = service.GetBracketMatch("br1", 1, 7);
  ASSERT_TRUE(square.valid);
  EXPECT_EQ('[', text[square.open_byte]);
  EXPECT_EQ(']', text[square.close_byte]);

  // A bracket inside the string literal must not match.
  const std::string strText = "const char* s = \"(\";\n";
  service.ParseSync("br1", strText, 2);
  EXPECT_FALSE(service.GetBracketMatch("br1", 0, 17).valid);

  service.CloseDocument("br1");
  service.Shutdown();
}

TEST(TextSource, LinesChunksAndCopy) {
  const std::string text = "ab\ncd\n";
  syntax::StringTextSource src(text);

  EXPECT_EQ(6u, src.Size());
  EXPECT_EQ(2, src.LineCount());
  EXPECT_EQ(0u, src.LineStartByte(0));
  EXPECT_EQ(3u, src.LineStartByte(1));
  EXPECT_EQ(6u, src.LineStartByte(2));

  EXPECT_EQ('a', src.ByteAt(0));
  EXPECT_EQ('\n', src.ByteAt(2));
  EXPECT_EQ('c', src.ByteAt(3));
  EXPECT_EQ('d', src.ByteAt(4));

  int len = 0;
  const unsigned char* line1 = src.LineData(1, &len);
  ASSERT_EQ(3, len);
  EXPECT_EQ(0, std::memcmp(line1, "cd\n", 3));

  // ReadChunk: bytes remaining on a row from a column.
  uint32_t n = 0;
  const char* chunk = src.ReadChunk(0, 0, 1, &n);
  ASSERT_NE(nullptr, chunk);
  EXPECT_EQ(2u, n);
  EXPECT_EQ(0, std::memcmp(chunk, "b\n", 2));

  chunk = src.ReadChunk(0, 1, 3, &n);
  EXPECT_EQ(nullptr, chunk);
  EXPECT_EQ(0u, n);

  std::string copied;
  src.Copy(1, 3, copied);
  EXPECT_EQ("b\nc", copied);
}

TEST(TextSource, PointsMatchTreeSitterRows) {
  const std::string text = "a\nb\n";
  syntax::StringTextSource src(text);

  syntax::TextEditPoint p = syntax::PointAtByte(src, 0);
  EXPECT_EQ(0u, p.row);
  EXPECT_EQ(0u, p.column);

  p = syntax::PointAtByte(src, 1);
  EXPECT_EQ(0u, p.row);
  EXPECT_EQ(1u, p.column);

  p = syntax::PointAtByte(src, 2);
  EXPECT_EQ(1u, p.row);
  EXPECT_EQ(0u, p.column);

  // End of text: the trailing '\n' advances the row (tree-sitter rows).
  p = syntax::PointAtByte(src, 4);
  EXPECT_EQ(2u, p.row);
  EXPECT_EQ(0u, p.column);
}

namespace {

// Reconstructs the new text from the old text and the computed edit.
std::string ApplyEdit(const std::string& old_text, const syntax::TextEdit& e,
                      const std::string& new_text) {
  std::string result = old_text.substr(0, e.start_byte);
  result += new_text.substr(e.start_byte, e.new_end_byte - e.start_byte);
  result += old_text.substr(e.old_end_byte);
  return result;
}

}  // namespace

TEST(TextEditDiff, EditReconstructsNewText) {
  const std::vector<std::pair<std::string, std::string>> cases = {
      {"abc\n", "abXc\n"},      // insert inside a line
      {"abc\n", "ac\n"},        // delete inside a line
      {"a\nc\n", "a\nb\nc\n"},  // insert a line
      {"a\nb\nc\n", "a\nc\n"},  // delete a line
      {"a\nb\n", "a\nB\n"},     // replace a line
      {"abc\n", "abc\n"},       // no change
      {"", "x"},                // from empty
      {"x", ""},                // to empty
  };
  for (const auto& entry : cases) {
    syntax::StringTextSource old_src(entry.first);
    syntax::StringTextSource new_src(entry.second);
    syntax::TextEdit edit;
    syntax::ComputeTextEdit(old_src, new_src, edit);
    EXPECT_EQ(entry.second, ApplyEdit(entry.first, edit, entry.second))
        << "old=[" << entry.first << "] new=[" << entry.second << "]";
  }
}

TEST(SyntaxPlugin, VersionsCompareByNumberNotByteOrder) {
  using syntax::plugin::CompareVersions;
  EXPECT_EQ(0, CompareVersions("0.25.0-1", "0.25.0-1"));
  EXPECT_LT(CompareVersions("0.25.0-1", "0.25.0-2"), 0);
  EXPECT_GT(CompareVersions("0.25.0-10", "0.25.0-9"), 0);
  EXPECT_GT(CompareVersions("0.10.0-1", "0.9.0-1"), 0);
  EXPECT_LT(CompareVersions("0.9.0-1", "0.10.0-1"), 0);
  // Missing trailing components are zero.
  EXPECT_EQ(0, CompareVersions("1.2", "1.2.0"));
  EXPECT_LT(CompareVersions("", "0.1.0-1"), 0);
  EXPECT_GT(CompareVersions("0.25.0-2", ""), 0);
}

TEST(SyntaxPlugin, ManifestLanguageNeedsNoClientRebuild) {
  auto& manager = syntax::LanguagePluginManager::Instance();
  manager.Initialize();

  std::string error;
  ASSERT_TRUE(manager.ApplyManifest(kPluginManifest, &error)) << error;
  ASSERT_TRUE(manager.HasRemoteManifest());

  // "go" is absent from the compiled-in NormalizeLanguage table; the manifest
  // declaration is the only source of this language.
  EXPECT_TRUE(manager.HasPluginLanguage("go"));
  EXPECT_TRUE(manager.HasPluginLanguage("golang"));
  EXPECT_FALSE(manager.HasPluginLanguage("kotlin"));
  EXPECT_EQ("go", syntax::QueryRegistry::NormalizeLanguage("Go"));
  EXPECT_EQ("golang", syntax::QueryRegistry::NormalizeLanguage("GOLANG"));
  EXPECT_TRUE(syntax::QueryRegistry::NormalizeLanguage("kotlin").empty());
  EXPECT_EQ(syntax::LanguagePluginManager::Status::NotInstalled, manager.GetStatus("go"));
  EXPECT_EQ("go", manager.PluginIdForLanguage("golang"));
}

TEST(SyntaxPlugin, ConcurrentRescanAndReadsAreSafe) {
  auto& manager = syntax::LanguagePluginManager::Instance();
  manager.Initialize();
  std::string error;
  ASSERT_TRUE(manager.ApplyManifest(kPluginManifest, &error)) << error;

  std::atomic<bool> bad{false};
  std::vector<std::thread> threads;
  threads.emplace_back([&] {
    for (int i = 0; i < 300; ++i) manager.RefreshInstalled();
  });
  for (int t = 0; t < 3; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < 300; ++i) {
        if (manager.GetStatus("go") == syntax::LanguagePluginManager::Status::Unknown) {
          bad = true;
        }
        if (!manager.HasPluginLanguage("go")) bad = true;
        if (manager.PluginIdForLanguage("go") != "go") bad = true;
        (void)manager.InstalledDllPath("go");
      }
    });
  }
  for (auto& thread : threads) thread.join();

  EXPECT_FALSE(bad);
}
