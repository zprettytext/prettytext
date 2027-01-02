#include "pch.h"
#include "Commands.h"
#include "TextEditorBuffer.h" 

InsertCommand::InsertCommand(size_t pos, const std::wstring &textToInsert)
  : m_position(pos), m_insertedText(textToInsert)
{
}

void InsertCommand::execute(TextEditorBuffer &buffer)
{
  buffer._internalInsertText(m_position, m_insertedText);
}

void InsertCommand::undo(TextEditorBuffer &buffer)
{
  buffer._internalDeleteText(m_position, m_insertedText.length());
}

DeleteCommand::DeleteCommand(size_t pos, size_t length, const std::wstring &deletedContent)
  : m_position(pos), m_length(length), m_deletedText(deletedContent)
{
}

void DeleteCommand::execute(TextEditorBuffer &buffer)
{
  buffer._internalDeleteText(m_position, m_length);
}

void DeleteCommand::undo(TextEditorBuffer &buffer)
{
  buffer._internalInsertText(m_position, m_deletedText);
}

ReplaceCommand::ReplaceCommand(size_t pos, size_t length, const std::wstring &oldContent,
  const std::wstring &newContent)
  : m_position(pos), m_length(length), m_oldText(oldContent), m_newText(newContent)
{
}

void ReplaceCommand::execute(TextEditorBuffer &buffer)
{
  buffer._internalDeleteText(m_position, m_length);
  buffer._internalInsertText(m_position, m_newText);
}

void ReplaceCommand::undo(TextEditorBuffer &buffer)
{
  buffer._internalDeleteText(m_position, m_newText.length());
  buffer._internalInsertText(m_position, m_oldText);
}