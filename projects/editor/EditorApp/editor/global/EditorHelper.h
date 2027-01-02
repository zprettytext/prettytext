#pragma  once
namespace editor_app {
bool IsCodepageHasBom(int codePage);
int GetAllLanguages(std::vector<std::wstring> &languages);
int GetAllConsoleTypes(std::vector<std::wstring> &consoleTypes);
int GetAllCustomCommands(std::vector<std::string> &customCommands);
int GetAllLanguageFileTypes(std::vector<LanguageFileType> &languageFileTypes);
int GetAllCodepageInfos(std::vector<editor_model::CodepageInfo> &codepageInfos);
} // namespace editor_app
