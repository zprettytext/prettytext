#include "stdafx.h"
#include "EditorHelper.h"
#include "EditorModel/utils/EditorModelUtils.h"

namespace editor_app {
bool IsCodepageHasBom(int codePage)
{
  return editor_model::IsCodepageHasBom(codePage);
}

int GetAllLanguages(std::vector<std::wstring>&languages)
{
  auto langFileTypes = editor_model::EditorSetting::SingleInstance().GetAllLanguageFileTypes();
  languages.reserve(langFileTypes.size());
  for (auto&it:langFileTypes)
  {
    languages.push_back(ZW_A2W(it.name));
  }

  return (int)languages.size();
}

int GetAllConsoleTypes(std::vector<std::wstring>& consoleTypes)
{
  const auto& settingAppCmd = editor_model::EditorSetting::SingleInstance()._cmd;
  consoleTypes.reserve(settingAppCmd.items.size());
  for (int i = 0; i < settingAppCmd.items.size(); i++)
  {
    consoleTypes.push_back(ZW_UTF2W(settingAppCmd.items[i].name));
  }
  return (int)consoleTypes.size();
}

int GetAllCustomCommands(std::vector<std::string> &customCommands)
{
  const auto &customCommandNames = editor_model::EditorSetting::SingleInstance()._customCmds;
  customCommands.reserve(customCommandNames.size());
  for (int i = 0; i < customCommandNames.size(); i++) {
    customCommands.push_back(customCommandNames[i].name);
  }
  return (int)customCommands.size();
}

int GetAllLanguageFileTypes(std::vector<LanguageFileType>& languageFileTypes)
{
  auto langFileTypes = editor_model::EditorSetting::SingleInstance().GetAllLanguageFileTypes();
  for (auto &it:langFileTypes)
  {
    LanguageFileType languageFileType;
    languageFileType.languageName = ZW_UTF2W(it.name);
    languageFileType.externNames  = ZW_UTF2W(it.value);
    languageFileTypes.push_back(languageFileType);
  }
  return (int)languageFileTypes.size();
}

int GetAllCodepageInfos(std::vector<editor_model::CodepageInfo>& codepageInfos)
{
  editor_model::EditorSetting::SingleInstance().LoadCodePagesFromJson();
  codepageInfos = editor_model::EditorSetting::SingleInstance().GetCodePages();
  return (int)codepageInfos.size();
}
}