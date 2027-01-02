#pragma  once
namespace editor_app {
  enum ZWSELECT_CHAR_TYPE
  {
    ZWSELECT_CHAR_TYPE_LETTER = 1 << 0
    , ZWSELECT_CHAR_TYPE_SYMBOL
    , ZWSELECT_CHAR_TYPE_CHARACTER
    , ZWSELECT_CHAR_TYPE_SPACE
  };

  class EditorView;
  class DoubleclickSelectHelp
  {
  public:
    DoubleclickSelectHelp(EditorView* hParentView)
    {
      _leftRange = 0;
      _rightRange = 0;
      _editView = hParentView;
    }
    bool ProceesDoubleClick(const point& pos, LinePointInfo& linePointInfo);

  public:
    int           _leftRange;
    int           _rightRange;
    EditorView* _editView;
  private:
    int           _getCharType(wchar_t ch);
  };
}