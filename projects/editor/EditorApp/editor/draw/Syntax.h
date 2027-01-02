#pragma  once

namespace editor_app {
  class ZwEditorView;

  //#define ZWFONT_ENTER_CODE   6
  //#define ZWFONT_TAB_CODE     3
  //#define ZWFONT_SAPCE_CODE   13



  class Syntax :public ZwSingleton<Syntax>
  {
  public:
    Syntax();
    ~Syntax() {};
    /*TEXTATTRIBUTE* GetDefaultTheme();
    TEXTATTRIBUTE* GetEditTheme(ZwEditorView *pView);*/
  };
}