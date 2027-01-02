#pragma  once
#include "textbuffer/TextModel.h"
namespace editor_model
{
  class TextlineLoadHelp
  {
  public:
    TextlineLoadHelp(TextModel* textTree)
    {
      _textTree = textTree;
    }

    void OnFindEnd();
    void InsertNewNode();
    void OnFindLine(int pos,std::vector<std::pair<size_t, size_t>> & urls);
    NormalLine& AddNewLine();
    // Byte offset where the line being loaded starts.
    int LineStart() const { return _preLineEndPos; }
    // Plain file-buffer lines are collected and written one block at a time: a
    // node holds TEXT_BLOCK_ITEM_COUNT of them, and the per-line call was the
    // dominant cost of loading a large document.
    void FlushPendingLines();

    // Fast path for one plain line ending at pos; returns false when the line
    // needs OnFindLine() because it is oversized or carries URLs.
    inline bool AddPlainLine(int pos)
    {
      const int len = pos - _preLineEndPos;
      if (len <= 0 || len > MAX_BLOCK_LINE_LEN) {
        return false;
      }
      _pendingLines[_pendingCount].offset = _preLineEndPos;
      _pendingLines[_pendingCount].len    = len;
      _preLineEndPos = pos;
      if (++_pendingCount == TEXT_BLOCK_ITEM_COUNT) {
        FlushPendingLines();
      }
      return true;
    }

  public:
    struct PendingLine
    {
      int offset;
      int len;
    };

    TextModel* _textTree = nullptr;
    int          _preLineEndPos = 0;
    EditorRBTreeNode *_currentNode = nullptr;
    EditorRBTreeNode *_preNode = nullptr;
    int       _itemsInBlock = 0;
    PendingLine _pendingLines[TEXT_BLOCK_ITEM_COUNT];
    int         _pendingCount = 0;
  };
}
