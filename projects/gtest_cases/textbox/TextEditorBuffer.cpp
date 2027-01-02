#include "pch.h"
#include "TextEditorBuffer.h"
#include "Commands.h" 

#include <stdexcept>
#include <iostream>  

void TextSelection::adjustForChange(size_t changePos, size_t oldLen, size_t newLen)
{
  if (changePos < start) {
    start += (newLen - oldLen);
    end += (newLen - oldLen);
  }
  else if (changePos < end) {
    end += (newLen - oldLen);
  }
}

TextEditorBuffer::TextEditorBuffer() : m_selection(0, 0) {}

TextEditorBuffer::~TextEditorBuffer()
{
  while (!m_undoStack.empty()) {
    delete m_undoStack.top();
    m_undoStack.pop();
  }
  while (!m_redoStack.empty()) {
    delete m_redoStack.top();
    m_redoStack.pop();
  }
}

const std::wstring &TextEditorBuffer::getText() const
{
  return m_text;
}

size_t TextEditorBuffer::getLength() const
{
  return m_text.length();
}

wchar_t TextEditorBuffer::charAt(size_t pos) const
{
  if (pos >= m_text.length()) {
    throw std::out_of_range("Position out of bounds in charAt");
  }
  return m_text[pos];
}

size_t TextEditorBuffer::getLineCount() const
{
  if (m_text.empty()) {
    return 1;
  }
  size_t count = 1;
  for (wchar_t c : m_text) {
    if (c == L'\n') {
      count++;
    }
  }
  return count;
}

std::wstring TextEditorBuffer::getLine(size_t lineNumber) const
{
  if (lineNumber >= getLineCount()) {
    throw std::out_of_range("Line number out of bounds in getLine");
  }

  size_t currentLine  = 0;
  size_t lineStartPos = 0;

  for (size_t i = 0; i < m_text.length(); ++i) {
    if (m_text[i] == L'\n') {
      if (currentLine == lineNumber) {
        return m_text.substr(lineStartPos, i - lineStartPos);
      }
      currentLine++;
      lineStartPos = i + 1;
    }
  }
  if (currentLine == lineNumber) {
    return m_text.substr(lineStartPos);
  }
  return L""; 
}

const TextSelection &TextEditorBuffer::getSelection() const
{
  return m_selection;
}

void TextEditorBuffer::setSelection(size_t start, size_t end)
{
  size_t textLen    = m_text.length();
  m_selection.start = (std::min)(start, textLen);
  m_selection.end   = (std::min)(end, textLen);
  if (m_selection.start > m_selection.end) {
    std::swap(m_selection.start, m_selection.end);
  }
}

void TextEditorBuffer::clearSelection()
{
  m_selection.start = m_selection.end;
}

void TextEditorBuffer::_internalInsertText(size_t pos, const std::wstring &text)
{
  if (pos > m_text.length()) {
    throw std::out_of_range("Insert position out of bounds");
  }
  m_text.insert(pos, text);
  m_selection.adjustForChange(pos, 0, text.length());
}

void TextEditorBuffer::_internalDeleteText(size_t pos, size_t length)
{
  if (pos > m_text.length() || pos + length > m_text.length()) {
    throw std::out_of_range("Delete position or length out of bounds");
  }
  m_text.erase(pos, length);
  m_selection.adjustForChange(pos, length, 0);
}

void TextEditorBuffer::insertText(size_t pos, const std::wstring &text)
{
  if (text.empty())
    return;
  addCommand(new InsertCommand(pos, text));
  m_undoStack.top()->execute(*this); 
}

void TextEditorBuffer::deleteText(size_t pos, size_t length)
{
  if (length == 0 || pos >= m_text.length())
    return;

  std::wstring deletedContent = m_text.substr(pos, length);
  addCommand(new DeleteCommand(pos, length, deletedContent));
  m_undoStack.top()->execute(*this); 
}

void TextEditorBuffer::replaceText(size_t pos, size_t length, const std::wstring &newText)
{
  if (length == 0 && !newText.empty()) {
    insertText(pos, newText);
    return;
  }
  if (length > 0 && newText.empty()) {
    deleteText(pos, length);
    return;
  }
  if (length > 0 && !newText.empty()) {
    std::wstring oldContent = m_text.substr(pos, length);
    addCommand(new ReplaceCommand(pos, length, oldContent, newText));
    m_undoStack.top()->execute(*this); 
  }
}

void TextEditorBuffer::insertText(const std::wstring &text)
{
  if (m_selection.isEmpty()) {
    insertText(m_selection.start, text);
    setSelection(m_selection.start + text.length(), m_selection.start + text.length()); 
  }
  else {
    replaceText(m_selection.start, m_selection.length(), text);
    setSelection(m_selection.start + text.length(), m_selection.start + text.length()); 
  }
}

void TextEditorBuffer::deleteSelectedText()
{
  if (m_selection.isEmpty()) {
    return;
  }
  deleteText(m_selection.start, m_selection.length());
  setSelection(m_selection.start, m_selection.start); 
}

void TextEditorBuffer::replaceSelectedText(const std::wstring &newText)
{
  replaceText(m_selection.start, m_selection.length(), newText);
  setSelection(m_selection.start + newText.length(), m_selection.start + newText.length()); 
}

bool TextEditorBuffer::canUndo() const
{
  return !m_undoStack.empty();
}

bool TextEditorBuffer::canRedo() const
{
  return !m_redoStack.empty();
}

void TextEditorBuffer::undo()
{
  if (canUndo()) {
    ICommand *command = m_undoStack.top();
    m_undoStack.pop();
    command->undo(*this);      
    m_redoStack.push(command); 
    clearSelection();
  }
}

void TextEditorBuffer::redo()
{
  if (canRedo()) {
    ICommand *command = m_redoStack.top();
    m_redoStack.pop();
    command->execute(*this);   
    m_undoStack.push(command); 
    clearSelection();
  }
}

void TextEditorBuffer::setText(const std::wstring &text)
{
  m_text = text;
  while (!m_undoStack.empty()) {
    delete m_undoStack.top();
    m_undoStack.pop();
  }
  while (!m_redoStack.empty()) {
    delete m_redoStack.top();
    m_redoStack.pop();
  }
  setSelection(0, 0); 
}

void TextEditorBuffer::addCommand(ICommand *command)
{
  m_undoStack.push(command);
  while (!m_redoStack.empty()) {
    delete m_redoStack.top();
    m_redoStack.pop();
  }
}