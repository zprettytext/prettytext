#pragma once

#include <string>
#include <vector>
#include <stack>
#include <algorithm> 
#include <utility>   

class ICommand;
class InsertCommand;
class DeleteCommand;
class ReplaceCommand;


struct TextSelection {
  size_t start;
  size_t end; 

  TextSelection() : start(0), end(0) {}
  TextSelection(size_t s, size_t e) : start(s), end(e) {
    if (start > end) std::swap(start, end); 
  }

  bool isEmpty() const { return start == end; }
  size_t length() const { return end - start; }

  void adjustForChange(size_t changePos, size_t oldLen, size_t newLen);
};

class TextEditorBuffer {
public:
  TextEditorBuffer();
  ~TextEditorBuffer();

  const std::wstring& getText() const;
  size_t getLength() const;
  wchar_t charAt(size_t pos) const;

  size_t getLineCount() const;
  std::wstring getLine(size_t lineNumber) const; 

  const TextSelection& getSelection() const;
  void setSelection(size_t start, size_t end);
  void clearSelection(); 

  void _internalInsertText(size_t pos, const std::wstring& text);
  void _internalDeleteText(size_t pos, size_t length);

  void insertText(size_t pos, const std::wstring& text);
  void deleteText(size_t pos, size_t length);
  void replaceText(size_t pos, size_t length, const std::wstring& newText);

  void insertText(const std::wstring& text);        
  void deleteSelectedText();                        
  void replaceSelectedText(const std::wstring& newText); 

  bool canUndo() const;
  bool canRedo() const;
  void undo();
  void redo();

  void setText(const std::wstring& text);

private:
  std::wstring m_text;
  TextSelection m_selection;

  std::stack<ICommand*> m_undoStack;
  std::stack<ICommand*> m_redoStack;

  void addCommand(ICommand* command);

  TextEditorBuffer(const TextEditorBuffer&) = delete;
  TextEditorBuffer& operator=(const TextEditorBuffer&) = delete;
};