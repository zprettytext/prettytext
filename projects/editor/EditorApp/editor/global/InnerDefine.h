#pragma once

namespace editor_app {
  class EditorApp;
  struct LinePointInfo {
    point   rawPos;
    ZwPoint lineCol;
    point docPos;
    editor_model::LogicLine logicLine;
  };
  

  typedef void(*CAMMANDPROC)(EditorApp*);

  typedef struct _tagEditCommandItem {
    int          type;
    int          keycode;
    int          nameId = 0;  // PrettyResStringId, resolved on menu creation
    CAMMANDPROC  proc;
  } EditCommandItem;

  struct UpdateCaretInfo
  {
    int   visibleFlags = DEFAULT_CARET_FLAG;
    bool  makeVisbale = true;
    bool  changeCaret = true;
    bool  forceChange = false;
    bool  updateMatchInfo = true;
    bool  updateStatusBar = true;
  };

  typedef struct _tagFileSearchParas {
    std::string fileNameFilter;
    std::string fileTypeFilter;
    std::string folder;
    std::string contentFilter;
    element_ui::TreeData* treeData = nullptr;
    bool isNameSearch = false;
    bool isCase = false;
    bool isSkipGit = true;
    bool isWordBolder = false;
    bool isSkipBin = true;
    bool isStartContentSearchThread = false;
  } FileSearchParas;

  struct SearchAppContext
  {
      editor_model::TextLine line;
      editor_model::SearchLinePrefix* linePrefix = nullptr;
      bool reachViewSearchEnd = false;

      editor_model::FileContentSearchResult *fileContentRes = nullptr;
      int currentViewPos = 0;
  };

  typedef struct _tagLanguageFileType
  {
    std::wstring languageName;
    std::wstring externNames;
  } LanguageFileType;


  constexpr int int_log2(unsigned int x) {
      return x <= 1 ? 0 : 1 + int_log2(x >> 1);
  }

 
}

