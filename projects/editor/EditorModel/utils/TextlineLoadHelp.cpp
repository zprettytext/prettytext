#include "stdafx.h"
#include "TextlineLoadHelp.h"
#include "textbuffer/TextModel.h"

namespace editor_model
{

void TextlineLoadHelp::OnFindEnd() 
{
  FlushPendingLines();
  InsertNewNode();
}

void TextlineLoadHelp::OnFindLine(int pos, std::vector<std::pair<size_t, size_t>> &urls)
{
  int lineLen = pos - _preLineEndPos;

  if (lineLen == 0)
  {
    return;
  }

  // A plain line joins the batch; anything else (a URL line, an oversized one)
  // falls through to the buffered path below.
  if (urls.empty() && AddPlainLine(pos)) {
    return;
  }

  // Keep the document order: the buffered lines come before this one.
  FlushPendingLines();

  NormalLine& line = AddNewLine();
  _currentNode->selfDelta._byteOffset += lineLen;
  {
    void *pBuffer = _textTree->_memPool.malloc_buffer(sizeof(BufferLine));
    BufferLine *p = new (pBuffer) BufferLine(&line);
    p->Init();
    p->_len                 = lineLen;
    p->_head->_mem_mode     = LINE_MEM_MODE_FILEBUF;
    p->_head->_len = 1;
    p->_data                = _textTree->_trait._originFileBuf + _preLineEndPos;
    
    if (urls.size() > 0) {
      int len = sizeof(p_line_wrap_item) * urls.size() + sizeof(p_line_wrap_info) + sizeof(p_ex_line_item) - 4;
      auto pExLine = (p_ex_line_item*)_textTree->_memPool.malloc_buffer(len);
      auto wrap_info = (p_line_wrap_info*)pExLine->data;
      wrap_info->line_count = urls.size();

      int currentStrPos = _preLineEndPos;
      int currentChPos = 0;

      for (int i = 0 ; i < urls.size(); i++)
      {
        wrap_info->wrap_item[i].start_str_pos = urls[i].first - _preLineEndPos;
        wrap_info->wrap_item[i].str_len = urls[i].second;

        currentChPos  += utf8_ch_number(_textTree->_trait._originFileBuf + currentStrPos, urls[i].first - currentStrPos);
        currentStrPos += urls[i].first - currentStrPos;
        wrap_info->wrap_item[i].start_char_pos = currentChPos;
      }
      p->AddExLineItem(pExLine, TEXT_LINE_EX_HTTPLINK);
    }


    line._p_buffer_line = p;
    urls.clear();
  }
  _preLineEndPos = pos;
}

NormalLine& TextlineLoadHelp::AddNewLine()
{
  if (_currentNode == nullptr)
  {
    void *buffer = _textTree->_memPool.malloc_buffer(sizeof(EditorRBTreeNode));
    _currentNode = new (buffer) EditorRBTreeNode();
  }
  else if(TEXT_BLOCK_ITEM_COUNT == _itemsInBlock)
  {
    void *buffer = _textTree->_memPool.malloc_buffer(sizeof(EditorRBTreeNode));
    InsertNewNode();
    _preNode = _currentNode;
    _currentNode  = new (buffer) EditorRBTreeNode();
    _itemsInBlock = 0;
  }
 
  _itemsInBlock++;
  _currentNode->selfDelta._lines++;
  _currentNode->selfDelta._logicLines++;
  return _currentNode->customData._data[_itemsInBlock - 1];
}

void TextlineLoadHelp::InsertNewNode()
{
  _currentNode->customData._itemcount = _itemsInBlock;
  _textTree->InsertTextNodeRight(_preNode, _currentNode);
}

void TextlineLoadHelp::FlushPendingLines()
{
  int done = 0;
  while (done < _pendingCount) {
    if (_currentNode == nullptr) {
      void *buffer = _textTree->_memPool.malloc_buffer(sizeof(EditorRBTreeNode));
      _currentNode = new (buffer) EditorRBTreeNode();
    } else if (TEXT_BLOCK_ITEM_COUNT == _itemsInBlock) {
      void *buffer = _textTree->_memPool.malloc_buffer(sizeof(EditorRBTreeNode));
      InsertNewNode();
      _preNode      = _currentNode;
      _currentNode  = new (buffer) EditorRBTreeNode();
      _itemsInBlock = 0;
    }

    const int room = TEXT_BLOCK_ITEM_COUNT - _itemsInBlock;
    const int take = (room < _pendingCount - done) ? room : (_pendingCount - done);

    NormalLine *lines = &_currentNode->customData._data[_itemsInBlock];
    int byteOffset = 0;
    for (int k = 0; k < take; ++k) {
      const PendingLine &p = _pendingLines[done + k];
      lines[k]._len      = p.len;
      lines[k]._mem_mode = LINE_MEM_MODE_FILEBUF;
      lines[k]._offset   = p.offset;
      lines[k]._status   = TEXTLINE_STATE_NORMAL_ITEM;
      byteOffset += p.len;
    }

    _currentNode->selfDelta._byteOffset += byteOffset;
    _currentNode->selfDelta._lines      += take;
    _currentNode->selfDelta._logicLines += take;
    _itemsInBlock += take;
    done += take;
  }
  _pendingCount = 0;
}

} // namespace editor_model
